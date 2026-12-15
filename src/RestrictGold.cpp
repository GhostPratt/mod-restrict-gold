/*
 * mod-restrict-gold
 *
 * Stage one: a tax on gold given in a player-to-player trade. The withheld
 * gold goes to a realm treasury kept in the characters database, and a
 * "Realm IRS" agent in each capital shows the treasury balance.
 */

#include "Chat.h"
#include "CommandScript.h"
#include "Config.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "Player.h"
#include "Random.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "StringFormat.h"
#include "TradeData.h"
#include "WorldSession.h"

#include <atomic>
#include <string>
#include <utility>

using namespace Acore::ChatCommands;

namespace
{
    constexpr uint32 IRS_NPC_TEXT = 9500000;

    // Read at config load (startup and .reload config). The hooks run on map
    // threads as well as the world thread (bots accept trades from their map
    // update), so the values they read are atomics.
    struct Config
    {
        std::atomic<bool> enabled{true};
        std::atomic<uint32> tradeTaxMinPercent{5};
        std::atomic<uint32> tradeTaxMaxPercent{5};
        std::atomic<uint32> tradeMinAmount{0};
        std::atomic<bool> announce{true};
    };

    Config s_config;

    // Copper held by the treasury. The database row is the record; this copy
    // is loaded at startup and kept in step so the agents can show it without
    // a query.
    std::atomic<uint64> s_treasury{0};

    std::string FormatMoney(uint64 copper)
    {
        uint64 gold = copper / GOLD;
        uint32 silver = uint32((copper % GOLD) / SILVER);
        uint32 rest = uint32(copper % SILVER);

        if (gold)
            return Acore::StringFormat("{}g {}s {}c", gold, silver, rest);
        if (silver)
            return Acore::StringFormat("{}s {}c", silver, rest);
        return Acore::StringFormat("{}c", rest);
    }

    std::string FormatPercent(uint32 percent)
    {
        return Acore::StringFormat("{}%", percent);
    }

    // The rate range as text: "5%" when both ends are equal, else "2% to 8%".
    std::string FormatTradeTaxRange()
    {
        uint32 min = s_config.tradeTaxMinPercent;
        uint32 max = s_config.tradeTaxMaxPercent;
        if (min == max)
            return FormatPercent(min);
        return FormatPercent(min) + " to " + FormatPercent(max);
    }

    bool TradeTaxActive()
    {
        return s_config.enabled && s_config.tradeTaxMaxPercent > 0;
    }

    // Picks this transaction's rate, a whole percentage, at random from the
    // configured range (both ends included).
    uint32 RollTradeTaxRate()
    {
        uint32 min = s_config.tradeTaxMinPercent;
        uint32 max = s_config.tradeTaxMaxPercent;
        return min >= max ? max : urand(min, max);
    }

    void LoadTreasury()
    {
        // The row is created by the module's SQL; create it here too so a
        // missing row can never make the balance updates silently do nothing.
        CharacterDatabase.DirectExecute("INSERT IGNORE INTO mod_restrict_gold_treasury (id, balance) VALUES (1, 0)");

        if (QueryResult result = CharacterDatabase.Query("SELECT balance FROM mod_restrict_gold_treasury WHERE id = 1"))
            s_treasury = (*result)[0].Get<uint64>();
        else
            LOG_ERROR("module", "RestrictGold: could not read mod_restrict_gold_treasury. Is the module's characters SQL applied?");
    }

    void CollectTax(char const* source, Player* sender, Player* receiver, uint32 amount, uint32 tax)
    {
        s_treasury += tax;

        CharacterDatabase.Execute("UPDATE mod_restrict_gold_treasury SET balance = balance + {} WHERE id = 1", tax);
        CharacterDatabase.Execute(
            "INSERT INTO mod_restrict_gold_tax_log (source, sender_guid, sender_account, receiver_guid, receiver_account, amount, tax) "
            "VALUES ('{}', {}, {}, {}, {}, {}, {})",
            source, sender->GetGUID().GetCounter(), sender->GetSession()->GetAccountId(),
            receiver->GetGUID().GetCounter(), receiver->GetSession()->GetAccountId(), amount, tax);
    }
}

class RestrictGoldPlayerScript : public PlayerScript
{
public:
    RestrictGoldPlayerScript() : PlayerScript("RestrictGoldPlayerScript",
        {PLAYERHOOK_ON_MONEY_CHANGED, PLAYERHOOK_CAN_INIT_TRADE}) { }

