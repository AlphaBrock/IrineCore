// =============================================================================
// IrineCore — tests/integration/TestModuleFramework.cpp
// Integration tests for the IrineCore ModuleRegistry & ModuleLoader.
// Works cleanly whether all modules are enabled, selectively disabled, or all disabled.
// =============================================================================
#include "ModuleRegistry.h"
#include "ModuleLoader.h"
#ifdef IRINE_MOD_PLAYER_BOTS
#include "PlayerBotsModule.h"
#endif
#ifdef IRINE_MOD_MAP_WARP
#include "MapWarpModule.h"
#endif
#include <cmath>
#include <cstdio>

int RunIntegrationTests(const WCHAR* moduleConfigDirPath)
{
    int failures = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) { std::fprintf(stderr, "  [FAIL][Integration] %s\n", msg); ++failures; }
        else       { std::printf("  [PASS][Integration] %s\n", msg); }
    };

    check(Irine::Modules::LoadAllModules(moduleConfigDirPath),
          "Irine::Modules::LoadAllModules loaded all enabled module .ini files");

    auto& reg = Irine::Modules::ModuleRegistry::Instance();

    // Auto-verify every registered module resolves its config dynamically without hardcoding
    for (const auto& mod : reg.GetModules())
    {
        const std::wstring cfgPath = Irine::Modules::ResolveModuleConfigPath(moduleConfigDirPath, mod.get());
        check(!cfgPath.empty(), "Module config path auto-resolved from module registry");
    }

    // Verify .ini.dist fallback resolution when only <Mod>.ini.dist exists
    {
        const std::wstring baseDir = (moduleConfigDirPath && moduleConfigDirPath[0]) ? moduleConfigDirPath : L".";
        const std::wstring sep = (!baseDir.empty() && baseDir.back() != L'/' && baseDir.back() != L'\\') ? L"/" : L"";
        const std::wstring distPath = baseDir + sep + L"__irine_dist_test__.ini.dist";
        if (FILE* f = std::fopen(std::string(distPath.begin(), distPath.end()).c_str(), "wb"))
        {
            std::fputs("[Test]\nEnable=1\n", f);
            std::fclose(f);
            const std::wstring resolved = Irine::Modules::ResolveModuleConfigPath(moduleConfigDirPath, L"__irine_dist_test__", nullptr);
            check(resolved == distPath, "ResolveModuleConfigPath falls back cleanly to <Mod>.ini.dist");
            std::remove(std::string(distPath.begin(), distPath.end()).c_str());
        }
    }

