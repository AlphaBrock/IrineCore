# Changelog

All notable changes to **IrineCore — OpenSource Dragon Nest Server Emulator** are documented in this file.

## [Unreleased]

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
