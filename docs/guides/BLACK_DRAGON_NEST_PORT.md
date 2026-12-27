# Black Dragon Nest (Cap 60) Port Guide

This guide documents the engine extensions and reproducible data pipeline used to port the full
Black Dragon Nest (Gates 1-6, Standard/Practice/Hardcore modes, Cap 60 equipment, set bonuses,
drops, and achievements) to IrineCore.

## 1. Engine Extensions

Three core engine changes enable native compatibility with official Black Dragon Nest action files
and server monster AI scripts without lossy offline conversion:

1. **Native ACT v1-v6 Loader & Unknown Signal Filtering**
   (`common/EtActionCoreBase/EtActionCoreMng.{h,cpp}`, `EtActionSignal.cpp`, `game/combat/SignalHeader.h`):
   - Supports per-action trailing metadata for ACT versions 1 through 6 (including the v6 per-signal
     trailer byte when `extraBuf[13] != 0`).
   - Refactored `LoadActionMulti` to read each concatenated sub-file using its own header version.
   - Filters unsupported high-version signal IDs (`!IsKnownSignalIndex`) cleanly after stream-aligned
     skipping, and fixes `SkipSignal` for strings >= 4096 bytes.
2. **`STE_ChangeAxis` (Signal 127) Rotation Angle**
   (`game/combat/SignalHeader.h`, `src/server/DNGameServer/DnMonsterActor.{h,cpp}`, `src/client/DragonNest/DnMonsterActor.{h,cpp}`):
   - Reads `ChangeAxisStruct::fAngle` instead of hardcoding a 180-degree view flip.
   - Rotates the monster facing axis by `EtToRadian(fAngle)` when non-zero while preserving legacy
     180-degree reversal when `fAngle == 0.0f` for full Cap 60 backward compatibility.
3. **Server AI `g_Lua_RandomSkill`, `skill_random_index`, and `globalcooltime1`**
   (`src/server/DNGameServer/MAAiSkill.{h,cpp}`, `MAAiScript.{h,cpp}`, `MAAiChecker.cpp`):
   - Adds weighted random skill selection supporting official 3-level, 2-level, and flat 1-level
     `g_Lua_RandomSkill` tables with per-entry `next_lua_skill_index` overrides and condition checkers.
   - Pre-filters random-skill candidates before `TargetCheck` to avoid spurious aggro mutations.
   - Supports `globalcooltime1` alongside `globalcooltime` and existing `PRE_FIX_68096` multi-slot cooldowns.
4. **Black Dragon StateBlow Support & Fixes**
   (`game/characters/DnBlowDef.h`, `game/combat/DnDeliveryHPBlow.{h,cpp}`,
   `game/combat/DnDuplicateExplosionAndPassByDisconnectBlow.{h,cpp}`, `game/combat/DnBlowParamUtil.h`,
   `game/combat/DnExtendedCombatBlows.{h,cpp}`, `game/combat/DnFearBlow.{h,cpp}`,
   `game/combat/DnBasicBlow.cpp`, `game/combat/DnCreateBlow.cpp`, `game/combat/DnStateBlow.cpp`):
   - Adds native `BLOW_302` (`CDnDeliveryHPBlow`, Gate 2 Valine HP delivery by `EventAreaID`),
     `BLOW_319` (`CDnDuplicateExplosionAndPassByDisconnectBlow`, Gate 4 Ruin 2-stack explosion +
     disconnect transfer), and `BLOW_326` (marker state).
   - Fixes `BLOW_314` (`CDnDecreaseSuperArmorBlow`, attacker check + dual-token probability),
     `BLOW_308` (4 client + server untargetable hooks), `BLOW_305` (`CDnFearBlow` probability,
     client input/camera locks, dissolve, battle-mode cleanup), and `api_trigger_BuffFromActor`
     default duration fallback when `nDelay == 0`.
5. **Unit Test Coverage**: `tests/unit/TestActAndAiExtensions.cpp` and `tests/unit/TestBlowFixes.cpp`
   verify ACT v1-v6 parsing, unknown signal filtering, `STE_ChangeAxis`, mixed-version
   `LoadActionMulti`, `g_Lua_RandomSkill`, and StateBlow parameter/math/enum invariants.

## 2. Reproducible Data & Patch Pipeline

