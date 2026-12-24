# Changelog

All notable changes to **IrineCore — OpenSource Dragon Nest Server Emulator** are documented in this file.

## [Unreleased]

### Level Cap Compile-Time Safeguards (`CAP_60` / `IRINE_LEVEL_CAP`)
- Added unified compile-time level cap architecture (`common/core/DNLevelCap.h`, CMake `-DIRINE_LEVEL_CAP=60` defining `CAP_60=1` & `IRINE_LEVEL_CAP=60`) so cap-specific gameplay features (`IRINE_FEATURE_WELLSPRING`, `IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH`, `IRINE_FEATURE_PREFIX_POTENTIAL` for Cap 60; `IRINE_FEATURE_TALISMAN_GAMEPLAY`, `IRINE_FEATURE_DRAGON_JADE_GAMEPLAY` for Cap 70+) are cleanly isolated on a single `master` branch without maintaining divergent per-cap branches.
- Hid the **Talisman system and Talisman tabs** on `CAP_60` (`!IRINE_FEATURE_TALISMAN_GAMEPLAY`) across client UI (Character Status Panel `ID_RADIOBUTTON5`, Inspect Player Panel `ID_RBT_TALISMAN`, Item Compound Renewal tab, NPC Trade Shop Talisman tab, and Inventory right-click equip/expansion) and rejected server-side Talisman slot open / move operations (`CDNUserItem`) while preserving full binary wire-protocol ABI compatibility.

### Player-Bots Enhancements (`modules/Player-Bots/`)
- Parties of 2-4 players can now enter the 8-player Nests that need at least 5 (Sea, Green, Desert and Black Dragon); bots take the open seats up to 8 (`FillShortRaidParties`, on by default). Ordinary dungeons still get bots only for a single player. Needs a client built from this version. Bots copy the party leader's level and gear, cover the roles no player has, follow the leader and protect every player. They cannot become party leader and are left out when the party returns to a village.
- Reworked how AI party bots pace dungeon and Nest fights (new `[PartyTactics]` section in `Player-Bots.ini`; each rule can be switched off on its own):
  - Bots attack only after the player attacks, a foe attacks the party, or `bot attack` is used (`WaitForPlayerPull`).
  - Against normal foes one bot helps with the player's target while the others take the foes attacking the player or a healer (`SplitTrashTargets`), and all of them help a player who is low, knocked down or surrounded (`RescuePlayer`).
  - The whole bot party uses at most one ultimate every 8 seconds and none in the first 6 seconds of a fight (`UltimateIntervalSec`, `FightOpenerSec`). A boss below 35% HP no longer triggers a joint burst (`BurstOnLowBossHp`).
  - Bots need 0.25-0.45 seconds to notice an attack, overlook 10% of them (never room-wide attacks or stomps), and sidestep weak attacks of normal foes instead of tumbling.
  - Bots of one party get different styles: steady, aggressive or protective (`Personalities`).
