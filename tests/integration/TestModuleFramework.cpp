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

            // PvP bots: config template, start rule, team filling, difficulty and fairness
            check(cfg.enablePvPBots && cfg.pvpDifficulty == PVP_BOT_NORMAL && cfg.pvpReactionMs == -1 &&
                  cfg.pvpDodgeChancePercent == -1 && cfg.pvpPunishChancePercent == -1 && cfg.pvpBotDamagePercent == -1 &&
                  cfg.pvpComboMaxHpPercent == -1 && cfg.pvpComboMaxSkills == -1 && !cfg.strictPlayerMatch,
                  "Player-Bots [PvP] config loaded (Normal difficulty, no overrides)");
            {
                PvPBotStartRequest solo;
                solo.isSupportedMode = solo.isOrdinaryRoom = solo.isWaiting = true;
                solo.maxUser = 2;
                solo.readyTeamA = 1;
                check(BotStrategyUtil::ShouldStartPvPWithBots(solo, cfg), "PvP bots: a solo player may start a 1v1 room");

                PvPBotStartRequest req = solo;
                req.maxUser = 8;
                req.readyTeamA = 2;
                req.readyTeamB = 1;
                check(BotStrategyUtil::ShouldStartPvPWithBots(req, cfg), "PvP bots: an uneven 4v4 room may start");

                req = solo; req.normalStartAllowed = true;
                bool refused = !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.isSupportedMode = false;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.isOrdinaryRoom = false;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.isWaiting = false;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.notReadyPlayers = 1;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.maxUser = 16;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.readyTeamA = 0;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                req = solo; req.readyTeamB = 1;
                refused = refused && !BotStrategyUtil::ShouldStartPvPWithBots(req, cfg);
                check(refused, "PvP bots: normal, unsupported, special, running, unready, oversized, empty and full rooms are left alone");

                PlayerBotsConfig off = cfg;
                off.enablePvPBots = false;
                PlayerBotsConfig moduleOff = cfg;
                moduleOff.enabled = false;
                check(!BotStrategyUtil::ShouldStartPvPWithBots(solo, off) && !BotStrategyUtil::ShouldStartPvPWithBots(solo, moduleOff),
                      "PvP bots: EnablePvPBots=0 and Enabled=0 restore the original start rule");

                int botsA = -1, botsB = -1;
                BotStrategyUtil::ComputePvPFillCounts(2, 1, 0, botsA, botsB);
                bool fill = botsA == 0 && botsB == 1;
                BotStrategyUtil::ComputePvPFillCounts(2, 0, 1, botsA, botsB);
                fill = fill && botsA == 1 && botsB == 0;
                BotStrategyUtil::ComputePvPFillCounts(8, 2, 1, botsA, botsB);
                fill = fill && botsA == 2 && botsB == 3;
                BotStrategyUtil::ComputePvPFillCounts(4, 3, 2, botsA, botsB);
                fill = fill && botsA == 0 && botsB == 0;
                check(fill, "PvP bots: both teams are filled to half of the room size");

                PlayerBotsConfig diff = cfg;
                diff.pvpDifficulty = PVP_BOT_EASY;
                const PvPBotTuning easy = BotStrategyUtil::ResolvePvPTuning(diff);
                diff.pvpDifficulty = PVP_BOT_NORMAL;
                const PvPBotTuning normal = BotStrategyUtil::ResolvePvPTuning(diff);
                diff.pvpDifficulty = PVP_BOT_HARD;
                const PvPBotTuning hard = BotStrategyUtil::ResolvePvPTuning(diff);
                check(easy.reactionMs == 700 && easy.dodgeChancePercent == 25 && easy.punishChancePercent == 30 && easy.damagePercent == 70 &&
                      normal.reactionMs == 450 && normal.dodgeChancePercent == 50 && normal.punishChancePercent == 60 && normal.damagePercent == 85 &&
                      hard.reactionMs == 280 && hard.dodgeChancePercent == 75 && hard.punishChancePercent == 85 && hard.damagePercent == 100 &&
                      easy.comboMaxHpPercent == 15 && easy.comboMaxSkills == 2 && normal.comboMaxHpPercent == 25 && normal.comboMaxSkills == 3 &&
                      hard.comboMaxHpPercent == 35 && hard.comboMaxSkills == 4,
                      "PvP bots: difficulty presets match the documented table");
                diff.pvpReactionMs = 10;
                diff.pvpDodgeChancePercent = 0;
                diff.pvpBotDamagePercent = 40;
                diff.pvpComboMaxHpPercent = 1;
                diff.pvpComboMaxSkills = 6;
                const PvPBotTuning custom = BotStrategyUtil::ResolvePvPTuning(diff);
                check(custom.reactionMs == PVP_MIN_REACTION_MS && custom.dodgeChancePercent == 0 && custom.punishChancePercent == 85 && custom.damagePercent == 40 &&
                      custom.comboMaxHpPercent == 5 && custom.comboMaxSkills == 6,
                      "PvP bots: single overrides replace the preset and are clamped");

                check(BotStrategyUtil::ComputePvPReactionMs(hard.reactionMs, 0.f, 0.6f) == PVP_MIN_REACTION_MS &&
                      BotStrategyUtil::ComputePvPReactionMs(easy.reactionMs, 0.f, 1.f) >= 520 &&
                      BotStrategyUtil::ComputePvPReactionMs(easy.reactionMs, 1.f, 1.f) <= 950,
                      "PvP bots: no single reaction is faster than a professional player");

                // Combo limit by HP: the opening hit counts, then everybody backs off until the time is over
                PvPComboBudget combo;
                BotStrategyUtil::UpdatePvPCombo(combo, 1.0f, false, 1000, 1200, normal);
                BotStrategyUtil::UpdatePvPCombo(combo, 0.9f, true, 1050, 1200, normal);
                bool comboOk = combo.active && BotStrategyUtil::CanContinuePvPCombo(combo, 0.9f, normal);
                BotStrategyUtil::UpdatePvPCombo(combo, 0.74f, true, 1400, 1200, normal);
                comboOk = comboOk && !BotStrategyUtil::CanContinuePvPCombo(combo, 0.74f, normal);
                BotStrategyUtil::UpdatePvPCombo(combo, 0.74f, true, 2500, 1200, normal);
                comboOk = comboOk && !BotStrategyUtil::CanContinuePvPCombo(combo, 0.74f, normal);
                BotStrategyUtil::UpdatePvPCombo(combo, 0.74f, false, 2650, 1200, normal);
                comboOk = comboOk && BotStrategyUtil::CanContinuePvPCombo(combo, 0.74f, normal) && combo.worstLoss > 0.25f;
                check(comboOk, "PvP bots: a combo stops at the HP limit and resumes after the back-off");

                // Combo limit by skills, shared by whoever casts; the tick counter may wrap around
                PvPComboBudget skills;
                const uint32_t t0 = 0xFFFFFE00u;
                BotStrategyUtil::UpdatePvPCombo(skills, 1.0f, false, t0, 1000, normal);
                BotStrategyUtil::NotePvPComboSkill(skills, false, false, 1.0f, t0);
                bool skillOk = !skills.active;
                BotStrategyUtil::NotePvPComboSkill(skills, true, true, 1.0f, t0);
                BotStrategyUtil::NotePvPComboSkill(skills, true, false, 0.95f, t0 + 300);
                skillOk = skillOk && skills.bigSkills == 1 && BotStrategyUtil::CanContinuePvPCombo(skills, 0.95f, normal);
                BotStrategyUtil::NotePvPComboSkill(skills, true, false, 0.9f, t0 + 600);
                skillOk = skillOk && !BotStrategyUtil::CanContinuePvPCombo(skills, 0.9f, normal) && !skills.backingOff;
                BotStrategyUtil::UpdatePvPCombo(skills, 0.9f, true, t0 + 1300, 1000, normal);
                skillOk = skillOk && skills.backingOff;
                BotStrategyUtil::UpdatePvPCombo(skills, 0.9f, false, t0 + 2400, 1000, normal);
                PvPComboBudget early;
                BotStrategyUtil::NotePvPComboSkill(early, false, true, 1.0f, 1000);
                skillOk = skillOk && early.active && early.bigSkills == 1;
                skillOk = skillOk && !skills.backingOff && BotStrategyUtil::CanContinuePvPCombo(skills, 0.9f, normal);
                check(skillOk, "PvP bots: a combo stops at the skill limit, also across a tick wrap-around");

                PvPComboBudget escaped;
                BotStrategyUtil::UpdatePvPCombo(escaped, 1.0f, false, 1000, 1200, normal);
                BotStrategyUtil::UpdatePvPCombo(escaped, 0.85f, true, 1100, 1200, normal);
                BotStrategyUtil::UpdatePvPCombo(escaped, 0.85f, false, 2100, 1200, normal);
                BotStrategyUtil::UpdatePvPCombo(escaped, 0.70f, true, 2200, 1200, normal);
                check(BotStrategyUtil::CanContinuePvPCombo(escaped, 0.70f, normal),
                      "PvP bots: a player who got free starts with a fresh combo limit");

                check(BotStrategyUtil::ComputePvPHabitBonus(1) == 0 && BotStrategyUtil::ComputePvPHabitBonus(3) == 16 &&
                      BotStrategyUtil::ComputePvPHabitBonus(8) == 25,
                      "PvP bots: repeated attacks are read better, up to a limit");

                const float hurt = BotStrategyUtil::StepPvPPressure(0.f, 0.3f, 0.7f, 1, 0.016f);
                float calm = hurt;
                for (int i = 0; i < 600; ++i)
                    calm = BotStrategyUtil::StepPvPPressure(calm, 0.f, 1.f, 1, 0.016f);
                check(hurt > 0.4f && calm < 0.01f && BotStrategyUtil::StepPvPPressure(1.f, 1.f, 0.f, 4, 0.016f) <= 1.f,
                      "PvP bots: pressure rises with damage, fades in calm moments and stays within range");

                const BotSurvivalRules pvpRules = BotStrategyUtil::ResolveSurvivalRules(cfg, true);
                const BotSurvivalRules dungeonRules = BotStrategyUtil::ResolveSurvivalRules(cfg, false);
                check(!pvpRules.immortal && !pvpRules.unlimitedHP && !pvpRules.unlimitedMP &&
                      dungeonRules.immortal && dungeonRules.unlimitedHP && dungeonRules.unlimitedMP,
                      "PvP bots: can die and use MP while dungeon bots keep their survivability settings");

                PlayerBotsConfig custom2 = cfg;
                custom2.levelOffset = 3;
                const PlayerBotsConfig build = BotStrategyUtil::MakePvPBuildConfig(custom2);
                check(!build.fullBotGear && !build.fullBotCostume && !build.fullBotCrests && !build.equipBotWellsprings &&
                      build.gearSyncMode == GEAR_SYNC_MATCH_PLAYER && build.syncLevelToPlayer &&
                      build.strictPlayerMatch && !build.learnAllClassSkills && build.skillPowerPercent == 0 &&
                      BotStrategyUtil::ComputeSyncedBotLevel(40, build) == 40 &&
                      BotStrategyUtil::ComputeSyncedGearRank(60, 1, 1.0f, build) == 1 &&
                      BotStrategyUtil::ComputeSyncedEnchantLevel(60, 1, 1, 0.f, build) == 0,
                      "PvP bots: build follows the room master without the dungeon power bonuses");
            }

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