    // The core has no "trade completed" hook. When a trade completes it pays
    // each side with ModifyMoney while both trade windows are still attached
    // and marked accepted, so that is the moment recognised here: the player
    // is in an accepted trade and the incoming amount is exactly what the
    // partner put in the window. The amount is reduced by the tax; the sender
    // has already been charged the full amount.
    void OnPlayerMoneyChanged(Player* player, int32& amount) override
    {
        if (amount <= 0 || !TradeTaxActive())
            return;

        TradeData* mine = player->GetTradeData();
        if (!mine || !mine->IsAccepted())
            return;

        Player* sender = mine->GetTrader();
        TradeData* theirs = sender ? sender->GetTradeData() : nullptr;
        if (!theirs || !theirs->IsAccepted() || theirs->GetMoney() != uint32(amount))
            return;

        uint32 sent = uint32(amount);
        if (sent < s_config.tradeMinAmount)
            return;

        uint32 rate = RollTradeTaxRate();
        uint32 tax = uint32(uint64(sent) * rate / 100);
        if (!tax)
            return;

        amount -= int32(tax);
        CollectTax("trade", sender, player, sent, tax);

        ChatHandler(player->GetSession()).PSendSysMessage(
            "|cffffd000Realm IRS:|r {} of the {} from {} was withheld as trade tax ({}). You receive {}.",
            FormatMoney(tax), FormatMoney(sent), sender->GetName(), FormatPercent(rate), FormatMoney(sent - tax));
        ChatHandler(sender->GetSession()).PSendSysMessage(
            "|cffffd000Realm IRS:|r {} of the {} you gave {} was withheld as trade tax ({}).",
            FormatMoney(tax), FormatMoney(sent), player->GetName(), FormatPercent(rate));
    }

    bool OnPlayerCanInitTrade(Player* player, Player* target) override
    {
        if (!TradeTaxActive() || !s_config.announce || !target)
            return true;

        std::string notice = Acore::StringFormat(
            "|cffffd000Realm IRS:|r gold given in a trade is taxed at {}. The receiver gets the rest.",
            FormatTradeTaxRange());
        ChatHandler(player->GetSession()).SendSysMessage(notice);
        ChatHandler(target->GetSession()).SendSysMessage(notice);
        return true;
    }
};

class RestrictGoldWorldScript : public WorldScript
{
public:
    RestrictGoldWorldScript() : WorldScript("RestrictGoldWorldScript",
        {WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_STARTUP}) { }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        s_config.enabled = sConfigMgr->GetOption<bool>("RestrictGold.Enable", true);

        uint32 minPercent = sConfigMgr->GetOption<uint32>("RestrictGold.Trade.TaxPercentMin", 5);
        uint32 maxPercent = sConfigMgr->GetOption<uint32>("RestrictGold.Trade.TaxPercentMax", 5);
        if (minPercent > 100 || maxPercent > 100)
        {
            LOG_ERROR("module", "RestrictGold: RestrictGold.Trade.TaxPercentMin/Max = {}/{} must both be within 0-100. Trade tax is off.",
                minPercent, maxPercent);
            minPercent = maxPercent = 0;
        }
        else if (minPercent > maxPercent)
        {
            LOG_ERROR("module", "RestrictGold: RestrictGold.Trade.TaxPercentMin ({}) is above TaxPercentMax ({}). Using them the other way round.",
                minPercent, maxPercent);
            std::swap(minPercent, maxPercent);
        }
        s_config.tradeTaxMinPercent = minPercent;
        s_config.tradeTaxMaxPercent = maxPercent;

        s_config.tradeMinAmount = sConfigMgr->GetOption<uint32>("RestrictGold.Trade.MinAmount", 0);
        s_config.announce = sConfigMgr->GetOption<bool>("RestrictGold.Trade.Announce", true);

        LOG_INFO("module", "RestrictGold: enabled={}, tradeTax={}, tradeMinAmount={}",
            s_config.enabled.load(), FormatTradeTaxRange(), s_config.tradeMinAmount.load());
    }

    void OnStartup() override
    {
        LoadTreasury();
        LOG_INFO("module", "RestrictGold: treasury holds {}", FormatMoney(s_treasury));
    }
};

class npc_restrict_gold_irs : public CreatureScript
{
public:
    npc_restrict_gold_irs() : CreatureScript("npc_restrict_gold_irs") { }

    bool OnGossipHello(Player* player, Creature* creature) override
    {
        ShowMenu(player, creature);
        return true;
    }

    // Both lines are information only; choosing one refreshes the figures.
    bool OnGossipSelect(Player* player, Creature* creature, uint32 /*sender*/, uint32 /*action*/) override
    {
        ShowMenu(player, creature);
        return true;
    }

private:
    static void ShowMenu(Player* player, Creature* creature)
    {
        ClearGossipMenuFor(player);
        AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG,
            "Treasury balance: " + FormatMoney(s_treasury), GOSSIP_SENDER_MAIN, 1);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT,
            "Trade tax: " + (TradeTaxActive() ? FormatTradeTaxRange() : std::string("none")),
            GOSSIP_SENDER_MAIN, 2);
        SendGossipMenuFor(player, IRS_NPC_TEXT, creature->GetGUID());
    }
};

class RestrictGoldCommandScript : public CommandScript
{
public:
    RestrictGoldCommandScript() : CommandScript("RestrictGoldCommandScript") { }

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable irsCommandTable =
        {
            {"balance", HandleBalanceCommand, SEC_GAMEMASTER, Console::Yes},
        };

        static ChatCommandTable commandTable =
        {
            {"irs", irsCommandTable},
        };

        return commandTable;
    }

    static bool HandleBalanceCommand(ChatHandler* handler)
    {
        handler->PSendSysMessage("Realm treasury: {} ({} copper).", FormatMoney(s_treasury), s_treasury.load());
        return true;
    }
};

void AddRestrictGoldScripts()
{
    new RestrictGoldPlayerScript();
    new RestrictGoldWorldScript();
    new npc_restrict_gold_irs();
    new RestrictGoldCommandScript();
}
