/*
 * mod-restrict-gold
 *
 * A tax on gold moved between characters: gold given in a trade, gold mailed
 * to another character and cash-on-delivery payments. The withheld gold goes
 * to a realm treasury kept in the characters database, and a "Realm IRS"
 * agent in each capital shows the treasury balance.
 */

#include "CharacterCache.h"
#include "Chat.h"
#include "CommandScript.h"
#include "Config.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "Mail.h"
#include "ObjectAccessor.h"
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
        std::atomic<uint32> mailTaxMinPercent{5};
        std::atomic<uint32> mailTaxMaxPercent{5};
        std::atomic<uint32> mailMinAmount{0};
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

    // A rate range as text: "5%" when both ends are equal, else "2% to 8%".
    std::string FormatRange(uint32 min, uint32 max)
    {
        if (min == max)
            return FormatPercent(min);
        return FormatPercent(min) + " to " + FormatPercent(max);
    }

    std::string FormatTradeTaxRange()
    {
        return FormatRange(s_config.tradeTaxMinPercent, s_config.tradeTaxMaxPercent);
    }

    std::string FormatMailTaxRange()
    {
        return FormatRange(s_config.mailTaxMinPercent, s_config.mailTaxMaxPercent);
    }

    bool TradeTaxActive()
    {
        return s_config.enabled && s_config.tradeTaxMaxPercent > 0;
    }

    bool MailTaxActive()
    {
        return s_config.enabled && s_config.mailTaxMaxPercent > 0;
    }

    // Picks one transaction's rate, a whole percentage, at random from a
    // range (both ends included).
    uint32 RollRate(uint32 min, uint32 max)
    {
        return min >= max ? max : urand(min, max);
    }

    // Reads one Min/Max pair of whole percentages, correcting bad values.
    void LoadRange(char const* minKey, char const* maxKey, std::atomic<uint32>& minOut, std::atomic<uint32>& maxOut)
    {
        uint32 min = sConfigMgr->GetOption<uint32>(minKey, 5);
        uint32 max = sConfigMgr->GetOption<uint32>(maxKey, 5);
        if (min > 100 || max > 100)
        {
            LOG_ERROR("module", "RestrictGold: {} / {} = {} / {} must both be within 0-100. That tax is off.", minKey, maxKey, min, max);
            min = max = 0;
        }
        else if (min > max)
        {
            LOG_ERROR("module", "RestrictGold: {} ({}) is above {} ({}). Using them the other way round.", minKey, min, maxKey, max);
            std::swap(min, max);
        }
        minOut = min;
        maxOut = max;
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

    void CollectTax(char const* source, uint32 senderGuid, uint32 senderAccount, uint32 receiverGuid, uint32 receiverAccount,
        uint32 amount, uint32 tax)
    {
        s_treasury += tax;

        CharacterDatabase.Execute("UPDATE mod_restrict_gold_treasury SET balance = balance + {} WHERE id = 1", tax);
        CharacterDatabase.Execute(
            "INSERT INTO mod_restrict_gold_tax_log (source, sender_guid, sender_account, receiver_guid, receiver_account, amount, tax) "
            "VALUES ('{}', {}, {}, {}, {}, {}, {})",
            source, senderGuid, senderAccount, receiverGuid, receiverAccount, amount, tax);
    }

    std::string CharacterName(ObjectGuid guid)
    {
        std::string name;
        if (!sCharacterCache->GetCharacterNameByGuid(guid, name))
            name = "another character";
        return name;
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

        uint32 rate = RollRate(s_config.tradeTaxMinPercent, s_config.tradeTaxMaxPercent);
        uint32 tax = uint32(uint64(sent) * rate / 100);
        if (!tax)
            return;

        amount -= int32(tax);
        CollectTax("trade", sender->GetGUID().GetCounter(), sender->GetSession()->GetAccountId(),
            player->GetGUID().GetCounter(), player->GetSession()->GetAccountId(), sent, tax);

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

class RestrictGoldMailScript : public MailScript
{
public:
    RestrictGoldMailScript() : MailScript("RestrictGoldMailScript",
        {MAILHOOK_ON_BEFORE_MAIL_DRAFT_SEND_MAIL_TO}) { }

    // Every mail passes through here just before it is written. Two kinds
    // carry gold from one character to another:
    //   - a mail a character sends with gold attached; the sender has already
    //     been charged the full amount and the postage;
    //   - the payment for a cash-on-delivery mail, which the core sends from
    //     the buyer to the seller once the buyer has paid.
    // The gold in the mail is reduced by the tax. Auction house mail, returned
    // or expired mail and GM or system mail are left alone. The tax is not
    // given back if the mail is later returned.
    void OnBeforeMailDraftSendMailTo(MailDraft* mailDraft, MailReceiver const& receiver, MailSender const& sender,
        MailCheckMask& checked, uint32& /*deliver_delay*/, uint32& /*custom_expiration*/,
        bool& /*deleteMailItemsFromDB*/, bool& sendMail) override
    {
        if (!sendMail || !MailTaxActive())
            return;

        uint32 sent = mailDraft->GetMoney();
        if (!sent || sent < s_config.mailMinAmount)
            return;

        if (sender.GetMailMessageType() != MAIL_NORMAL || sender.GetStationery() == MAIL_STATIONERY_GM)
            return;
        if (checked & MAIL_CHECK_MASK_RETURNED)
            return;

        uint32 senderLow = sender.GetSenderId();
        uint32 receiverLow = receiver.GetPlayerGUIDLow();
        if (!senderLow || !receiverLow || senderLow == receiverLow)
            return;

        uint32 rate = RollRate(s_config.mailTaxMinPercent, s_config.mailTaxMaxPercent);
        uint32 tax = uint32(uint64(sent) * rate / 100);
        if (!tax)
            return;

        mailDraft->AddMoney(sent - tax);

        bool cod = (checked & MAIL_CHECK_MASK_COD_PAYMENT) != 0;
        ObjectGuid senderGuid = ObjectGuid::Create<HighGuid::Player>(senderLow);
        ObjectGuid receiverGuid = ObjectGuid::Create<HighGuid::Player>(receiverLow);
        CollectTax(cod ? "cod" : "mail",
            senderLow, sCharacterCache->GetCharacterAccountIdByGuid(senderGuid),
            receiverLow, sCharacterCache->GetCharacterAccountIdByGuid(receiverGuid), sent, tax);

        char const* what = cod ? "cash-on-delivery payment" : "gold";
        if (Player* from = ObjectAccessor::FindConnectedPlayer(senderGuid))
            ChatHandler(from->GetSession()).PSendSysMessage(
                "|cffffd000Realm IRS:|r {} of the {} {} you mailed to {} was withheld as mail tax ({}).",
                FormatMoney(tax), FormatMoney(sent), what, CharacterName(receiverGuid), FormatPercent(rate));
        if (Player* to = ObjectAccessor::FindConnectedPlayer(receiverGuid))
            ChatHandler(to->GetSession()).PSendSysMessage(
                "|cffffd000Realm IRS:|r {} of the {} {} mailed to you by {} was withheld as mail tax ({}). The mail holds {}.",
                FormatMoney(tax), FormatMoney(sent), what, CharacterName(senderGuid), FormatPercent(rate), FormatMoney(sent - tax));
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

        LoadRange("RestrictGold.Trade.TaxPercentMin", "RestrictGold.Trade.TaxPercentMax",
            s_config.tradeTaxMinPercent, s_config.tradeTaxMaxPercent);
        LoadRange("RestrictGold.Mail.TaxPercentMin", "RestrictGold.Mail.TaxPercentMax",
            s_config.mailTaxMinPercent, s_config.mailTaxMaxPercent);
        s_config.mailMinAmount = sConfigMgr->GetOption<uint32>("RestrictGold.Mail.MinAmount", 0);
        s_config.tradeMinAmount = sConfigMgr->GetOption<uint32>("RestrictGold.Trade.MinAmount", 0);
        s_config.announce = sConfigMgr->GetOption<bool>("RestrictGold.Trade.Announce", true);

        LOG_INFO("module", "RestrictGold: enabled={}, tradeTax={}, tradeMinAmount={}, mailTax={}, mailMinAmount={}",
            s_config.enabled.load(), FormatTradeTaxRange(), s_config.tradeMinAmount.load(),
            FormatMailTaxRange(), s_config.mailMinAmount.load());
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
        AddGossipItemFor(player, GOSSIP_ICON_CHAT,
            "Mail tax: " + (MailTaxActive() ? FormatMailTaxRange() : std::string("none")),
            GOSSIP_SENDER_MAIN, 3);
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
    new RestrictGoldMailScript();
    new RestrictGoldWorldScript();
    new npc_restrict_gold_irs();
    new RestrictGoldCommandScript();
}