#ifdef IRINE_MOD_PLAYER_BOTS
    {
        using namespace Irine::Modules;
        auto* bots = dynamic_cast<PlayerBotsModule*>(reg.GetModule("Player-Bots"));
        check(bots != nullptr && bots->IsEnabled(), "Player-Bots module registered and enabled");
        if (bots)
        {
            check(!bots->ShouldAutoSummonBots(0, false) && !bots->ShouldAutoSummonBots(1, false),
                  "Player-Bots excluded on Easy (0) and Normal (1) difficulty stages");
            check(bots->ShouldAutoSummonBots(2, false) && bots->ShouldAutoSummonBots(3, false) && bots->ShouldAutoSummonBots(4, false),
                  "Player-Bots active on Hard (2), Master (3), and Abyss (4) difficulty stages");

            // Verify expanded INI sections loaded cleanly via GetActiveConfig()
            const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
            check(cfg.syncLevelToPlayer && cfg.unlockJobByLevel && cfg.resyncOnStageTransition,
                  "Player-Bots [Scaling] config loaded");
            check(cfg.gearSyncMode == GEAR_SYNC_MATCH_PLAYER && cfg.matchPlayerEnchant && cfg.matchPlayerGlyphs &&
                  cfg.fullBotGear && cfg.fullBotCostume && cfg.fullBotCrests && cfg.equipBotWellsprings &&
                  !cfg.matchPlayerCashCostumes && !cfg.matchPlayerTalismans,
                  "Player-Bots [Gear] config loaded (full gear/costume/crests/wellsprings; Cap 60 talismans OFF)");
            check(cfg.botImmortal && cfg.botUnlimitedHP && cfg.botUnlimitedMP,
                  "Player-Bots [Survivability] config loaded (BotImmortal, BotUnlimitedHP, BotUnlimitedMP)");
            check(cfg.enableBotPartyGlobalBuffs && cfg.botPartyAtkBonusPercent == 25 &&
                  cfg.botPartyDefBonusPercent == 25 && cfg.botPartyHpMpBonusPercent == 25 &&
                  cfg.botPartySpeedBonusPercent == 15 && cfg.botPartyFinalDmgBonusPercent == 15,
                  "Player-Bots [PartyBuffs] config loaded (bot-party-only global buffs)");
            check(cfg.botDamagePercent == 30 && cfg.botDamagePercentHard == 0 &&
                  cfg.botDamagePercentMaster == 0 && cfg.botDamagePercentAbyss == 0,
                  "Player-Bots [Damage] config loaded (30% bot damage, no per-difficulty override)");
            check(cfg.learnAllClassSkills && cfg.syncSkillsToLevel && cfg.respectSkillPrerequisites && cfg.healerManaReservePercent == 25,
                  "Player-Bots [Skills] config loaded (LearnAllClassSkills enabled)");
            check(cfg.applyInstanceStrategies && cfg.allowBotChatCommands && cfg.assistHumanLeader && cfg.smartDodgeAllFoes,
                  "Player-Bots [Strategies] & [CombatAI] config loaded (SmartDodgeAllFoes enabled)");

            // Unit-test job tier unlocking by level (Base Lv 1-14, 1st Job Lv 15-44, 2nd Job Lv 45-60)
            check(BotStrategyUtil::ResolveUnlockedJobTier(1, true) == 0 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(14, true) == 0 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(15, true) == 1 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(44, true) == 1 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(45, true) == 2 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(60, true) == 2 &&
                  BotStrategyUtil::ResolveUnlockedJobTier(5, false) == 2,
                  "BotStrategyUtil::ResolveUnlockedJobTier matches Dragon Nest class tiers");

            // Unit-test bot damage percent selection per difficulty
            PlayerBotsConfig dmgCfg = cfg;
            dmgCfg.botDamagePercent = 40;
            dmgCfg.botDamagePercentMaster = 25;
            dmgCfg.botDamagePercentAbyss = 999;
            check(BotStrategyUtil::ResolveBotDamagePercent(2, dmgCfg) == 40 &&
                  BotStrategyUtil::ResolveBotDamagePercent(3, dmgCfg) == 25 &&
                  BotStrategyUtil::ResolveBotDamagePercent(4, dmgCfg) == 300 &&
                  BotStrategyUtil::ResolveBotDamagePercent(-1, dmgCfg) == 40,
                  "BotStrategyUtil::ResolveBotDamagePercent uses overrides, falls back to base and clamps");

            // Unit-test level syncing with clamping & offset
            PlayerBotsConfig lvlCfg = cfg;
            lvlCfg.levelOffset = -2;
            lvlCfg.minBotLevel = 5;
            lvlCfg.maxBotLevel = 60;
            check(BotStrategyUtil::ComputeSyncedBotLevel(5, lvlCfg) == 5 &&
                  BotStrategyUtil::ComputeSyncedBotLevel(20, lvlCfg) == 18 &&
                  BotStrategyUtil::ComputeSyncedBotLevel(60, lvlCfg) == 58,
                  "BotStrategyUtil::ComputeSyncedBotLevel applies offset and clamps to [min,max]");

            // Unit-test gear rank & enchant scaling (match player vs baseline vs fixed endgame)
            PlayerBotsConfig gearCfg = cfg;
            gearCfg.gearSyncMode = GEAR_SYNC_MATCH_PLAYER;
            check(BotStrategyUtil::ComputeSyncedGearRank(7, 4, 1.2f, gearCfg) == 1 &&
                  BotStrategyUtil::ComputeSyncedGearRank(60, 7, 3.8f, gearCfg) == 4 &&
                  BotStrategyUtil::ComputeSyncedEnchantLevel(7, 1, 4, 2.2f, gearCfg) == 2 &&
                  BotStrategyUtil::ComputeSyncedEnchantLevel(60, 4, 7, 10.1f, gearCfg) == 10,
                  "BotStrategyUtil gear rank & enchant sync tracks human equipment accurately");

            gearCfg.gearSyncMode = GEAR_SYNC_LEVEL_ONLY;
            check(BotStrategyUtil::ComputeSyncedGearRank(7, 4, 4.0f, gearCfg) == 1 &&
                  BotStrategyUtil::ComputeSyncedGearRank(55, 4, 1.0f, gearCfg) == 3,
                  "BotStrategyUtil GEAR_SYNC_LEVEL_ONLY uses level-appropriate baseline");

            // Unit-test composable combat & non-combat strategy parser & mutual exclusions
            std::string unknown;
            uint32_t coMask = BotStrategyUtil::ApplyCombatStrategyModifiers(
                CS_DPS | CS_AOE | CS_BURST, "+focus_boss,-burst,+defensive,bogus_flag", &unknown);
            check((coMask & CS_FOCUS_BOSS) != 0 && (coMask & CS_DEFENSIVE) != 0 &&
                  (coMask & CS_BURST) == 0 && (coMask & CS_AOE) != 0 && unknown == "bogus_flag",
                  "BotStrategyUtil::ApplyCombatStrategyModifiers handles +, -, and unknown tokens");

            coMask = BotStrategyUtil::ApplyCombatStrategyModifiers(coMask, "+clear_adds");
            check((coMask & CS_CLEAR_ADDS) != 0 && (coMask & CS_FOCUS_BOSS) == 0,
                  "BotStrategyUtil::ApplyCombatStrategyModifiers enforces focus_boss/clear_adds mutual exclusion");

            uint32_t ncMask = BotStrategyUtil::ApplyNonCombatStrategyModifiers(NCS_FOLLOW | NCS_BUFF, "+stay,+passive");
            check((ncMask & NCS_STAY) != 0 && (ncMask & NCS_FOLLOW) == 0 && (ncMask & NCS_PASSIVE) != 0,
                  "BotStrategyUtil::ApplyNonCombatStrategyModifiers enforces stay/follow mutual exclusion");

            check(!BotStrategyUtil::FormatCombatStrategies(coMask).empty() &&
                  !BotStrategyUtil::FormatNonCombatStrategies(ncMask).empty(),
                  "BotStrategyUtil strategy formatters produce readable labels");
        }
    }
