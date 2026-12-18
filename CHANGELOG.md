# Changelog

All notable changes to **IrineCore — OpenSource Dragon Nest Server Emulator** are documented in this file.

## [Unreleased]

### Level Cap Compile-Time Safeguards (`CAP_60` / `IRINE_LEVEL_CAP`)
- Added unified compile-time level cap architecture (`common/core/DNLevelCap.h`, CMake `-DIRINE_LEVEL_CAP=60` defining `CAP_60=1` & `IRINE_LEVEL_CAP=60`) so cap-specific gameplay features (`IRINE_FEATURE_WELLSPRING`, `IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH`, `IRINE_FEATURE_PREFIX_POTENTIAL` for Cap 60; `IRINE_FEATURE_TALISMAN_GAMEPLAY`, `IRINE_FEATURE_DRAGON_JADE_GAMEPLAY` for Cap 70+) are cleanly isolated on a single `master` branch without maintaining divergent per-cap branches.

### Player-Bots Enhancements (`modules/Player-Bots/`)
- Upgraded AI party bots to equip **full 13/13 regular gear** (including all 4 accessories), **full 16/16 cash costumes** (slots `0..15`, including main/sub cash weapons and `CASHEQUIP_EFFECT` slot 15), **full 20/20 crest/heraldry slots** (8 Enhancement + 4 Skill + 1 Special + 3 Cash + 4 stat-scored Dragon Expedition), and **Cap 60 Wellsprings** (`ITEMTYPE_SOURCE = 90` from `itemtable_source.dnt`).
- Added **bot-party-only global buffs** (`CDnPlayerActor::ApplyBotPartyGlobalBuffs` / `RemoveBotPartyGlobalBuffs`, configurable under `[PartyBuffs]` in `Player-Bots.ini`) that boost party P.Atk/M.Atk, P.Def/M.Def, Max HP/MP, Move Speed (compatible with Acrobat Spirit Boost), and Final Damage ONLY while in a party with AI bots and disappear immediately upon leaving the bot party, despawning bots, or returning to village.
- Accelerated proactive bot party skill buffing and extended **smart dodging** (`SmartDodgeAllFoes=1`) from Elites/Bosses to **all foes** (Normal, Champion, Elite, Boss) with action-signal, projectile, learned-memory, and melee-swing cone evasion.
- Added toggleable bot survivability controls in `Player-Bots.ini` under `[Survivability]`: `BotImmortal`, `BotUnlimitedHP`, and `BotUnlimitedMP`.

### Gameplay Fixes, Staff Identity & Automated Cash Rewards
- Fixed item crafting in stages/dungeons bug on both **server** (`DNGameServer` `DnItemTask`, `DNUserBase`, `DNUserItem`, `DNGameServerScriptAPI`) and **client** (`DnItemCompoundNotifyDlg`, `DnMainMenuDlg`, `DnInterface`, `DnLocalPlayerActor`, `DnInvenSlotDlg`): crafting HUD icon, menu, remote crafting items, and crafting packets are now restricted strictly to Villages.
- Added automatic **GM / Developer staff identity** (`common/core/DNStaffIdentity.h`, `CDNGameDataManager::GetStaffAppellationArrayIndex`, `CDNAppellation::EnsureStaffAppellation`): automatically grants & equips the matching title if it exists in `appellationtable.dnt` (e.g. `[GM]` AppID `1162` on Cap 60), and automatically prepends `[GM] ` or `[Dev] ` before the character's in-game display name when no matching title exists (e.g. `AccountLevelCode = 100` Developer), while preserving raw DB names for whispers/invites/lookups.
- Added **Timed Cash Reward system via SQL Server Agent** (`data/sql/updates/2026_12_19_01_timed_cash_reward.sql`, `deploy/mssql/scripts/setup-cash-reward-agent.sql`, and `MSSQL_AGENT_ENABLED=true` in `docker-compose.yml` / `deploy/mssql/docker-compose.yml`) defaulting to 1,000 Cash every 1 hour with live customization of hours, seconds, cash amount, and online-only filtering via `DNMembership.dbo.P_SetTimedCashRewardConfig`.
- Added complete **[GM, QA & Player-Bots Commands Reference](docs/guides/GM_COMMANDS.md)** covering all 27 GM commands, 157 QA commands, and Player-Bots party chat commands.