- **Changed default:** bots still cannot die, but now lose HP and spend MP (`BotUnlimitedHP=0`, `BotUnlimitedMP=0`). They save MP, need heals, fall back below `BotRetreatHpPercent` and recover with `BotRecoverPercent`. Set both to `1` for the old behavior. A player below 60% HP is always healed before bots.
- Added `BotPartyDamageLimit` (off by default), which caps the damage of all bots together; `150` is about one and a half bots.
- Party callouts are now read from the UTF-8 file `Player-Bots-Callouts.conf` (Chinese by default) and warn about attacks from behind, room-wide attacks, low HP and being surrounded.
- Fixed bots ignoring monster attacks whose name contains `Down`, `Move`, `Hit`, `Stand` or `Die`, such as `Attack_Down_Left` and `Attack31_CliffMove`.
- Fixed learned skill ranges shrinking after a single miss. A range now shrinks after three misses in a row, never below a distance that already hit, and misses on a target that walked away do not count.
- Added one `[AIBot] StageSummary` log line per stage with damage shares, ultimates, tumbles and who started the fights.
- Added a `[Damage]` section to `Player-Bots.ini` (`BotDamagePercent=30`, with optional `BotDamagePercentHard` / `BotDamagePercentMaster` / `BotDamagePercentAbyss` overrides) that scales the damage AI bots and their summons deal to monsters, including damage over time, so bots no longer one-shot Master dungeons. Player damage, monster damage, heals, and buffs are unchanged, and tank bots keep the threat of their unscaled damage. Set `BotDamagePercent=100` to restore the old behavior.
- Upgraded AI party bots to **learn and actively use ALL skills of their chosen final class** (`LearnAllClassSkills=1` in `Player-Bots.ini`): includes Base + 1st Job + 2nd Job skills, default class starter skills, EX `EnchantPassive` upgrades, both Lv40 Ultimates, `ActiveToggle`/`TimeToggle`/`Aura`/`ActiveToggleForSummon`/`SummonOnOff` (fixing Alfredo vs Mecha Duck collision), `StanceChange` skills (`FlashStance`, `HackingStance`, `SiegeStance`, `Demolition`, `StanceOfFaith`) with active stance follow-up inputs, detonation actives, and smart skill-rotation variety so bots showcase their full class kit instead of repeating 2–3 fillers.
- Upgraded AI party bots to equip **full 13/13 regular gear** (including all 4 accessories), **full 16/16 cash costumes** (slots `0..15`, including main/sub cash weapons and `CASHEQUIP_EFFECT` slot 15), **full 20/20 crest/heraldry slots** (8 Enhancement + 4 Skill + 1 Special + 3 Cash + 4 stat-scored Dragon Expedition), and **Cap 60 Wellsprings** (`ITEMTYPE_SOURCE = 90` from `itemtable_source.dnt`).
- Added **bot-party-only global buffs** (`CDnPlayerActor::ApplyBotPartyGlobalBuffs` / `RemoveBotPartyGlobalBuffs`, configurable under `[PartyBuffs]` in `Player-Bots.ini`) that boost party P.Atk/M.Atk, P.Def/M.Def, Max HP/MP, Move Speed (compatible with Acrobat Spirit Boost), and Final Damage ONLY while in a party with AI bots and disappear immediately upon leaving the bot party, despawning bots, or returning to village.
- Accelerated proactive bot party skill buffing and extended **smart dodging** (`SmartDodgeAllFoes=1`) from Elites/Bosses to **all foes** (Normal, Champion, Elite, Boss) with action-signal, projectile, learned-memory, and melee-swing cone evasion.
- Added toggleable bot survivability controls in `Player-Bots.ini` under `[Survivability]`: `BotImmortal`, `BotUnlimitedHP`, and `BotUnlimitedMP`.
- Added **PvP bots**: when the room master starts a normal Round or Respawn room (1v1 to 4v4) without enough players, bots fill both teams. They read player actions with a human-like reaction delay, dodge, punish misses, follow up on staggers, hold class spacing and spread over the enemy team (at most two bots attack one player at a time). During a match they learn an opponent's repeated attacks and which of their own skills land, use the moment after a wasted dodge, and make more mistakes under pressure. One combo is limited in HP share and skill count for the whole bot team, after which the bots back off. Bots take normal damage, can die, use MP, and copy the room master's level, gear, costume, crest and skill investment. Difficulty (`Easy`/`Normal`/`Hard`) and single overrides are under `[PvP]` in `Player-Bots.ini`. Bot matches give no PvP EXP, records or PvP mission progress and do not allow joining midway.

### Gameplay Fixes, Staff Identity & Automated Cash Rewards
- Fixed **Stage / Hardcore Nest Time-Attack & PvP countdown timer bug** (`DnHardCoreModeTimeAttackDlg.cpp`, `CDnMODCustom3Dlg.cpp`, `DnPVPBaseHud.cpp`, `DnPetTask.cpp`): eliminated 32-bit `float` truncation of 64-bit `__time64_t` Unix timestamps (which caused 128-second freezes and sudden jumps at modern epoch timestamps), unified single-snapshot timestamp reads, and derived `MM : SS : CC` (`00..99`) consistently from remaining centiseconds (fixing out-of-sync `100` centisecond readouts and dead negative-minute clamps).
- Fixed **client FMOD audio mixer thread crash** (`0xC0000005` in `FMOD_Resampler_Linear` when non-finite `NaN`/`Inf` 3D audio coordinates bypassed Release-build `FMOD_CHECKFLOAT` and `ChannelSoftware::setFrequency` clamps, converting `mSpeed.mValue` to `INT64_MIN` and skipping end-of-buffer checks in `DSPWaveTable::read`): added `/fp:fast`-safe IEEE-754 finite checks in `EtSoundChannel`, `EtSoundEngine`, `ChannelI`, `SystemI`, `ChannelSoftware`, `DSPWaveTable`, `DSPResampler`, and `DnActionSignalImp`, plus double-precision speed clamping and 64-bit wavetable bounds guards.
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
- Added **automatic Cap 60 `GameRes` download & extraction** from GitHub Releases (`Cap60GameRes.7z`) for Docker and standalone hosts (`apps/docker/download-gameres.sh`, `apps/docker/download-gameres.ps1`, `irine-gameres-init` one-shot init service in `docker-compose.yml`, `p7zip-full` in `Dockerfile`, `./irine.sh gameres download` / `.\irine.ps1 gameres download`, and `IRINE_GAMERES_AUTO_DOWNLOAD` / `IRINE_GAMERES_URL` in `.env.example`).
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