#else
    check(reg.GetModule("Player-Bots") == nullptr, "Player-Bots cleanly excluded when disabled");
#endif

#ifdef IRINE_MOD_MAP_WARP
    {
        using namespace Irine::Modules;
        auto* mapWarp = dynamic_cast<MapWarpModule*>(reg.GetModule("Map-Warp"));
        check(mapWarp != nullptr && mapWarp->IsEnabled(), "Map-Warp module registered and enabled");
        if (mapWarp)
        {
            const MapWarpConfig& cfg = MapWarpModule::GetActiveConfig();
            check(cfg.allowNpcWarp && cfg.allowPortalWarp && cfg.cooldownMs == 1500 && cfg.notifyOnReject,
                  "Map-Warp [MapWarp] config loaded");
            check(cfg.allowInVillage && cfg.allowInDungeon && cfg.allowInFarm &&
                  !cfg.allowInPvP && !cfg.allowInDarkLair &&
                  cfg.requireOutOfCombatInDungeon && cfg.requireOpenGate,
                  "Map-Warp [Rules] config loaded");
            check(std::fabs(cfg.npcFrontDistance - 110.f) < 0.1f &&
                  std::fabs(cfg.portalFrontDistance - 140.f) < 0.1f &&
                  std::fabs(cfg.gateSafetyMargin - 90.f) < 0.1f &&
                  std::fabs(cfg.maxHeightDelta - 150.f) < 0.1f,
                  "Map-Warp [Positioning] config loaded");

            // Unit-test direction & stand-point geometry helpers
            float fx = 0.f, fz = 0.f;
            MapWarpUtil::DirectionFromYawDegrees(90.f, fx, fz);
            check(std::fabs(fx - 1.f) < 1e-4f && std::fabs(fz) < 1e-4f,
                  "MapWarpUtil::DirectionFromYawDegrees computes +X for 90 deg yaw");

            float cx = 0.f, cz = 0.f;
            MapWarpUtil::ComputeCandidatePoint(100.f, 200.f, fx, fz, 110.f, 0.f, cx, cz);
            check(std::fabs(cx - 210.f) < 1e-3f && std::fabs(cz - 200.f) < 1e-3f,
                  "MapWarpUtil::ComputeCandidatePoint offsets cleanly in front of target");

            float lx = 0.f, lz = 0.f;
            MapWarpUtil::ComputeLookToward(cx, cz, 100.f, 200.f, lx, lz);
            check(std::fabs(lx - (-1.f)) < 1e-4f && std::fabs(lz) < 1e-4f,
                  "MapWarpUtil::ComputeLookToward faces back toward the NPC/Portal");

            // Unit-test gate trigger box exclusion & margin
            check(MapWarpUtil::IsPointInsideBox2D(150.f, 150.f, 100.f, 100.f, 200.f, 200.f, 0.f) &&
                  MapWarpUtil::IsPointInsideBox2D(250.f, 150.f, 100.f, 100.f, 200.f, 200.f, 60.f) &&
                  !MapWarpUtil::IsPointInsideBox2D(270.f, 150.f, 100.f, 100.f, 200.f, 200.f, 60.f),
                  "MapWarpUtil::IsPointInsideBox2D enforces gate trigger safety margin");

            // Unit-test smart floor height selection (elevated bridge vs overhead roof)
            bool valid = false;
            const float bridgeY = MapWarpUtil::SelectBestFloorHeight(300.f, 100.f, 305.f, true, 150.f, valid);
            check(valid && std::fabs(bridgeY - 305.f) < 1e-3f,
                  "MapWarpUtil::SelectBestFloorHeight picks elevated bridge collision over ground");

            const float groundY = MapWarpUtil::SelectBestFloorHeight(100.f, 102.f, 500.f, true, 150.f, valid);
            check(valid && std::fabs(groundY - 102.f) < 1e-3f,
                  "MapWarpUtil::SelectBestFloorHeight ignores overhead roof collision");

            MapWarpUtil::SelectBestFloorHeight(100.f, 500.f, 600.f, true, 150.f, valid);
            check(!valid, "MapWarpUtil::SelectBestFloorHeight rejects cliffs exceeding MaxHeightDelta");

            // Unit-test cooldown guard
            check(MapWarpUtil::IsCooldownReady(1000, 0, 1500) &&
                  !MapWarpUtil::IsCooldownReady(2000, 1000, 1500) &&
                  MapWarpUtil::IsCooldownReady(2500, 1000, 1500),
                  "MapWarpUtil::IsCooldownReady enforces per-player cooldown cleanly");
        }
    }
#else
    check(reg.GetModule("Map-Warp") == nullptr, "Map-Warp cleanly excluded when disabled");
#endif

    return failures;
}
