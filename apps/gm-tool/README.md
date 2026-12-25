# IrineCore GM Studio (Rust + gpui-kit)

A native Windows desktop tool for running an **IrineCore (Dragon Nest Cap 60)** server: look up game
data, build GM commands, send mail, and manage accounts and characters.

## Pages

- **Overview**: account, character, cash and mail totals, service status, recent actions.
- **Items and data**: items, monsters, maps, skills, NPCs, jobs, titles and quests, read from the
  local `GameRes` tables. Pick an entry to see its details and the GM commands that use it. Every
  split table with the same prefix is read the same way, so additive imports such as
  `itemtable_v739.dnt` need no extra setup; the table filter can list one table only.
- **Mail**: to one character or to the whole server, with up to five attachments and gold. Gear gets
  its table durability and a rolled option. The server puts mailed cash items into the normal bag,
  where they most likely cannot be used, so the page warns and suggests `/makeitem`.
- **Accounts**: create, recharge, change the GM level, ban, delete.
- **Characters**: edit level, gold, fatigue, rebirth coins and skill points of an offline character;
  delete and restore. Only the changed values are written.
- **Timed cash**: the automatic payout rule, a manual payout, and the log.
- **GM commands**: slash and bot commands with the account level and place they need. A unit test
  checks the list against the server source.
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

## Pictures

Item, skill and job icons and NPC portraits come straight from the `.pak` files of the game client
(read-only, loaded on demand, no unpacking). The client folder is searched up to two levels below the
folders that contain the tool, or can be set under Settings. Encrypted official clients are not
supported. The game has no portrait for every NPC: the table does not name one, so the tool matches
the dialogue file name with the portrait file name and shows a plain symbol when there is no match.

## Build and run

```powershell
cd apps/gm-tool
cargo test
cargo run --release
```

Two tests need game files and are skipped without them. Point `IRINE_GAMERES` at a `GameRes` folder
and `IRINE_CLIENT` at an unencrypted client folder to run them; add `-- --nocapture` to see whether
they ran.

Settings are stored in `gm-tool.json` next to the working directory or the executable. The file holds
the database password, so do not share it.