### Linux Server Port, Compatibility & Optimization
- Completed full native Linux (`x86_64`) server cluster parity across all 7 daemons (`DNLogServer64`, `DNDBServer64`, `DNCashServer64`, `DNLoginServer64`, `DNMasterServer64`, `DNVillageServer64`, `DNGameServer64`) with automated Microsoft ODBC Driver 18 installation (`deploy/linux/install-odbc.sh`).
- Reduced server memory and CPU footprint for lightweight hosting (4 GB RAM / 1+ CPU core minimum): lazy `.dnt` table loading with lock-free atomic cache, compact sorted-vector `CDNTableFile` primary-key index with fallback scans, selective server-only resource indexing, `IRINE_BUILD_TOOLS=OFF` default for server builds, Lua GC cleanup after script loads, and dynamic `CSocketContext` pool growth.
- Fixed Linux runtime & gameplay parity issues:
  - Fixed `epoll` socket lifecycle, `AttachSocket` worker registration, and `SocketContextMgr` thread-safe locking (`common/networking/`).
  - Fixed `CTimeSet` SQL `NULL` date (`0-0-0`) handling and `P_GetSecondAuthStatus` ODBC `SQLLEN` output binding (eliminating false 2nd-password reset popups).
  - Fixed `CMultiSmartPtrBase` non-first/virtual-base initialization under the Itanium C++ ABI (`CDnWorldProp`, `CDnActor`).
  - Fixed NPC dialogue & Lua quest loading on Linux (`CDNGameDataManager::ReadTalkFile`, `MultiByteToWideChar` partial-copy Win32 parity, `DnScriptManager::LoadScript` UTF-8 byte length & `/` tokenization).
  - Replaced unsafe `memset` calls on non-trivial structs containing `std::vector` (`TCashCommodityData`, `TCashPackageData`, `TPvPGameModeTable`, etc.) with safe value-initialization.
  - Fixed nested synchronous `OnRecvMessage` calls in `DNDBServer` (`DNStatusTask`, `DNMasterSystemTask`, `DNItemTask`, `DNFarmTask`, `DNCashShopTask`, `DNBestFriendTask`) passing unclamped packet `cThreadID` instead of worker `nThreadID` (preventing `WorldDB not found` errors and cross-thread ODBC races when `ThreadMax < THREADMAX`).
  - Added daemon-mode console handling (`ServerConsole::ReadCommand`) to prevent detached `CMD>` log flooding.
  - Rewrote `SetBitFlag` / `GetBitFlag` (`common/utilities/SundriesFunc.cpp`) to be unsigned-safe across all 32 bits.

### Player-Bots & Cap 60 Parity
- Fixed AI bots spawning without cash weapon and sub-weapon costumes (`modules/Player-Bots/src/DnAIBotBuildData.cpp`): indexed multi-equip weapons (`_EquipTypeSub1` / `_EquipTypeSub2`), filtered invalid skins/guild weapons/missing `Ar_Quiver.skn` entries, indexed clean Cap 60 cash quivers, prioritized weapon-backed complete cash armor sets, matched bot cash weapons to armor sets, and preserved Academic glove animations in `CDnWeapon::RecreateCashWeapon`.
- Disabled AI bot talisman auto-equipping by default (`MatchPlayerTalismans=0` in `Player-Bots.ini`) to align with Cap 60 (Talismans and Dragon Jades are Cap 70 systems).
- Prevented AI bots from triggering `DNAuthManager::QueryStoreAuth` DB errors on dungeon exit.

### Docker (Linux & Windows) & Documentation
- Fixed Docker deployment for both Linux and Windows Docker Desktop: pinned `Dockerfile` to `ubuntu:24.04` (matching `msodbcsql18` repo) with `lld` and `/irinecore/defaults/` template backups; auto-seeded empty host bind mounts and stripped Windows CRLF in `apps/docker/entrypoint.sh`; consolidated `./log`, `./Log`, and `./logs` into the mounted logs volume; added `IRINE_PUBLIC_IP` / `IRINE_PRIVATE_IP` overrides in `CIocpManager` and `CRUDPSocketFrame`; exposed `DNGameServer64` TCP port `15000` and `MSSQL_MEMORY_LIMIT_MB=2048` in `docker-compose.yml`; added `modules/` SQL mount to `deploy/mssql/docker-compose.yml`; updated `deploy-{all,infra}.{sh,ps1}` and `irine.{sh,ps1}` to auto-create `.env` and bind-mount folders.
- Added comprehensive manual account creation guide ([`docs/deployment/ACCOUNT_CREATION.md`](docs/deployment/ACCOUNT_CREATION.md)) covering Navicat, SSMS, DBeaver, Azure Data Studio, and `sqlcmd` for deployments without a web registration page.
- Updated `LINUX_SETUP.md`, `DEPLOYMENT_GUIDE.md`, `deploy/mssql/README.md`, `tools/README.md`, and `.github/README.md`, removing all hardcoded personal/machine paths.

## [1.0.0] - 2026-11-20

### Architecture & Build System
- Established unified cross-platform CMake build hierarchy (`deps/`, `common/`, `modules/`, `src/{cmake,server,client}/`, `tests/`).
- Isolated OS-specific implementations behind `common/platform/{interfaces,windows,linux}` (`irine_platform`).
- Replaced proprietary DirectX 9 SDK math headers with portable C++ math library (`deps/etmath/EtMathPortable.h`).
- Standardized `cmake --install` / `make install` distribution staging into `env/dist/` (`config/`, `module/`, `systems/`, `<server-binaries>`, `<dlls>`).
- Added multi-stage `Dockerfile`, `docker-compose.yml`, and `apps/{compiler,installer,docker}/` automation scripts.

### Modular Extensions (`modules/`)
- Standardized module layout: `modules/<ModuleName>/{src,modules,resource,data,CMakeLists.txt}`.
- Built `Player-Bots` (`mod_player_bots`) as a standalone static library with per-module configuration templates installed to `env/dist/module/`.

### Compatibility & Testing
- Preserved 100% wire compatibility with the unmodified Windows `DragonNest.exe` Cap 60 client and external SQL Server databases (`DNMembership`, `DNWorld`, `DNServerLog`).
- Added automated `CTest` verification suite (`IrineCoreTestSuite`) covering platform/math, module framework, wire packet ABI, and server configuration integrity.