All asset/DNT scripts live under `tools/black_dragon_nest/` (pure Python 3 standard library, no
hardcoded paths). Supply your local Cap 60 baseline `GameRes`, reference server `GameRes`, and
optional reference client PAK directory:

```powershell
# 1. Generate all 19 Cap 60 DNT tables, UIString updates, and _asset_manifest.json
python tools/black_dragon_nest/build_dnt.py `
  --gameres <cap60_gameres> `
  --ref-gameres <ref_server_gameres> `
  --v739-ref <optional_unpacked_client_ref> `
  --staging <staging_dir>

# 2. Stage 8 maps (standard + hardcore), props, Cap 60 trigger adapters, official AI, and transitive VFX/SFX
python tools/black_dragon_nest/build_assets.py `
  --gameres <cap60_gameres> `
  --ref-gameres <ref_server_gameres> `
  --v739-client <ref_client_pak_dir> `
  --dnpacker <path_to_dnpacker_exe> `
  --staging <staging_dir>

# 3. Verify schema alignment, zero ID collisions, 100% projectile coverage, and zero unintended overwrites
python tools/black_dragon_nest/verify_staging.py `
  --gameres <cap60_gameres> `
  --staging <staging_dir>

# 4. Pack v10 client patch (with leading-backslash fix) and optionally deploy to an isolated testserver
python tools/black_dragon_nest/pack_patch.py `
  --staging <staging_dir> `
  --dnpacker <path_to_dnpacker_exe> `
  --out-pak <output_dir>/Patch_BlackDragon_Full_Test.pak `
  --deploy-gameres <testserver_gameres> `
  --deploy-client <testserver_client>
```

## 3. Cap 60 Scaling & Compatibility Notes

- **Maps & Modes**:
  - Standard: `14501` (`AA_BlackDragon_NestA_1`) -> `14502` (`A_2`) -> `14503` (`B`) -> `14504` (`C_Boss`), entry `14451` (Lv 60, 1-8 players, ticket `268449284`).
  - Practice: `14521`-`14524`, entry `14521` (Lv 60, no ticket, 0.4x HP / 0.5x Atk).
  - Hardcore: `14526`-`14529` (`Hell_AA_BlackDragon_Nest*`), entry `14526` (Lv 60, ticket `268449285`, 1.5x HP / 2.0x Atk, Hardcore AI).
  - Portals wired into `stagesettable.dnt` (`35112`, `35116`, `35005`) and `stagecleartable.dnt` (`14300`, `14310`).
- **Bosses & Skills**:
  - Boss base stats follow the Cap 60 Desert Dragon ruler (base HP `839,034`, Atk `27,648-30,413`) with HP weights 480 (Baropa), 600 (Umbara), 720 (Meruka), 768 (Titanion), and 1500 (Pather Phases 1-4).
  - Phase 4 Pather (`503696`) uses dedicated SkillGroup `467` (including claw skills `34881` and `34882`).
  - Legacy Cap 60 `monstercompoundtable.dnt` typos (`21017/21019/21020/21021/21028`) are corrected automatically.
  - Black Dragon StateBlows (`302`, `319`, `326`) are preserved natively with Cap 60 numeric scaling (`34749`: `"2000;655;1000000;"`; `34821`: `"2000000"` / `30000 ms`), while high-cap flat damage values (`BLOW_42` burn, `BLOW_161` bonus hit) are capped to Cap 60 ranges.
- **Equipment, Sets, Drops, Achievements**:
  - All 63 Black Dragon gear items are adjusted to Level 60 (weapons = Desert Dragon x 1.45, armor = Desert Dragon x 1.25) with all missing models staged.
  - All 8 class and accessory sets (`864027220`, `864027258`-`864027264`) are generated in `setitemtable_bd.dnt` scaled to Cap 60.
  - Achievements `3500`-`3544` and `3706` are updated from Level 70 to Level 60.
- **Trigger Adapters**:
  - `s18_lodingfinishcheck.lua` compares integer `api_trigger_CheckPlayState(g_room) == 7` (`_GAME_STATE_PLAY`).
  - `msg17_imagestring.lua` routes boss/NPC story banners through native `api_user_UserMessage` type `6`.
  - `nestcleardrop.lua` supports DropType 8/9/10, Hardcore maps `14526`-`14529`, and direct boss-room warps.
