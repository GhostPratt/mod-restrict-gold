# mod-restrict-gold

An AzerothCore module that restricts how gold moves between characters. It is built in stages.

## What it does

- **Trade tax.** Gold given in a player-to-player trade is taxed. The sender pays the full
  amount, the receiver gets the amount less the tax, and the tax goes to the realm treasury.
  The rate for each transfer is a whole percentage picked at random from a configurable range. No trade is
  exempt: bots, GM accounts and characters of the same account are taxed like everyone else.
- **Mail tax.** Gold mailed from one character to another is taxed the same way, with its
  own range. The sender pays the full amount and postage; the mail arrives holding the rest.
  Cash-on-delivery payments are taxed too: the buyer pays the full price and the seller is
  paid the rest. Mail between characters of the same account is taxed like any other. The tax
  is not given back when a mail is returned or expires. Auction house mail, returned mail and
  GM or system mail are not taxed.
- **Guild bank tax.** Gold a character deposits in or withdraws from a guild bank is taxed,
  again with its own range. On a deposit the character pays the amount entered and the bank
  receives the rest; on a withdrawal the bank loses the amount entered and the character
  receives the rest. Gold moved between characters through the bank is taxed twice. Repairs
  paid by the guild and automatic contributions from other modules (mod-guildfunds) are not
  taxed.
- **Realm treasury.** A balance kept in the characters database, with a log row for every
  taxed transfer. It has no gold cap and does not depend on any character being online.
- **Realm IRS agents.** A "Revenue Agent" stands in front of a bank in each capital,
  Shattrath and Dalaran. Talking to one shows the treasury balance and the tax rate.
- **GM command.** `.irs balance` shows the treasury balance (also works from the console).

The trade window cannot show the tax: the client displays the full amount offered. Both
players get a chat notice when a trade opens and a chat line when tax is withheld.

The mail window cannot show the tax either; the sender, and the receiver if online, get a
chat line.

The guild bank window cannot show it either. The auction house is not taxed yet.

## Settings

Copy `conf/mod_restrict_gold.conf.dist` to `mod_restrict_gold.conf`. All settings are applied
by `.reload config`.

| Setting | Default | Meaning |
| --- | --- | --- |
| `RestrictGold.Enable` | 1 | Master switch |
| `RestrictGold.Trade.TaxPercentMin` | 5 | Lowest tax rate, a whole percentage |
| `RestrictGold.Trade.TaxPercentMax` | 5 | Highest tax rate; each transfer gets a random whole percentage from Min to Max |
| `RestrictGold.Trade.MinAmount` | 0 | Amounts below this many copper are not taxed |
| `RestrictGold.Mail.TaxPercentMin` | 5 | Lowest mail tax rate, a whole percentage |
| `RestrictGold.Mail.TaxPercentMax` | 5 | Highest mail tax rate; each mail gets a random whole percentage from Min to Max |
| `RestrictGold.Mail.MinAmount` | 0 | Mailed amounts below this many copper are not taxed |
| `RestrictGold.GuildBank.TaxPercentMin` | 5 | Lowest guild bank tax rate, a whole percentage |
| `RestrictGold.GuildBank.TaxPercentMax` | 5 | Highest guild bank tax rate; each deposit or withdrawal gets a random whole percentage from Min to Max |
| `RestrictGold.GuildBank.MinAmount` | 0 | Deposits and withdrawals below this many copper are not taxed |
| `RestrictGold.Trade.Announce` | 1 | Chat notice when a trade opens |

## Database

The SQL in `data/sql` is applied by the core's database updater.

- Characters: `mod_restrict_gold_treasury` (one row, the balance in copper) and
  `mod_restrict_gold_tax_log` (one row per taxed transfer).
- World: creature template `9500000`, NPC text `9500000` and creature spawns
  `9500000`-`9500011`. Change these in the SQL file if they clash with other custom content.

The agents are placed a few yards in front of a banker in each city. Use `.npc move` in game
if one stands badly.

## How the trade tax is applied

The core has no hook for a completed trade. It does call `OnPlayerMoneyChanged` for every gold
change and lets a module alter the amount. When a trade completes, each side is paid while both
trade windows are still attached and marked accepted, and the module recognises that moment:
the receiver is in an accepted trade and the incoming amount equals what the partner offered.

A module that changes the amount in the same hook before this one would stop the match, and
that trade would go untaxed.

## How the mail tax is applied

Every mail passes through `OnBeforeMailDraftSendMailTo` before it is written, and the hook can
change the gold in it. The module taxes mail whose sender is a character, that is not marked
as returned and does not use GM stationery. A cash-on-delivery payment is such a mail, sent by
the core from the buyer to the seller.

## How the guild bank tax is applied

The core calls `OnMemberDepositMoney` and `OnMemberWitdrawMoney` before the gold moves, each with
one amount that drives both sides of the movement.

- **Deposit.** The module takes the tax from the character in the hook and lowers the amount by
  it. Other modules can call the same core function for automatic contributions, so only a
  deposit that follows the client's own deposit request (seen in `CanPacketReceive`) is taxed.
- **Withdrawal.** The module notes the withdrawal in the hook and reduces the gold when it
  reaches the character in `OnPlayerMoneyChanged`, so the bank is debited in full.

A bot that deposits by calling the core function directly, without a client request, is not
taxed on the deposit.

## The tax log

`mod_restrict_gold_tax_log.source` holds `trade`, `mail`, `cod`, `guild_deposit` or
`guild_withdraw`. Guild bank rows carry the guild in `guild_id` and have 0 for the side that is
the bank. A table created by an earlier version gets the `guild_id` column added at startup.
