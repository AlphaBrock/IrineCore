# IrineCore GM Studio (Rust + gpui-kit)

A native Windows desktop tool for running an **IrineCore (Dragon Nest Cap 60)** server: look up game
data, build GM commands, send mail, and manage accounts and characters.

## Pages

- **Overview**: account, character, cash and mail totals, service status, recent actions.
- **Items and data**: items, monsters, maps, skills, NPCs, jobs, titles and quests, read from the
  game tables. Pick an entry to see its details and the GM commands that use it. Every
  split table with the same prefix is read the same way, so additive imports such as
  `itemtable_v739.dnt` need no extra setup; the table filter can list one table only.
- **Gear guide**: what each of the 24 second jobs should wear at every level range: sets, accessories and
  crests, with set effects, recipes and where this server hands each piece out. Hover a piece or a tag
  for the details; click a piece to copy its `/makeitem` command or add it to a mail. The data is embedded
  from `assets/gear-guide.json`, a snapshot made from the server tables and quest scripts; it does not
  follow later table changes.
- **Dungeon maps**: how to reach every nest, raid and dungeon. Pick one and a town to start from; the way
  is a row of zone maps with a pin on the gate or ticket seller to use. Click a map to see all its exits.
  Below are the modes with level, party size, weekly clears, entry ticket and their `/go` command. Gates
  come from `maptable.dnt`, `stagesettable.dnt` and the `eventareainfo.ini` of each zone, pictures from the
  client; only the ticket sellers are built in (`TICKETS` in `src/world.rs`).
- **Story and quests**: the main story of every class in order, plus side quests, daily quests and board
  requests. Each step is a card with the zone map and the NPC on it, or the dungeon with a link to the way
  there. Rewards, required quests and the full dialogue are on the same page. The data comes from
  `questtable.dnt`, `questrewardtable.dnt` and `script/talk_quest/*.xml`; only the first story quest of each
  class is built in (`STORY_STARTS` in `src/quests.rs`).
- **Mail**: to one character or to the whole server, with up to five attachments and gold. Pick the
  account and then the character from searchable lists filled by the database, or search all characters
  at once. Gear gets its table durability and a rolled option. Items arrive bound or sealed, with their
  reseal or trade count, as the item table says. Cash items go to the cash bag; server
  builds before December 2026 store them in the normal bag, where they cannot be used. Vehicles and
  pets cannot be claimed from mail, so the page refuses them; use `/makeitem`.
- **Accounts**: create, recharge, change the GM level, ban, delete.
- **Characters**: edit level, gold, fatigue, rebirth coins and skill points of an offline character;
  delete and restore. Only the changed values are written.
- **Timed cash**: the automatic payout rule, a manual payout, and the log.
- **GM commands**: slash and bot commands with the account level and place they need. Commands for one
  player let you pick the character. A unit test checks the list against the server source.
- **SQL**: run T-SQL on any of the five databases, with ready-made queries for common problems.
- **Settings**: server profiles, service ports, `.env` / INI / `docker compose ps` import, GameRes and
  client folders, light or dark theme.

## SQL page

- Read-only by default. Statements that contain a changing keyword are refused, and the run is rolled
  back at the end. This guards against mistakes; it is no substitute for a restricted SQL login.
- Changing data needs the "allow changes" switch and one confirmation per run. The whole script runs
  in one transaction and is committed only if every batch succeeds, unless the script commits by
  itself. Statements that SQL Server does not allow in a transaction, such as `ALTER DATABASE`,
  cannot be run here.
- `GO` lines split batches. The page shows up to 1,000 rows per result; reads stop after 30 seconds
  and changes after 120 seconds.
- `Ctrl+Enter` runs the script. Results can be copied as a table for a spreadsheet.

## Game data

No path has to be set. At start the tool uses the first of these that has the tables:

1. the `GameRes` folder set under Settings,
2. a `GameRes` or `env/GameRes` folder in or above the folder of the tool,
3. the client folder set under Settings,
4. a game client near the tool, on the desktop, in the usual user folders, or up to two folder levels
   deep on a local drive.

An unencrypted client holds the same tables as `GameRes`, so either one is enough. A configured folder
that is missing on this computer is skipped. If nothing is found, the items page asks for a folder.

## Pictures

Item, skill and job icons and NPC portraits come straight from the `.pak` files of the game client
(read-only, loaded on demand, no unpacking). The client folder is found as described
above. Encrypted official clients are not
supported. The game has no portrait for every NPC: the table does not name one, so the tool matches
the dialogue file name with the portrait file name and shows a plain symbol when there is no match.

## Build and run

```powershell
cd apps/gm-tool
cargo test
cargo run --release
```

Some tests need game files and are skipped without them. Point `IRINE_GAMERES` at a `GameRes` folder
and `IRINE_CLIENT` at an unencrypted client folder to run them; add `-- --nocapture` to see whether
they ran.

Settings are stored in `gm-tool.json` next to the working directory or the executable. The file holds
the database password, so do not share it.
