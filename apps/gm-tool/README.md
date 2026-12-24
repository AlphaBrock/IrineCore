# IrineCore GM Studio (Rust + gpui-kit)

A native, GPU-accelerated desktop GM operations console for **IrineCore (Dragon Nest Cap 60)**, built with Rust and `gpui-kit`, styled after the Plume MicaAlt floating-panel design system.

## Key Features

- **Plume-Inspired Native UI & Windows 11 MicaAlt**:
  - Windows 11 22H2+ (build >= 22621) translucent `MicaAltBackdrop` outer frame with 16px rounded floating navigation rail and workspace canvas, automatic DWM immersive dark-mode synchronization, crisp `Microsoft YaHei UI` + `Consolas` font stack, and single Action Blue (`#006CCA`) interactive accent.
  - Graceful solid-surface fallback on Windows 10 and instant Light/Dark + Glass/Solid toggles.
- **Multi-Profile Server Connection & Custom Port Manager**:
  - Save, switch, duplicate, and delete multiple server connection profiles (local dev, Docker, remote VPS).
  - Configure independent SQL Server host/port/credentials, override all 5 IrineCore database names (`DNMembership`, `DNWorld`, `DNServerLog`, `DNGSM`, `DNStaging`), and set a separate default game-cluster host.
  - Full CRUD editor for all cluster TCP service endpoints/ports (SQL Server, Nginx Patch Web, `DNLogServer64`, `DNDBServer64`, `DNCashServer64`, `DNMasterServer64` Village/Game, `DNLoginServer64`, `DNVillageServer64`, `DNGameServer64`, plus any user-defined custom ports), with per-row enable/disable switches, 1-click **LAN Docker (5 exposed ports)** vs **Local Full (10 ports)** presets, clipboard `docker compose ps` auto-import, `.env` / `env/dist/config/*.ini` import, single-node latency test, and full cluster probe.
- **Full Cap 60 Game Data Explorer & System Mail Composer**:
  - Parses local `GameRes` `.dnt` tables + `uistring.xml` into 8 virtualized tabs: **Items**, **Monsters**, **Maps**, **Skills**, **NPCs**, **Jobs**, **Titles**, and **Quests**.
  - Joins `itemtable*.dnt` with `partstable*.dnt`, `weapontable*.dnt`, `glyphskilltable.dnt`, and `jobtable.dnt` to provide 30 granular item categories (Weapons, Armor, Accessories, Cash Weapons, Costumes, 3-Piece Set, Wings, Tails, Decals, Fairies, Enhancement/Skill/Special Crests, Talismans, Jewels/Codes, Sources, Mounts, Pets, Titles, Skill Books, Coupons, Seals, Boxes, Cubes, Consumables, Utility, Quests, Farm/Cook/Fish, Materials), 37 equipment-slot & weapon-subtype filters, class-tree job filtering, level range (`min..max`), rank (`D/C/B/A/S/L/Ancient`), normal/cash source, listing date, and exact `.dnt` table filter. Every split table sharing a prefix is read the same way, so additive imports such as `itemtable_v739.dnt` / `partstable_v739.dnt` / `weapontable_v739.dnt` / `cashcommodity_v739.dnt` show their own slot, class, stats, price, and sale state; pick `itemtable_v739.dnt` in the table filter to list only those. Items whose shop row has no `_SyncDate` show a dash placeholder as the listing date.
  - Item icons in the list and detail panel, cropped from the `ItemIconNN.dds` atlases inside the game client's `.pak` files (read-only, loaded on demand, no unpacking). The client folder is searched up to two levels below the folders that contain the tool, or can be set under Settings; encrypted official clients are not supported. The client only ships 50x50 item icons; click the one in the detail panel to enlarge it, smoothed or as raw pixels.
  - Live `/makeitem <ItemID> <Count> <Enchant> <Potential> <Option> <CashDays>` command builder bar (plus `/summonmob`, `/go`, `/changejob`, `/setquest` on their respective tabs) and collapsible right-hand System Mail Composer drawer (`P_SendSystemMail` & `P_AddMailSchedules`).
- **Account, Character, Timed Cash & GM Command Operations**:
  - Manage accounts (`P_AddAccount`, GM privilege sync to `DNWorld.dbo.Characters`, `LockFlag`, `P_AddCashIncome`, `P_AddPetalIncomeByAdmin`).
  - Safe offline character editing directly on `CharacterStatus` (avoiding `P_ModCharacterLevel` anti-cheat traps), soft-delete restore, Timed Cash Reward controller, and offline GM/QA/Player-Bots command studio.

## Build & Run

```powershell
cd apps/gm-tool
cargo test
cargo run --release
```

Configuration is persisted to `gm-tool.json` alongside the working directory or executable (legacy v0.1 configs migrate automatically).
