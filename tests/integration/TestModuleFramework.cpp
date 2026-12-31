// =============================================================================
// IrineCore — tests/integration/TestModuleFramework.cpp
// Integration tests for the IrineCore ModuleRegistry & ModuleLoader.
// Works cleanly whether all modules are enabled, selectively disabled, or all disabled.
// =============================================================================
#include "ModuleRegistry.h"
#include "ModuleLoader.h"
#ifdef IRINE_MOD_PLAYER_BOTS
#include "PlayerBotsModule.h"
#include "BotClassRotation.h"
#include "BotPartyTactics.h"
#include "BotStageMechanics.h"
#endif
#ifdef IRINE_MOD_MAP_WARP
#include "MapWarpModule.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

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
            check(cfg.botImmortal && !cfg.botUnlimitedHP && !cfg.botUnlimitedMP &&
                  cfg.botRetreatHpPercent == 20 && cfg.botRecoverPercent == 4,
                  "Player-Bots [Survivability] config loaded (immortal, but HP and MP are used up)");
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

            // 2-4 players in an 8-player Nest: one rule decides both entry and bot count
            {
                auto fill = [&cfg](int real, int minParty, int maxParty) {
                    return BotStrategyUtil::ComputeRaidFillBots(real, minParty, maxParty, cfg);
                };
                check(cfg.fillShortRaidParties && fill(2, 5, 8) == 6 && fill(3, 5, 8) == 5 && fill(4, 5, 8) == 4,
                      "Raid bots: 2-4 players in a 5-8 player Nest are filled up to 8");
                check(fill(0, 5, 8) == 0 && fill(1, 5, 8) == 0 && fill(5, 5, 8) == 0 && fill(8, 5, 8) == 0,
                      "Raid bots: a single player and full raids keep their own rules");
                check(fill(2, 1, 4) == 0 && fill(3, 4, 4) == 0 && fill(2, -1, 4) == 0 && fill(2, -1, -1) == 0,
                      "Raid bots: ordinary dungeons get no bots for 2-4 players");
                check(fill(2, 5, -1) == 6 && fill(2, 5, 6) == 4, "Raid bots: the party maximum of the map is respected");

                PlayerBotsConfig few = cfg;
                few.maxBotsPerParty = 2;
                check(BotStrategyUtil::ComputeRaidFillBots(2, 5, 8, few) == 0 && BotStrategyUtil::ComputeRaidFillBots(3, 5, 8, few) == 2,
                      "Raid bots: nobody is let in when the bots cannot reach the minimum");
                PlayerBotsConfig switchOff = cfg;
                switchOff.fillShortRaidParties = false;
                PlayerBotsConfig moduleOff = cfg;
                moduleOff.enabled = false;
                check(BotStrategyUtil::ComputeRaidFillBots(2, 5, 8, switchOff) == 0 && BotStrategyUtil::ComputeRaidFillBots(2, 5, 8, moduleOff) == 0,
                      "Raid bots: FillShortRaidParties=0 and Enabled=0 restore the original party size rule");
            }

            // PvP bots: config template, start rule, team filling, difficulty and fairness
            check(cfg.enablePvPBots && cfg.pvpModeGuildWar && cfg.pvpModeRacing &&
                  cfg.pvpDifficulty == PVP_BOT_NORMAL && cfg.pvpReactionMs == -1 &&
                  cfg.pvpDodgeChancePercent == -1 && cfg.pvpPunishChancePercent == -1 && cfg.pvpBotDamagePercent == -1 &&
                  cfg.pvpComboMaxHpPercent == -1 && cfg.pvpComboMaxSkills == -1 && !cfg.strictPlayerMatch,
                  "Player-Bots [PvP] config loaded (Normal difficulty, Guild War & Racing enabled, no overrides)");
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
                req = solo; req.maxUser = 32;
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
                BotStrategyUtil::ComputePvPFillCounts(2, 1, 0, false, botsA, botsB);
                bool fill = botsA == 0 && botsB == 1;
                BotStrategyUtil::ComputePvPFillCounts(2, 0, 1, false, botsA, botsB);
                fill = fill && botsA == 1 && botsB == 0;
                BotStrategyUtil::ComputePvPFillCounts(8, 2, 1, false, botsA, botsB);
                fill = fill && botsA == 2 && botsB == 3;
                BotStrategyUtil::ComputePvPFillCounts(4, 3, 2, false, botsA, botsB);
                fill = fill && botsA == 0 && botsB == 0;
                check(fill, "PvP bots: both teams are filled to half of the room size");

                PvPBotStartRequest ffa = solo;
                ffa.fillByTotal = true;
                ffa.maxUser = 4;
                bool ffaOk = BotStrategyUtil::ShouldStartPvPWithBots(ffa, cfg);
                ffa.readyTeamA = 3;     // Uneven seats do not matter without teams
                ffaOk = ffaOk && BotStrategyUtil::ShouldStartPvPWithBots(ffa, cfg);
                ffa.readyTeamB = 1;     // Full room
                ffaOk = ffaOk && !BotStrategyUtil::ShouldStartPvPWithBots(ffa, cfg);
                BotStrategyUtil::ComputePvPFillCounts(4, 1, 0, true, botsA, botsB);
                ffaOk = ffaOk && botsA == 1 && botsB == 2;
                BotStrategyUtil::ComputePvPFillCounts(4, 3, 0, true, botsA, botsB);
                ffaOk = ffaOk && botsA == 0 && botsB == 1;
                BotStrategyUtil::ComputePvPFillCounts(4, 3, 1, true, botsA, botsB);
                ffaOk = ffaOk && botsA == 0 && botsB == 0;
                check(ffaOk, "PvP bots: a free-for-all room may start alone and is filled up to its size");

                // Every room size up to 16 players
                bool sizesOk = true;
                const int sizes[] = { 2, 4, 6, 8, 10, 12, 14, 16 };
                for (int size : sizes)
                {
                    PvPBotStartRequest big = solo;
                    big.maxUser = size;
                    sizesOk = sizesOk && BotStrategyUtil::ShouldStartPvPWithBots(big, cfg);
                    BotStrategyUtil::ComputePvPFillCounts(size, 1, 0, false, botsA, botsB);
                    sizesOk = sizesOk && botsA == size / 2 - 1 && botsB == size / 2;
                    BotStrategyUtil::ComputePvPFillCounts(size, 1, 0, true, botsA, botsB);
                    sizesOk = sizesOk && 1 + botsA + botsB == size;
                }
                check(sizesOk, "PvP bots: rooms from 2 to 16 players start alone and are filled completely");

                const int modes[] = { PVP_BOT_MODE_RESPAWN, PVP_BOT_MODE_ROUND, PVP_BOT_MODE_CAPTAIN, PVP_BOT_MODE_FREE_FOR_ALL,
                                      PVP_BOT_MODE_GHOUL, PVP_BOT_MODE_GUILD_WAR, PVP_BOT_MODE_OCCUPATION, PVP_BOT_MODE_ALL_KILL,
                                      PVP_BOT_MODE_RACING, PVP_BOT_MODE_TOURNAMENT };
                bool modesOk = true;
                for (int mode : modes)
                    modesOk = modesOk && BotStrategyUtil::IsPvPBotModeEnabled(mode, cfg);
                const int otherModes[] = { 6, 7, 17 };     // Defense, survival, combo exercise
                for (int mode : otherModes)
                    modesOk = modesOk && !BotStrategyUtil::IsPvPBotModeEnabled(mode, cfg);
                PlayerBotsConfig noGhoul = cfg;
                noGhoul.pvpModeGhoul = false;
                noGhoul.pvpModeGuildWar = false;
                noGhoul.pvpModeRacing = false;
                modesOk = modesOk && !BotStrategyUtil::IsPvPBotModeEnabled(PVP_BOT_MODE_GHOUL, noGhoul) &&
                          !BotStrategyUtil::IsPvPBotModeEnabled(PVP_BOT_MODE_GUILD_WAR, noGhoul) &&
                          !BotStrategyUtil::IsPvPBotModeEnabled(PVP_BOT_MODE_RACING, noGhoul) &&
                          BotStrategyUtil::IsPvPBotModeEnabled(PVP_BOT_MODE_CAPTAIN, noGhoul);
                check(modesOk, "PvP bots: ten arena modes (including Guild War and Racing) are supported and toggled individually");

                // Guild War (32-player 16v16) and Racing (8-player total-fill) start & fill rules
                PvPBotStartRequest gw = solo;
                gw.maxUser = 32;
                gw.maxAllowedUsers = BotStrategyUtil::GetPvPBotMaxRoomUsers(PVP_BOT_MODE_GUILD_WAR);
                bool gwOk = BotStrategyUtil::GetPvPBotMaxRoomUsers(PVP_BOT_MODE_GUILD_WAR) == 32 &&
                            BotStrategyUtil::GetPvPBotMaxRoomUsers(PVP_BOT_MODE_RESPAWN) == 16 &&
                            !BotStrategyUtil::IsPvPTotalFillMode(PVP_BOT_MODE_GUILD_WAR) &&
                            BotStrategyUtil::ShouldStartPvPWithBots(gw, cfg);
                gw.maxUser = 34;
                gw.maxAllowedUsers = 48;
                gwOk = gwOk && !BotStrategyUtil::ShouldStartPvPWithBots(gw, cfg);
                BotStrategyUtil::ComputePvPFillCounts(32, 1, 0, false, botsA, botsB);
                gwOk = gwOk && botsA == 15 && botsB == 16;
                BotStrategyUtil::ComputePvPFillCounts(32, 5, 3, false, botsA, botsB);
                gwOk = gwOk && botsA == 11 && botsB == 13;
                check(gwOk, "PvP bots: 32-player Guild War starts short-handed and fills both 16-player teams");

                PvPBotStartRequest race = solo;
                race.fillByTotal = BotStrategyUtil::IsPvPTotalFillMode(PVP_BOT_MODE_RACING);
                race.maxUser = 8;
                race.maxAllowedUsers = BotStrategyUtil::GetPvPBotMaxRoomUsers(PVP_BOT_MODE_RACING);
                bool raceOk = race.fillByTotal && BotStrategyUtil::ShouldStartPvPWithBots(race, cfg);
                race.readyTeamA = 8;
                raceOk = raceOk && !BotStrategyUtil::ShouldStartPvPWithBots(race, cfg);
                BotStrategyUtil::ComputePvPFillCounts(8, 1, 0, true, botsA, botsB);
                raceOk = raceOk && (1 + botsA + botsB == 8);
                check(raceOk, "PvP bots: 8-player Racing starts solo and fills all remaining seats");

                // Bracket: 1v1 pairs are (0,1), (2,3), ... and halves meet in the final
                const std::vector<int> bracket = BotStrategyUtil::MakePvPBracketOrder(8, 8);
                bool bracketOk = bracket == std::vector<int>({ 0, 4, 2, 6, 1, 5, 3, 7 });
                bracketOk = bracketOk && BotStrategyUtil::MakePvPBracketOrder(4, 3) == std::vector<int>({ 0, 2, 1 });
                bracketOk = bracketOk && BotStrategyUtil::MakePvPBracketOrder(16, 16).size() == 16 && BotStrategyUtil::MakePvPBracketOrder(8, 0).empty();
                check(bracketOk, "PvP bots: tournament players are kept apart and the bracket has no gaps");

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

                PlayerBotsConfig sturdy = cfg;
                sturdy.botImmortal = sturdy.botUnlimitedHP = sturdy.botUnlimitedMP = true;
                const BotSurvivalRules pvpRules = BotStrategyUtil::ResolveSurvivalRules(sturdy, true);
                const BotSurvivalRules dungeonRules = BotStrategyUtil::ResolveSurvivalRules(sturdy, false);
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

            // Party tactics: every default from Player-Bots.ini
            check(cfg.botPartyDamageLimit == 0 && cfg.waitForHumanPull && cfg.splitTrashTargets &&
                  cfg.rescueHuman && cfg.rescueHpPercent == 35 && cfg.rescueSurroundCount == 4 &&
                  cfg.ultimateIntervalSec == 8 && cfg.fightOpenerSec == 6 && !cfg.burstOnLowBossHp &&
                  cfg.reactionDelayMinMs == 250 && cfg.reactionDelayMaxMs == 450 &&
                  cfg.dodgeMistakePercent == 10 && cfg.trashFootworkOnly && cfg.personalities &&
                  cfg.gatherInPartyAreas && cfg.stageMechanics,
                  "Player-Bots [PartyTactics] config loaded");
            check(PlayerBotsModule::GetCalloutText("BehindYou", L"fallback") == L"\u5c0f\u5fc3\u80cc\u540e\uff01" &&
                  PlayerBotsModule::GetCalloutText("NoSuchKey", L"fallback") == L"fallback",
                  "Player-Bots callouts are read as UTF-8 and fall back to English");

            // Skill tags. Effects are { blow, apply, first number of the value } as the server holds them:
            // it splits "apply to all" of the table into one effect on the caster and one on the target.
            {
                check(cfg.skillTagsV2, "Player-Bots SkillTagsV2 is on by default");
                using Effects = std::vector<BotSkillEffect>;
                auto tags = [](int id, int target, int threat, const Effects& effects) {
                    return BotStrategyUtil::ClassifySkill(id, target, threat, effects);
                };

                check(tags(212, BOT_TARGET_ENEMY, 0, {{2, 0, 1.61f}, {1, 0, 3757.f}, {134, 1, 1.45f}, {135, 1, 1.45f}}) ==
                          (SKILL_TAG_DAMAGE | SKILL_TAG_DAMAGE_TAKEN_UP),
                      "Skill tags: a damage-taken factor above 1 on the foe is an armor break");
                check(tags(414, BOT_TARGET_PARTY, 0, {{61, 0, 10000.f}, {61, 1, 10000.f}, {134, 0, 0.7f}, {134, 1, 0.7f},
                                                      {135, 0, 0.7f}, {135, 1, 0.7f}, {58, 0, 1.16f}}) == SKILL_TAG_NONE &&
                      tags(3414, BOT_TARGET_PARTY, 0, {{134, 4, 0.79f}, {135, 4, 0.79f}}) == SKILL_TAG_NONE &&
                      tags(0, BOT_TARGET_ENEMY, 0, {{134, 1, 0.7f}}) == SKILL_TAG_NONE,
                      "Skill tags: protecting the party is not an armor break");
                check(tags(3208, BOT_TARGET_ENEMY, 0, {{132, 1, 200.f}, {127, 1, -0.14f}, {125, 1, -0.14f}}) == SKILL_TAG_TAUNT &&
                      (tags(3207, BOT_TARGET_ENEMY, 9703, {{2, 0, 1.59f}, {134, 1, 1.37f}}) & SKILL_TAG_TAUNT) != 0 &&
                      (tags(412, BOT_TARGET_ENEMY, 0, {{66, 0, 19560.f}, {2, 1, -0.16f}, {29, 1, -0.16f}}) &
                          (SKILL_TAG_TAUNT | SKILL_TAG_ATTACK_DOWN | SKILL_TAG_DAMAGE)) == (SKILL_TAG_TAUNT | SKILL_TAG_ATTACK_DOWN),
                      "Skill tags: taunts and skills with extra threat");
                check(tags(4008, BOT_TARGET_ALL, 0, {{29, 0, 1.59f}, {76, 3, -1.f}, {55, 4, 10221.f}}) ==
                          (SKILL_TAG_DAMAGE | SKILL_TAG_CONTROL),
                      "Skill tags: a shield for allies is not a taunt");
                check(tags(2204, BOT_TARGET_ENEMY, 0, {{29, 0, 2.1f}, {28, 0, 7669.f}, {144, 1, -0.3f}}) ==
                          (SKILL_TAG_DAMAGE | SKILL_TAG_AILMENT) &&
                      tags(2209, BOT_TARGET_ENEMY, 0, {{29, 0, 0.48f}, {41, 1, 1.f}}) ==
                          (SKILL_TAG_DAMAGE | SKILL_TAG_AILMENT | SKILL_TAG_CONTROL),
                      "Skill tags: frostbite and freeze");
                check(tags(3401, BOT_TARGET_ENEMY, 0, {{29, 0, 2.f}, {28, 0, 5000.f}, {242, 1, 5.f}}) == SKILL_TAG_DAMAGE &&
                      tags(4410, BOT_TARGET_ENEMY, 0, {{29, 0, 2.f}, {42, 1, 0.f}}) == SKILL_TAG_DAMAGE,
                      "Skill tags: magic damage alone is not a debuff, nor is an ailment without a chance");
                check(tags(4501, BOT_TARGET_ENEMY, 0, {{36, 1, -0.12f}, {39, 1, -0.12f}}) == SKILL_TAG_RESIST_DOWN &&
                      tags(3213, BOT_TARGET_PARTY, 0, {{38, 0, 0.2f}, {38, 1, 0.2f}}) == SKILL_TAG_NONE,
                      "Skill tags: resistance lowered on the foe, not raised on the party");
                check(tags(3003, BOT_TARGET_PARTY, 0, {{16, 0, 0.165f}, {16, 1, 0.165f}, {15, 1, 20404.f}}) == SKILL_TAG_HEAL &&
                      tags(4553, BOT_TARGET_PARTY, 0, {{140, 1, 2.5f}, {15, 1, 24294.f}, {69, 1, 10.f}}) == (SKILL_TAG_HEAL | SKILL_TAG_CURE) &&
                      tags(4415, BOT_TARGET_ALL, 0, {{29, 0, 2.15f}, {140, 4, 0.f}}) == SKILL_TAG_DAMAGE,
                      "Skill tags: heals and cures; an attack that also heals stays an attack");

                const Effects relicLevel = {{167, 0, 13.f}};
                check(tags(3403, BOT_TARGET_PARTY, 0, relicLevel) == SKILL_TAG_HEAL &&
                      tags(3422, BOT_TARGET_SELF, 0, relicLevel) == SKILL_TAG_CURE &&
                      tags(3412, BOT_TARGET_SELF, 0, relicLevel) == (SKILL_TAG_HEAL | SKILL_TAG_EMERGENCY) &&
                      tags(3409, BOT_TARGET_SELF, 0, relicLevel) == SKILL_TAG_DAMAGE &&
                      tags(4207, BOT_TARGET_SELF, 0, relicLevel) == SKILL_TAG_NONE,
                      "Skill tags: relics are known by their skill ID, towers are not relics");

                const BotRelicInfo* heal = BotStrategyUtil::FindRelic(3403);
                const BotRelicInfo* miracle = BotStrategyUtil::FindRelic(3412);
                const BotRelicInfo* lightning = BotStrategyUtil::FindRelic(3409);
                check(heal && miracle && lightning && !BotStrategyUtil::FindRelic(3003) &&
                      BotStrategyUtil::RelicReachesAlly(*heal, 0.f) && BotStrategyUtil::RelicReachesAlly(*heal, 900.f) &&
                      !BotStrategyUtil::RelicReachesAlly(*heal, 1000.f) &&
                      !BotStrategyUtil::RelicReachesAlly(*miracle, 0.f) && BotStrategyUtil::RelicReachesAlly(*miracle, 340.f) &&
                      !BotStrategyUtil::RelicReachesAlly(*lightning, 400.f),
                      "Relics help only allies near the spot where they land");
                check(BotStrategyUtil::HealReachesAlly(3003, 300.f) && !BotStrategyUtil::HealReachesAlly(3003, 413.f) &&
                      BotStrategyUtil::HealReachesAlly(3403, 700.f) && !BotStrategyUtil::HealReachesAlly(3412, 0.f) &&
                      BotStrategyUtil::HealReachesAlly(4553, 800.f) && !BotStrategyUtil::HealReachesAlly(3403, 1130.f),
                      "Heal reaches only nearby allies");
                check(BotStrategyUtil::MayUseEmergencyHeal(0.30f, 0.42f, true, true) &&
                      !BotStrategyUtil::MayUseEmergencyHeal(0.42f, 0.42f, true, true) &&
                      !BotStrategyUtil::MayUseEmergencyHeal(0.10f, 0.42f, false, true) &&
                      !BotStrategyUtil::MayUseEmergencyHeal(0.10f, 0.42f, true, false),
                      "The emergency relic is kept for allies who may die in a fight");
            }

            // Class rules of the Guardian (41) and the Saint (43)
            {
                check(cfg.classRules, "Player-Bots ClassRules is on by default");
                auto hold = [](int job, int id, const BotRotationState& s) { return BotStrategyUtil::AdviseSkill(job, id, s).hold; };
                auto bonus = [](int job, int id, const BotRotationState& s) { return BotStrategyUtil::AdviseSkill(job, id, s).bonus; };

                BotRotationState s;
                s.inFight = s.foeIsBig = s.foeHitsMe = s.knowsAvatar = s.knowsMiracle = true;
                check(!hold(36, 3208, s) && bonus(36, 3208, s) == 0.f && !hold(41, 3203, s) && bonus(43, 3401, s) == 0.f,
                      "Jobs and skills without a class rule are left alone");

                s.tauntReady = true;
                check(hold(41, 3208, s) && bonus(41, 3303, s) == 0.f, "A Guardian keeps Provoke while the foe attacks the Guardian");
                s.foeHitsMe = s.foeIsBig = false;
                check(hold(41, 3208, s), "A small foe that attacks another bot is not worth Provoke");
                s.foeIsBig = true;
                check(bonus(41, 3208, s) > 0.f, "A boss that attacks somebody else is provoked");
                s.foeHitsAlly = true;
                check(bonus(41, 3208, s) > 0.f && bonus(41, 3303, s) == 0.f, "A Guardian provokes a foe that attacks the player");
                s.tauntReady = false;
                check(bonus(41, 3303, s) > 0.f, "Justice Crash follows while Provoke is on cooldown");

                check(bonus(41, 3207, s) > 0.f, "A Guardian breaks the armor of a big foe");
                s.foeArmorBreakLeft = 8.f;
                check(hold(41, 3207, s), "Armor Break is not wasted while it lasts");
                s.foeArmorBreakLeft = 2.f;
                check(bonus(41, 3207, s) > 0.f, "Armor Break is renewed before it ends");

                check(hold(41, 3302, s) && hold(41, 3210, s) && hold(41, 3214, s), "A healthy Guardian keeps the defensive skills");
                check(hold(41, 3221, s), "A Guardian does not stand in Stance of Faith");
                s.myHp = 0.30f;
                check(bonus(41, 3302, s) > 0.f && bonus(41, 3210, s) > 0.f && bonus(41, 3214, s) > 0.f,
                      "A badly hurt Guardian uses the defensive skills");
                s.inFight = false;
                check(hold(41, 3210, s) && hold(41, 3214, s), "Defensive skills are for fights");
                s.inFight = true;
                s.myHp = 1.f;

                check(hold(41, 3209, s) && hold(43, 3411, s), "Attack ultimates wait while they would block the life saver");
                s.burst = true;
                check(!hold(41, 3209, s) && !hold(43, 3411, s), "A burst with a healthy party releases the attack ultimates");
                s.allyHp = 0.55f;
                check(hold(41, 3209, s) && hold(43, 3411, s), "No attack ultimate while the player is hurt");
                s.burst = false;
                s.allyHp = 1.f;
                s.bossHp = 0.15f;
                check(!hold(43, 3411, s), "A nearly dead boss releases the attack ultimate");
                s.bossHp = 1.f;
                s.knowsMiracle = false;
                check(!hold(43, 3411, s), "Heaven's Judgment is free when there is no Relic of Miracle to protect");

                s.healThreshold = 0.75f;
                s.allyHp = s.healHp = 0.70f;
                check(hold(43, 3003, s) && !hold(43, 3403, s), "A light wound gets the Relic of Heal only");
                s.allyHp = s.healHp = 0.40f;
                check(bonus(43, 3003, s) > 0.f && !hold(43, 3403, s), "A serious wound gets Heal first");
                s.allyHp = 1.f;
                check(hold(43, 3003, s) && hold(43, 3403, s), "Big heals are not spent on a bot that cannot die");
                s.healHp = 0.20f;
                check(!hold(43, 3403, s), "A bot that is nearly down still gets the Relic of Heal");

                s.shockReady = true;
                check(hold(43, 3408, s) && bonus(43, 3407, s) > 0.f, "A Saint shocks first and detonates later");
                s.shockReady = false;
                check(!hold(43, 3408, s) && bonus(43, 3408, s) == 0.f, "A foe that resists shock gets the detonation as a plain attack");
                s.foeShockLeft = 9.f;
                check(bonus(43, 3408, s) > 0.f && bonus(43, 3407, s) == 0.f, "A shocked foe is detonated");
                check(hold(43, 3503, s), "The relic burst needs a relic");
                s.relicsAtFoe = 1;
                check(bonus(43, 3503, s) > 0.f, "A relic next to the foe is made to burst");
            }

            auto near_ = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
            check(near_(BotStrategyUtil::ComputeSharedBotDamagePercent(30, 0, 7, false), 30.f) &&
                  near_(BotStrategyUtil::ComputeSharedBotDamagePercent(30, 150, 1, false), 30.f) &&
                  near_(BotStrategyUtil::ComputeSharedBotDamagePercent(30, 150, 3, false), 15.f) &&
                  near_(BotStrategyUtil::ComputeSharedBotDamagePercent(30, 150, 3, true), 30.f),
                  "Shared bot damage: no cap by default, split between bots, lifted for a rescue");

            BotUltimateContext ult;
            check(BotStrategyUtil::IsUltimateAllowed(ult, 1000, 8000, 6000), "Ultimate allowed when nothing happened yet");
            ult.hasFightStart = true;
            ult.fightStartMs = 0xFFFFFF00u; // also covers the 49-day tick wrap
            check(!BotStrategyUtil::IsUltimateAllowed(ult, 0xFFFFFF00u + 5999u, 8000, 6000) &&
                  BotStrategyUtil::IsUltimateAllowed(ult, 0xFFFFFF00u + 6000u, 8000, 6000) &&
                  BotStrategyUtil::IsUltimateAllowed(ult, 0xFFFFFF00u + 1u, 0, 0),
                  "No ultimate in the opener; 0 switches the rule off");
            ult.hasLastUltimate = true;
            ult.lastUltimateMs = 0xFFFFFF00u + 7000u;
            check(!BotStrategyUtil::IsUltimateAllowed(ult, 0xFFFFFF00u + 14999u, 8000, 6000) &&
                  BotStrategyUtil::IsUltimateAllowed(ult, 0xFFFFFF00u + 15000u, 8000, 6000),
                  "One ultimate per interval for the whole bot party");

            BotPullContext pull;
            pull.isAggroOnParty = pull.isWounded = pull.isNearHumanTarget = true;
            check(!BotStrategyUtil::MayEngageFoe(pull), "Bots wait while no fight is running");
            pull.isFightRunning = true;
            check(BotStrategyUtil::MayEngageFoe(pull), "Bots join a running fight");
            pull = BotPullContext();
            pull.isFightRunning = true;
            check(!BotStrategyUtil::MayEngageFoe(pull), "Bots leave idle packs alone during a fight");
            pull.isFightRunning = false;
            pull.isHumanTarget = true;
            check(BotStrategyUtil::MayEngageFoe(pull), "The player's target may always be attacked");

            BotSplitContext split;
            split.isHumanTarget = true;
            split.isAssistBot = true;
            const int assistScore = BotStrategyUtil::ComputeTrashSplitScore(split);
            split.isAssistBot = false;
            const int otherScore = BotStrategyUtil::ComputeTrashSplitScore(split);
            BotSplitContext onHealer;
            onHealer.isAggroOnHealer = true;
            check(assistScore == 0 && otherScore == -780 && BotStrategyUtil::ComputeTrashSplitScore(onHealer) == 460 &&
                  BotStrategyUtil::PickAssistIndex(17, 3) == 2 && BotStrategyUtil::PickAssistIndex(17, 0) == -1,
                  "Only one bot assists on the player's trash target");

            check(BotStrategyUtil::IsHumanInTrouble(0.3f, false, 1, 35, 4) && !BotStrategyUtil::IsHumanInTrouble(0.3f, false, 0, 35, 4) &&
                  BotStrategyUtil::IsHumanInTrouble(1.f, true, 1, 35, 4) && BotStrategyUtil::IsHumanInTrouble(1.f, false, 4, 35, 4) &&
                  !BotStrategyUtil::IsHumanInTrouble(1.f, false, 9, 35, 0),
                  "Rescue triggers on low HP, knockdown or being surrounded");

            check(BotStrategyUtil::ComputeReactionMs(250, 450, 0.f, false) == 250 && BotStrategyUtil::ComputeReactionMs(250, 450, 1.f, false) == 450 &&
                  BotStrategyUtil::ComputeReactionMs(250, 450, 1.f, true) == 225 && BotStrategyUtil::ComputeReactionMs(0, 0, 1.f, false) == 0,
                  "Reaction delay stays in range and halves for an alerted bot");
            check(!BotStrategyUtil::ShouldTumble(false, false, 0.16f, false, true) && BotStrategyUtil::ShouldTumble(false, false, 0.25f, false, true) &&
                  BotStrategyUtil::ShouldTumble(true, false, 0.16f, false, true) && BotStrategyUtil::ShouldTumble(false, true, 0.16f, false, true) &&
                  BotStrategyUtil::ShouldTumble(false, false, 0.16f, false, false),
                  "Weak attacks of normal foes are sidestepped, not tumbled");

            check(BotStrategyUtil::IsFoeCombatAction("Attack_Down_Left") && BotStrategyUtil::IsFoeCombatAction("Attack31_CliffMove") &&
                  BotStrategyUtil::IsFoeCombatAction("DieSKill") && BotStrategyUtil::IsFoeCombatAction("Breath_Start") &&
                  !BotStrategyUtil::IsFoeCombatAction("AsaiWorrior_Hit_Front") && !BotStrategyUtil::IsFoeCombatAction("MO_Goblin_Down") &&
                  !BotStrategyUtil::IsFoeCombatAction("Stand") && !BotStrategyUtil::IsFoeCombatAction("Deathknight_Attack_Stand") &&
                  !BotStrategyUtil::IsFoeCombatAction("Stand_Attack_Ghoul_Mode") && !BotStrategyUtil::IsFoeCombatAction("Move_Front_Skill") &&
                  !BotStrategyUtil::IsFoeCombatAction("Attack10_Mist_Behit") && BotStrategyUtil::IsFoeCombatAction("Attack8_SelfExplosionStand_Loop") && !BotStrategyUtil::IsFoeCombatAction(nullptr),
                  "Boss attacks named Down/Move/Die are recognised, hit reactions are not");

            check(BotStrategyUtil::UpdateRetreat(false, 0.20f, 20, false) && !BotStrategyUtil::UpdateRetreat(false, 0.21f, 20, false) &&
                  BotStrategyUtil::UpdateRetreat(true, 0.44f, 20, false) && !BotStrategyUtil::UpdateRetreat(true, 0.46f, 20, false) &&
                  !BotStrategyUtil::UpdateRetreat(true, 0.05f, 20, true) && !BotStrategyUtil::UpdateRetreat(true, 0.f, 0, false),
                  "Retreat has hysteresis, tanks hold their ground, 0 switches it off");
            check(BotStrategyUtil::ComputeHealOrder(0.5f, false, true) < BotStrategyUtil::ComputeHealOrder(0.01f, true, true) &&
                  BotStrategyUtil::ComputeHealOrder(0.9f, false, true) > BotStrategyUtil::ComputeHealOrder(0.5f, true, true),
                  "A player in need is healed before immortal bots");

            BotRangeLearnState range;
            BotStrategyUtil::LearnSkillRange(range, 300.f, 500.f, true);
            const bool earlyShrink = BotStrategyUtil::LearnSkillRange(range, 480.f, 500.f, false) ||
                                     BotStrategyUtil::LearnSkillRange(range, 480.f, 500.f, false);
            const bool thirdShrink = BotStrategyUtil::LearnSkillRange(range, 480.f, 500.f, false);
            check(!earlyShrink && thirdShrink && near_(range.learnedMax, 393.6f), "Skill range shrinks only after three whiffs in a row");
            for (int i = 0; i < 30; ++i)
                BotStrategyUtil::LearnSkillRange(range, 200.f, 500.f, false);
            check(near_(range.learnedMax, 300.f), "Skill range never drops below a distance that already hit");

            check(BotStrategyUtil::PickPersonality(5, 0) != BotStrategyUtil::PickPersonality(5, 1) &&
                  BotStrategyUtil::PickPersonality(5, 1) != BotStrategyUtil::PickPersonality(5, 2) &&
                  BotStrategyUtil::GetPersonalityTuning(BOT_PROTECTIVE, true).peelBonus > 0 &&
                  BotStrategyUtil::GetPersonalityTuning(BOT_PROTECTIVE, false).peelBonus == 0,
                  "Bots of one party get different personalities");

            // Stage portals. Numbers from grid 22-3A, gate 2: the portal is a hole in the walk mesh,
            // the bots stand about 196 units from its centre and cannot get closer.
            {
                auto step = [](BotGateContext g) { return BotStrategyUtil::DecideGateStep(g); };
                BotGateContext altar;
                altar.playerWaiting = altar.gateOpen = true;
                altar.walkable = false;
                altar.distance = 196.f;
                altar.waitSec = 0.5f;
                check(step(altar) == GATE_WALK, "Bot gate: no teleport the moment a player touches the portal");
                altar.waitSec = 1.f;
                check(step(altar) == GATE_TELEPORT, "Bot gate: a bot next to a portal it cannot walk into is placed inside");

                BotGateContext walk = altar;
                walk.walkable = true;
                walk.waitSec = 4.4f;
                bool ok = step(walk) == GATE_WALK;
                walk.stuck = true;
                ok = ok && step(walk) == GATE_TELEPORT;
                walk.stuck = false;
                walk.waitSec = 4.5f;
                ok = ok && step(walk) == GATE_TELEPORT;
                walk.waitSec = 0.f;
                walk.distance = 1900.f;
                ok = ok && step(walk) == GATE_TELEPORT;
                check(ok, "Bot gate: walking comes first, then stuck, late and far bots are teleported");

                // A bot that never leaves its jump, knockdown, stagger or skill still gets in
                bool freed = true;
                for (int i = 0; i < 4; ++i)
                {
                    BotGateContext busy = walk;
                    busy.distance = 500.f;
                    (i == 0 ? busy.inAir : i == 1 ? busy.isDown : i == 2 ? busy.staggered : busy.acting) = true;
                    busy.waitSec = 5.f;
                    freed = freed && step(busy) == GATE_WALK;
                    busy.waitSec = 7.f;
                    freed = freed && step(busy) == GATE_TELEPORT;
                }
                check(freed, "Bot gate: no animation state blocks the teleport forever");

                BotGateContext wait = altar;
                wait.waitSec = 60.f;
                wait.playerWaiting = false;
                bool held = step(wait) == GATE_IDLE;
                wait.botInside = true;
                held = held && step(wait) == GATE_IDLE;
                wait.playerWaiting = true;
                held = held && step(wait) == GATE_MARK_READY;
                wait.gateOpen = false;
                held = held && step(wait) == GATE_IDLE;
                wait.gateOpen = true;
                wait.fightRunning = true;
                held = held && step(wait) == GATE_HOLD;
                wait.fightRunning = false;
                wait.cancelled = true;
                held = held && step(wait) == GATE_HOLD;
                wait.cancelled = false;
                wait.stageRequested = true;
                held = held && step(wait) == GATE_HOLD;
                check(held, "Bot gate: nobody gets ready without a player inside, in a fight or after a cancel");

                // The server dropped the ready flag: the bot has to report again
                BotGateContext dropped = altar;
                dropped.botInside = true;
                dropped.botReady = true;
                bool again = step(dropped) == GATE_HOLD;
                dropped.botReady = false;
                again = again && step(dropped) == GATE_MARK_READY;
                check(again, "Bot gate: a lost ready flag is reported again");

                float waited = 0.f;
                for (int i = 0; i < 30; ++i) waited = BotStrategyUtil::StepGateWait(waited, true, 0.1f);
                const float before = waited;
                for (int i = 0; i < 10; ++i) waited = BotStrategyUtil::StepGateWait(waited, false, 0.1f);
                const float hop = waited;
                for (int i = 0; i < 50; ++i) waited = BotStrategyUtil::StepGateWait(waited, false, 0.1f);
                check(std::fabs(before - 3.f) < 0.01f && std::fabs(hop - 2.f) < 0.01f && waited == 0.f,
                      "Bot gate: hopping out of the portal does not restart the wait");

                // Plays a visit tick by tick: who stands where, and when does the bot get in.
                // Returns the time the party is ready, or -1.
                auto visit = [](bool (*registered)(float), float seconds, float& enteredAt) {
                    float waited = 0.f, near_s = 0.f;
                    bool inside = false;
                    enteredAt = -1.f;
                    for (float t = 0.f; t < seconds; t += 0.05f)
                    {
                        BotGateContext g;
                        g.gateOpen = g.playerNear = true;
                        g.playerWaiting = registered(t);
                        g.walkable = false;
                        g.distance = 196.f;
                        g.botInside = inside;
                        waited = BotStrategyUtil::StepGateWait(waited, g.playerWaiting, 0.05f);
                        near_s = g.playerWaiting ? near_s : BotStrategyUtil::StepGateWait(near_s, true, 0.05f);
                        g.waitSec = g.playerWaiting ? waited : near_s;
                        g.floorKnown = g.playerWaiting;
                        const BotGateStep s = BotStrategyUtil::DecideGateStep(g);
                        if (s == GATE_MARK_READY || s == GATE_TELEPORT)
                            return t;
                        if (BotStrategyUtil::ShouldEnterGateAhead(g))
                        {
                            inside = true;
                            enteredAt = t;
                        }
                    }
                    return -1.f;
                };
                float ahead = 0.f;
                const float still = visit([](float) { return true; }, 60.f, ahead);
                check(still > 0.5f && still < 1.5f, "Bot gate: a player standing still in an altar portal gets the party");
                const float hopping = visit([](float t) { return std::fmod(t, 2.f) < 0.4f; }, 60.f, ahead);
                check(hopping > 0.f && hopping < 10.f, "Bot gate: a player stepping in and out gets the party");
                const float beside = visit([](float) { return false; }, 60.f, ahead);
                check(beside < 0.f && ahead > 5.f && ahead < 7.f,
                      "Bot gate: beside a portal the bots go in ahead, but the stage waits for the player");
                const float late = visit([](float t) { return t > 20.f; }, 60.f, ahead);
                check(late > 20.f && late < 20.2f, "Bot gate: bots that went ahead are ready when the player steps in");

                BotGateContext early = altar;
                early.playerWaiting = false;
                early.playerNear = early.floorKnown = true;
                early.waitSec = 30.f;
                bool refuses = BotStrategyUtil::ShouldEnterGateAhead(early);
                early.fightRunning = true;
                refuses = refuses && !BotStrategyUtil::ShouldEnterGateAhead(early);
                early.fightRunning = false;
                early.cancelled = true;
                refuses = refuses && !BotStrategyUtil::ShouldEnterGateAhead(early);
                early.cancelled = false;
                early.walkable = true;
                refuses = refuses && !BotStrategyUtil::ShouldEnterGateAhead(early);
                check(refuses, "Bot gate: no going ahead in a fight, after a cancel or where the bot can walk");

                BotGateContext text = altar;
                bool named = std::string(BotStrategyUtil::DescribeGateWait(text)) == "no-walk-path";
                text.inAir = true;
                named = named && std::string(BotStrategyUtil::DescribeGateWait(text)) == "in-air";
                text.fightRunning = true;
                named = named && std::string(BotStrategyUtil::DescribeGateWait(text)) == "fight";
                text.fightRunning = text.playerWaiting = false;
                text.playerNear = true;
                named = named && std::string(BotStrategyUtil::DescribeGateWait(text)) == "player-outside-gate";
                text.playerInBox = true;
                named = named && std::string(BotStrategyUtil::DescribeGateWait(text)) == "player-not-registered";
                check(named, "Bot gate: the log names what keeps a bot out");
            }

            {
                // Grid 26-2A: blocks above a spike field (floor 864). x, top, z from the prop data.
                const float block[][3] = {{4874.f, 1223.f, 6980.f}, {4651.f, 1213.f, 7195.f}, {4890.f, 1223.f, 7388.f},
                                          {4654.f, 1301.f, 7564.f}, {4785.f, 1367.f, 7813.f}, {4576.f, 1424.f, 8003.f}};
                std::vector<BotTrailPoint> trail;
                for (const auto& b : block)
                    BotStrategyUtil::RecordTrail(trail, b[0], b[1], b[2], true, 25.f, 64);
                bool route = trail.size() == 6 && !trail[0].jumped && trail[1].jumped && trail[5].jumped;
                route = route && BotStrategyUtil::FindTrailPoint(trail, 4650.f, 1301.f, 7570.f) == 3;
                route = route && BotStrategyUtil::FindTrailPoint(trail, 4650.f, 864.f, 7570.f) == -1;
                check(route, "Bot follow: a bot below a block does not count as being on the player's route");

                std::vector<BotTrailPoint> walk;
                for (int i = 0; i < 100; ++i)
                    BotStrategyUtil::RecordTrail(walk, i * 20.f, 0.f, 0.f, false, 60.f, 16);
                BotStrategyUtil::RecordTrail(walk, 5000.f, 0.f, 0.f, false, 60.f, 16);
                check(walk.size() == 16 && !walk[14].jumped && walk[15].jumped && walk[14].x - walk[13].x == 60.f,
                      "Bot follow: the route is thinned out, bounded and marks where the player was moved");

                // The player stands on the last block
                const auto spots0 = BotStrategyUtil::OrderTrailSpots(trail, 4576.f, 1424.f, 8003.f, 0);
                const auto spots1 = BotStrategyUtil::OrderTrailSpots(trail, 4576.f, 1424.f, 8003.f, 1);
                check(spots0.size() > 2 && spots0[0] == 4 && spots1[0] == 3 && spots0.back() == 5,
                      "Bot follow: bots get different spots behind the player and the player's own spot last");
                trail[4].badSec = 5.f;
                const auto spots2 = BotStrategyUtil::OrderTrailSpots(trail, 4576.f, 1424.f, 8003.f, 0);
                check(spots2[0] == 3, "Bot follow: a spot a bot fell from is left out");
                trail[4].badSec = 0.f;

                // Every class reaches the next block, nobody jumps out of the spikes
                const float level = BotStrategyUtil::ComputeJumpReach(9.3f, 30.f, 300.f, 0.f);
                const float up = BotStrategyUtil::ComputeJumpReach(9.3f, 30.f, 300.f, 88.f);
                check(level > 180.f && level < 192.f && up > 100.f && up < level &&
                          BotStrategyUtil::ComputeJumpReach(10.f, 30.f, 420.f, 359.f) < 0.f &&
                          BotStrategyUtil::ComputeJumpReach(10.f, 0.f, 420.f, 0.f) < 0.f,
                      "Bot follow: jump reach matches the jump data of the classes");

                // The screenshot: the bot stands in the spikes right below the player
                BotFollowContext below;
                below.linked = false;
                below.heightGap = 560.f;
                below.distance = 40.f;
                below.spotKnown = below.inTrap = true;
                below.blockedSec = 0.3f;
                bool moved = BotStrategyUtil::DecideFollowStep(below) == FOLLOW_WAIT;
                below.blockedSec = 0.6f;
                moved = moved && BotStrategyUtil::DecideFollowStep(below) == FOLLOW_PLACE;
                below.inTrap = false;
                moved = moved && BotStrategyUtil::DecideFollowStep(below) == FOLLOW_WAIT;
                below.blockedSec = 1.3f;
                moved = moved && BotStrategyUtil::DecideFollowStep(below) == FOLLOW_PLACE;
                check(moved, "Bot follow: a bot below the player is moved up, out of spikes sooner");

                BotFollowContext hold = below;
                hold.fighting = hold.foeInReach = true;
                hold.blockedSec = 60.f;
                bool stays = BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_WAIT;
                hold.foeInReach = false;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_PLACE;
                hold.blockedSec = 2.f;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_WAIT;
                hold.foeInReach = hold.inTrap = true;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_WAIT;
                hold.blockedSec = 3.1f;
                check(BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_PLACE,
                      "Bot follow: a foe in reach does not keep a cut-off bot inside a trap");
                hold = below;
                hold.spotKnown = false;
                hold.blockedSec = 60.f;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_WAIT;
                hold.onTrail = true;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_TRAIL;
                hold.busy = true;
                stays = stays && BotStrategyUtil::DecideFollowStep(hold) == FOLLOW_WAIT;
                check(stays, "Bot follow: no placement out of a fight in reach or without a solid spot");

                BotFollowContext near_by;
                bool normal = BotStrategyUtil::DecideFollowStep(near_by) == FOLLOW_NORMAL;
                near_by.heightGap = 500.f; // Stairs: another level, but reachable
                near_by.distance = 900.f;
                near_by.blockedSec = 60.f;
                near_by.spotKnown = true;
                normal = normal && BotStrategyUtil::DecideFollowStep(near_by) == FOLLOW_NORMAL;
                near_by.stuck = true;
                normal = normal && BotStrategyUtil::DecideFollowStep(near_by) == FOLLOW_PLACE;
                near_by.stuck = near_by.linked = false;
                near_by.heightGap = 20.f;
                near_by.distance = 200.f; // A small hole in the walk mesh
                normal = normal && BotStrategyUtil::DecideFollowStep(near_by) == FOLLOW_NORMAL;
                check(normal, "Bot follow: a reachable player is followed on foot");

                bool named = std::string(BotStrategyUtil::DescribeFollowGap(below)) == "other-level";
                below.spotKnown = false;
                named = named && std::string(BotStrategyUtil::DescribeFollowGap(below)) == "no-solid-spot";
                below.fighting = below.foeInReach = true;
                named = named && std::string(BotStrategyUtil::DescribeFollowGap(below)) == "fight";
                check(named, "Bot follow: the log names what keeps a bot from following");
            }

            {
                const char* const yes[] = {"AllPlayerIsInsideAreal.lua", "allplayerisinsideareawithoutghost.lua",
                                           "Resource\\Trigger\\Condition\\AllPlayerIsInsideAreal.lua", "a/b/AllPlayerIsInsideAreal.LUA"};
                // Areal_1 holds while somebody is missing; the others count members in several areas
                const char* const no[] = {"AllPlayerIsInsideAreal_1.lua", "PlayerIsInsideAreaButNotAll.lua", "PlayerIsInsideArea.lua",
                                          "U10_PartyCountInArea.lua", "CheckPlayersInArea.lua", "AllPlayerIsInsideAreal", "", nullptr};
                bool matched = true;
                for (const char* name : yes)
                    matched = matched && BotStrategyUtil::IsWholePartyAreaScript(name);
                for (const char* name : no)
                    matched = matched && !BotStrategyUtil::IsWholePartyAreaScript(name);
                matched = matched && BotStrategyUtil::IsAnyMemberAreaScript("PlayerIsInsideAreaButNotAll.lua") &&
                          BotStrategyUtil::IsAnyMemberAreaScript("PlayerAndGostIsInsideArea.lua") &&
                          !BotStrategyUtil::IsAnyMemberAreaScript("AllPlayerIsInsideAreal.lua");
                check(matched, "Bot area: only conditions that need everybody in one area are used");

                // Real areas: Gigantes, 81_1a, Manticore, 42-3a, Professor K, 55_1a and a whole room of 12-1a
                const float sizes[][2] = {{149.f, 111.f}, {162.f, 180.f}, {232.f, 209.f}, {211.f, 330.f}, {280.f, 309.f}, {639.f, 632.f}, {1996.f, 1910.f}};
                bool inside = true, apart = true, close = true;
                for (const auto& size : sizes)
                {
                    const float halfW = size[0] * 0.5f, halfD = size[1] * 0.5f;
                    for (int step = 0; step < 25; ++step)
                    {
                        // The player stands anywhere, up to the very edge
                        const float px = halfW * ((step % 5) * 0.5f - 1.f);
                        const float pz = halfD * ((step / 5) * 0.5f - 1.f);
                        std::vector<BotAreaSpot> first;
                        for (int slot = 0; slot < 8; ++slot)
                        {
                            const auto spots = BotStrategyUtil::OrderAreaSpots(halfW, halfD, px, pz, slot);
                            inside = inside && spots.size() == 49;
                            for (const BotAreaSpot& s : spots)
                            {
                                inside = inside && std::fabs(s.x) <= halfW - BotStrategyUtil::ComputeAreaMargin(halfW) + 0.01f &&
                                         std::fabs(s.z) <= halfD - BotStrategyUtil::ComputeAreaMargin(halfD) + 0.01f;
                                close = close && std::fabs(s.x - px) < 216.f && std::fabs(s.z - pz) < 216.f;
                            }
                            for (const BotAreaSpot& s : first)
                                apart = apart && std::hypot(s.x - spots[0].x, s.z - spots[0].z) > 12.f;
                            first.push_back(spots[0]);
                        }
                    }
                }
                check(inside && BotStrategyUtil::ComputeAreaMargin(55.f) > 25.f,
                      "Bot area: every spot is inside the area, away from its sides");
                check(apart, "Bot area: seven bots get different spots even in the smallest areas");
                check(close, "Bot area: bots stay near the player in an area as large as a room");

                const auto thin = BotStrategyUtil::OrderAreaSpots(200.f, 0.f, 0.f, 0.f, -3);
                const auto own = BotStrategyUtil::OrderAreaSpots(116.f, 104.f, 0.f, 0.f, 0);
                const auto other = BotStrategyUtil::OrderAreaSpots(116.f, 104.f, 0.f, 0.f, 1);
                bool series = thin.size() == 49 && thin[0].z == 0.f;
                for (int i = 0; i < 6; ++i)
                    for (int k = 0; k < 6; ++k)
                        series = series && (own[i].x != other[k].x || own[i].z != other[k].z);
                // All own spots unusable: the next choice still differs from bot to bot
                series = series && (own[7].x != other[7].x || own[7].z != other[7].z);
                check(series, "Bot area: a bot whose first spot is unusable does not take another bot's spot");

                BotAreaContext area;
                area.distance = 300.f;
                bool steps = BotStrategyUtil::DecideAreaStep(area) == AREA_WALK;
                area.outsideSec = 3.9f;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_WALK;
                area.outsideSec = 4.1f;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_PLACE;
                area.inside = true;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_HOLD;
                area.inside = area.linked = false;
                area.outsideSec = 1.f;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_WAIT;
                area.outsideSec = 1.3f;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_PLACE;
                area.busy = true;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_WAIT;
                area.busy = false;
                area.placed = 3;
                steps = steps && BotStrategyUtil::DecideAreaStep(area) == AREA_GIVE_UP;
                check(steps, "Bot area: walk in, be placed only when that fails, and stop after three tries");
            }

            // Stage mechanics during a fight
            {
                check(BotStageUtil::ClassifyScript("a\\b/DefineValueOperationInteger.lua") == STAGE_SCRIPT_VALUE_CHECK &&
                      BotStageUtil::ClassifyScript("Action/Delay.lua") == STAGE_SCRIPT_DELAY &&
                      BotStageUtil::ClassifyScript("MonsterIsInsideArea.lua") == STAGE_SCRIPT_MONSTER_INSIDE &&
                      BotStageUtil::ClassifyScript("AllPlayerIsInsideAreaWithoutGhost.lua") == STAGE_SCRIPT_WHOLE_PARTY &&
                      BotStageUtil::ClassifyScript("X/PlayCutScene.lua") == STAGE_SCRIPT_PROGRESS &&
                      BotStageUtil::ClassifyScript("Condition/AllDieMonsterArea.lua") == STAGE_SCRIPT_ALL_DEAD &&
                      BotStageUtil::ClassifyScript("Condition/NotAllDieMonsterArea.lua") == STAGE_SCRIPT_NOT_ALL_DEAD &&
                      BotStageUtil::ClassifyScript("Action/RebirthMonster.lua") == STAGE_SCRIPT_REBIRTH &&
                      BotStageUtil::ClassifyScript("Warp/Other.lua") == STAGE_SCRIPT_OTHER &&
                      BotStageUtil::ClassifyScript(nullptr) == STAGE_SCRIPT_OTHER,
                      "Bot stage: trigger scripts are recognized by file name, not by folder");

                BotStageCheck cmp;
                cmp.value = 2;
                int met = 0;
                for (cmp.op = 0; cmp.op <= 6; ++cmp.op)
                    for (int v = 1; v <= 3; ++v)
                        met = met * 2 + (BotStageUtil::IsCheckMet(v, cmp) ? 1 : 0);
                // ==:010 !=:101 >:001 <:100 >=:011 <=:110 unknown:000
                check(met == (2 << 18 | 5 << 15 | 1 << 12 | 4 << 9 | 3 << 6 | 6 << 3),
                      "Bot stage: variable conditions compare like the trigger scripts");

                // Sea Dragon Nest: "Val40 == 1" is set after a countdown and stays set
                std::vector<BotStageCheck> checks(1);
                checks[0].id = 40;
                checks[0].value = 1;
                std::map<int, int> values;
                std::vector<BotStageStep> steps(4);
                steps[0].id = 39; steps[0].value = 0; steps[0].done = true;
                steps[1].delaySec = 3.f;
                steps[2].delaySec = 2.f;
                steps[3].id = 40; steps[3].value = 1;
                bool eta = std::fabs(BotStageUtil::SecondsUntilMet(checks, steps, values) - 5.f) < 0.01f;
                values[40] = 1; // Left over from the last round
                eta = eta && std::fabs(BotStageUtil::SecondsUntilMet(checks, steps, values) - 5.f) < 0.01f;
                values[40] = 0; // Already reset by the check itself
                steps[1].done = steps[2].done = steps[3].done = true;
                eta = eta && BotStageUtil::SecondsUntilMet(checks, steps, values) == 0.f;
                checks[0].value = 2;
                eta = eta && BotStageUtil::SecondsUntilMet(checks, steps, values) < 0.f &&
                      BotStageUtil::SecondsUntilMet(std::vector<BotStageCheck>(), steps, values) < 0.f;
                check(eta, "Bot stage: the time until a check comes from the delays of the running trigger");

                std::vector<BotStagePlatform> platforms(5);
                for (int i = 0; i < 5; ++i)
                {
                    platforms[i].id = 10 + i;
                    platforms[i].x = 500.f * i;
                }
                std::vector<BotStageMember> members(4);
                for (int i = 0; i < 4; ++i)
                {
                    members[i].uid = 1 + i;
                    members[i].bot = i > 0;
                    members[i].x = 90.f + i;
                }
                // The player walks: the closest platform is left free, the bots spread over the others
                std::vector<int> got = BotStageUtil::AssignPlatforms(platforms, members);
                std::set<int> own(got.begin() + 1, got.end());
                bool plat = got[0] == -1 && own.size() == 3 && !own.count(-1) && !own.count(10);
                // The player steps on a bot's platform: only this bot moves
                for (int i = 1; i < 4; ++i)
                    members[i].claim = got[i];
                members[0].inside = got[1];
                const std::vector<int> next = BotStageUtil::AssignPlatforms(platforms, members);
                plat = plat && next[0] == got[1] && next[1] != got[1] && next[1] != -1 && next[2] == got[2] && next[3] == got[3];
                check(plat, "Bot stage: one platform each, the player chooses first and bots keep theirs");

                // As many platforms as members: the reserved one is used rather than leaving a bot without
                platforms.resize(3);
                for (int i = 0; i < 4; ++i)
                {
                    members[i].inside = members[i].claim = -1;
                }
                got = BotStageUtil::AssignPlatforms(platforms, members);
                own = std::set<int>(got.begin() + 1, got.end());
                platforms.resize(2);
                const std::vector<int> few = BotStageUtil::AssignPlatforms(platforms, members);
                check(own.size() == 3 && !own.count(-1) && std::count(few.begin() + 1, few.end(), -1) == 1 &&
                      BotStageUtil::AssignPlatforms(std::vector<BotStagePlatform>(), members)[1] == -1,
                      "Bot stage: the platform reserved for the player is the last choice");

                BotStageMoveContext move;
                move.etaSec = 5.f;
                BotBusyContext busy;
                busy.actionSec = busy.busySec = 9.f;
                bool frees = !BotStageUtil::IsStuckBusy(busy); // A long skill may finish
                busy.selfLoop = true;
                frees = frees && BotStageUtil::IsStuckBusy(busy);
                busy.fighting = true;
                frees = frees && !BotStageUtil::IsStuckBusy(busy);
                busy.actionSec = busy.busySec = 11.f;
                frees = frees && BotStageUtil::IsStuckBusy(busy);
                busy.timed = true;
                frees = frees && !BotStageUtil::IsStuckBusy(busy);
                busy.busySec = 26.f;
                frees = frees && BotStageUtil::IsStuckBusy(busy);
                busy.stance = true;
                frees = frees && !BotStageUtil::IsStuckBusy(busy);
                busy.stance = false;
                busy.controlled = true;
                frees = frees && !BotStageUtil::IsStuckBusy(busy);
                check(frees, "Bot stage: an action that never ends is cut off, a long skill or a stance in use is not");

                // Green Dragon Nest: bishop 28 comes back with group 1149 while 1150 and 1149 live
                std::vector<BotSpawnTrigger> spawns(3);
                spawns[0].dead = { 28 };
                spawns[0].alive = { 1150, 1149 };
                spawns[1].alive = { 1150, 1149 };
                spawns[1].group = { 0, 1 };
                spawns[1].reborn = { 28, 1149 };
                spawns[2].dead = { 28, 1150, 1149 }; // The way out opens
                const std::vector<BotReviveRule> revive = BotStageUtil::FindReviveRules(spawns);
                bool order = revive.size() == 1 && revive[0].boss == 28 && revive[0].helpers.size() == 2 && revive[0].group[0] == 0 && revive[0].group[1] == 1 &&
                             revive[0].refreshed.size() == 1 && revive[0].refreshed[0] == 1149;
                spawns.erase(spawns.begin()); // Nothing waits for its death: a normal wave
                order = order && BotStageUtil::FindReviveRules(spawns).empty();
                std::vector<BotHelperGroup> groups(3);
                groups[0].area = 1149; groups[0].alive = 1; groups[0].hp = 10; groups[0].refreshed = true;
                groups[1].area = 1150; groups[1].alive = 3; groups[1].hp = 500;
                groups[2].area = 1151; groups[2].alive = 2; groups[2].hp = 300;
                order = order && BotStageUtil::PickHelperGroup(groups, -1) == 1151 &&
                        BotStageUtil::PickHelperGroup(groups, 1150) == 1150;
                groups[0].alive = 0; // All of them are needed: one empty group is enough
                order = order && BotStageUtil::PickHelperGroup(groups, 1150) == -1;
                groups[0].group = 0; // Any of them is enough: every group has to die
                groups[1].group = 1;
                groups[2].group = 2;
                order = order && BotStageUtil::PickHelperGroup(groups, -1) == 1151;
                groups[2].alive = 0;
                order = order && BotStageUtil::PickHelperGroup(groups, 1151) == 1150;
                groups[1].alive = 0;
                order = order && BotStageUtil::PickHelperGroup(groups, 1150) == -1;
                check(order, "Bot stage: helpers die before a boss that would come back");

                // Sea Dragon Nest: two stones in a fixed order, one wrong click fails
                const auto eq = [](int id, int value) { BotStageCheck c; c.id = id; c.value = value; return c; };
                const auto set = [](int id, int value) { BotStageStep s; s.id = id; s.value = value; return s; };
                std::vector<BotRuleTrigger> stones(5);
                stones[0].checks = { eq(16, 1), eq(7, 1), eq(14, 1) }; // Success
                stones[0].endCountdown = true;
                stones[1].prop = 62; stones[1].checks = { eq(16, 1), eq(7, 0) }; stones[1].sets = { set(7, 1) };
                stones[2].prop = 60; stones[2].checks = { eq(16, 1), eq(7, 1) }; stones[2].sets = { set(14, 1) };
                stones[3].prop = 60; stones[3].checks = { eq(16, 1), eq(7, 0) }; stones[3].sets = { set(20, 1) }; // Wrong
                stones[4].checks = { eq(16, 1), eq(20, 1) }; stones[4].endCountdown = true; // Failure
                const std::vector<BotSwitchRule> found = BotStageUtil::FindSwitchRules(stones);
                bool switches = found.size() == 1 && found[0].trigger == 0 && found[0].clicks.size() == 2 && found[0].gate.size() == 1 && found[0].gate[0].id == 16;
                switches = switches && BotStageUtil::ClassifyScript("c/LastAimProp.lua") == STAGE_SCRIPT_PROP_CLICKED &&
                           BotStageUtil::ClassifyScript("EndCountDown.lua") == STAGE_SCRIPT_END_COUNTDOWN &&
                           BotStageUtil::ClassifyScript("DefineValueAddInteger.lua") == STAGE_SCRIPT_VALUE_ADD;
                stones[1].adds = { 10 }; // Desert Dragon Nest also counts the clicks
                stones[2].adds = { 10 };
                stones[0].checks.push_back(eq(10, 2));
                switches = switches && BotStageUtil::FindSwitchRules(stones).size() == 1 && BotStageUtil::FindSwitchRules(stones)[0].gate.size() == 1;
                stones[2].prop = 62; // The same prop twice is no job for a party
                switches = switches && BotStageUtil::FindSwitchRules(stones).empty();
                std::vector<BotSwitchSpot> spots(2);
                spots[0].prop = 62; spots[0].x = 1000.f;
                spots[1].prop = 60; spots[1].x = -1000.f; spots[1].ready = true;
                std::vector<BotStageMember> team(3);
                team[0].bot = true; team[0].x = -900.f; team[0].rank = 2; // The tank stays in the fight
                team[1].bot = true; team[1].x = 0.f;
                team[2].bot = true; team[2].x = 900.f;
                std::vector<int> jobs = BotStageUtil::AssignSwitches(spots, team);
                switches = switches && jobs[0] == -1 && jobs[1] == 60 && jobs[2] == 62;
                team.resize(2);
                team[1].claim = 62; // Keeps its way, so the tank has to go
                jobs = BotStageUtil::AssignSwitches(spots, team);
                switches = switches && jobs[0] == 60 && jobs[1] == 62;
                team.resize(1);
                switches = switches && BotStageUtil::AssignSwitches(spots, team)[0] == 60;
                check(switches, "Bot stage: switches of a countdown are found and shared out");

                // Sea Dragon Nest: a dead brother comes back unless the others die within 10 s
                std::vector<BotRuleTrigger> brothers(3);
                brothers[0].dead = { 521 }; brothers[0].sets = { set(26, 1) };
                brothers[1].dead = { 522 }; brothers[1].sets = { set(27, 1) };
                brothers[2].checks = { eq(26, 1), eq(27, 0) }; brothers[2].reborn = { 521 }; brothers[2].sets = { set(26, 0) };
                const std::vector<BotTogetherRule> pair = BotStageUtil::FindTogetherRules(brothers);
                bool together = pair.size() == 1 && pair[0].size() == 2 && pair[0][0].areas.size() == 1 && pair[0][0].areas[0] == 521;
                brothers[2].checks.pop_back(); // Comes back whoever lives: a normal wave
                together = together && BotStageUtil::FindTogetherRules(brothers).empty();
                const std::vector<bool> spared = BotStageUtil::PickSpared({ 0.10f, 0.50f, 0.16f });
                together = together && spared[0] && !spared[1] && !spared[2];
                const std::vector<bool> level = BotStageUtil::PickSpared({ 0.10f, 0.12f, 0.09f });
                together = together && !level[0] && !level[1] && !level[2];
                const std::vector<bool> finish = BotStageUtil::PickSpared({ 0.f, 0.04f });
                check(together && !finish[0] && !finish[1], "Bot stage: monsters that revive each other get low together");

                // Desert Dragon Nest: statues shield the party only while nobody has hurt them
                std::vector<BotShieldMonster> statues(3);
                statues[0].distance = 500.f;
                statues[1].distance = 100.f;
                statues[2].distance = 900.f;
                bool shields = BotStageUtil::PickShieldFocus(statues) == 1 && BotStageUtil::PickShieldFocus(std::vector<BotShieldMonster>()) == -1;
                statues[0].current = true;
                shields = shields && BotStageUtil::PickShieldFocus(statues) == 0;
                statues[2].wanted = true;
                shields = shields && BotStageUtil::PickShieldFocus(statues) == 2;
                statues[1].hpRatio = 0.6f;
                shields = shields && BotStageUtil::PickShieldFocus(statues) == 1;
                const std::vector<int> blocked = BotStageUtil::ParseSkillList("32169;32179;Resist");
                shields = shields && blocked.size() == 2 && blocked[1] == 32179 && BotStageUtil::ParseSkillList(nullptr).empty();
                check(shields, "Bot stage: one shielding monster is killed at a time");

                bool moves = BotStageUtil::DecideMove(move) == STAGE_MOVE_WALK;
                move.etaSec = 1.f;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_PLACE;
                move.busy = true;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_WAIT;
                move.etaSec = 0.5f;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_PLACE;
                move.placed = 4;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_WAIT;
                move.inside = true;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_HOLD;
                move = BotStageMoveContext();
                move.etaSec = 5.f;
                move.linked = false;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_WAIT;
                move.outsideSec = 1.f;
                moves = moves && BotStageUtil::DecideMove(move) == STAGE_MOVE_PLACE;
                check(moves, "Bot stage: walk while there is time, be placed shortly before the check");

                // Push along +x: hit only from the -x side, otherwise walk around
                const BotPushStance behind = BotStageUtil::ComputePushStance(-100.f, 10.f, 0.f, 0.f, 1.f, 0.f, 120.f, 0.f);
                const BotPushStance front = BotStageUtil::ComputePushStance(100.f, 10.f, 0.f, 0.f, 1.f, 0.f, 120.f, 0.f);
                const BotPushStance side = BotStageUtil::ComputePushStance(-100.f, 0.f, 0.f, 0.f, 1.f, 0.f, 120.f, 20.f);
                const BotPushStance onTop = BotStageUtil::ComputePushStance(0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 120.f, 0.f);
                check(behind.mayHit && !behind.around && std::fabs(behind.x + 120.f) < 0.1f && std::fabs(behind.z) < 0.1f &&
                      !front.mayHit && front.around && front.z > 120.f && front.x < 0.f &&
                      side.mayHit && std::fabs(side.x * side.x + side.z * side.z - 14400.f) < 10.f && std::fabs(side.z) > 30.f &&
                      !onTop.mayHit,
                      "Bot stage: a monster is hit only from behind and bots go around it first");
            }

            const auto lines = BotStrategyUtil::ParseCalloutText("\xEF\xBB\xBF# note\r\nA = \xE5\xBF\xAB jump\r\nMuted =\r\nBad\xE5\nLong=abcdef", 6);
            check(lines.size() == 3 && lines.at("A") == L"\u5feb jump" && lines.at("Muted").empty() && lines.at("Long") == L"abcdef",
                  "Callout parser handles BOM, comments, CRLF, muted keys and broken lines");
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
