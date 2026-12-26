// =============================================================================
// IrineCore — modules/Player-Bots/src/PlayerBotsModule.h
// Autonomous AI Party Companion Bots Module with modular strategy engine,
// player-synced level/gear/skill scaling, and full INI configuration.
// =============================================================================
#pragma once

#include "DNLevelCap.h"
#include "ModuleRegistry.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Irine {
namespace Modules {

// Modular combat strategies (composable via config & live party chat commands)
enum CombatStrategyFlags : uint32_t
{
    CS_NONE         = 0,
    CS_TANK         = 1u << 0,
    CS_HEALER       = 1u << 1,
    CS_DPS          = 1u << 2,
    CS_ICESTACK     = 1u << 3,
    CS_SUPPORT      = 1u << 4,
    CS_AOE          = 1u << 5,
    CS_BURST        = 1u << 6,
    CS_THREAT       = 1u << 7,
    CS_AVOID_AOE    = 1u << 8,
    CS_DEFENSIVE    = 1u << 9,
    CS_ASSIST       = 1u << 10,
    CS_FOCUS_BOSS   = 1u << 11,
    CS_CLEAR_ADDS   = 1u << 12,
    CS_SAVE_MANA    = 1u << 13,
    CS_BREAK_PROPS  = 1u << 14,
    CS_DODGE_CANCEL = 1u << 15,
};

// Modular non-combat strategies
enum NonCombatStrategyFlags : uint32_t
{
    NCS_NONE        = 0,
    NCS_FOLLOW      = 1u << 0,
    NCS_STAY        = 1u << 1,
    NCS_BUFF        = 1u << 2,
    NCS_GATHER_GATE = 1u << 3,
    NCS_PASSIVE     = 1u << 4,
};

enum GearSyncModeEnum : int
{
    GEAR_SYNC_FIXED_ENDGAME = 0,
    GEAR_SYNC_MATCH_PLAYER  = 1,
    GEAR_SYNC_LEVEL_ONLY    = 2,
};

// Average reaction of professional players; no bot reacts faster, whatever the settings
constexpr int PVP_MIN_REACTION_MS = 230;

enum PvPBotDifficultyEnum : int
{
    PVP_BOT_EASY   = 0,
    PVP_BOT_NORMAL = 1,
    PVP_BOT_HARD   = 2,
};

// Arena modes that bots can play. Same numbers as PvPCommon::GameMode (checked in DnPvPBotStartGate.cpp).
enum PvPBotModeEnum : int
{
    PVP_BOT_MODE_RESPAWN      = 0,
    PVP_BOT_MODE_ROUND        = 1,
    PVP_BOT_MODE_CAPTAIN      = 2,
    PVP_BOT_MODE_FREE_FOR_ALL = 3,
    PVP_BOT_MODE_GHOUL        = 11,
    PVP_BOT_MODE_GUILD_WAR    = 12,
    PVP_BOT_MODE_OCCUPATION   = 13,
    PVP_BOT_MODE_ALL_KILL     = 14,
    PVP_BOT_MODE_RACING       = 15,
    PVP_BOT_MODE_TOURNAMENT   = 16,
};

// Largest standard arena room and Guild War room bots can fill
constexpr int PVP_BOT_MAX_ROOM_USERS      = 16;
constexpr int PVP_BOT_GUILD_WAR_MAX_USERS = 32;

struct PlayerBotsConfig
{
    // [PlayerBots]
    bool enabled                 = true;
    bool excludeEasyAndNormal    = true;
    int  maxBotsPerParty         = 7;
    bool autoSummonInDungeons    = true;
    bool autoSummonInNests       = true;
    bool useRecommendedPartySize = true;
    bool fillShortRaidParties    = true;  // 2-4 players may enter 8-player Nests; bots take the open seats

    // [Scaling]
    bool syncLevelToPlayer       = true;
    int  levelOffset             = 0;
    int  minBotLevel             = 1;
    int  maxBotLevel             = IRINE_LEVEL_CAP;
    bool unlockJobByLevel        = true;
    bool resyncOnStageTransition = true;

    // [Gear]
    int  gearSyncMode            = GEAR_SYNC_MATCH_PLAYER;
    int  gearQualityOffset       = 0;
    int  minGearRank             = 0; // ITEMRANK_D (Normal)
    int  maxGearRank             = 5; // ITEMRANK_SS (Heroic)
    bool matchPlayerEnchant      = true;
    int  enchantOffset           = 0;
    int  maxEnchantLevel         = 12;
    bool matchPlayerPotentials   = true;
    bool fullBotGear             = true;  // Equip all 13 regular slots including all 4 accessories
    bool fullBotCostume          = true;  // Equip all 16 cash costume slots (0..15 incl. weapons & cash effect)
    bool fullBotCrests           = true;  // Equip all 20 crest/glyph slots (Enhancement, Skill, Special, Cash, Dragon)
    bool equipBotWellsprings     = (IRINE_FEATURE_WELLSPRING != 0); // Equip Cap 60 Wellsprings (ITEMTYPE_SOURCE)
    bool matchPlayerCashCostumes = false; // When 0 (or FullBotCostume=1), bots always wear full costumes
    bool matchPlayerGlyphs       = true;
    bool matchPlayerTalismans    = (IRINE_FEATURE_TALISMAN_GAMEPLAY != 0); // Disabled on CAP_60 (Cap 70+ feature)

    // [Survivability]
    bool botImmortal             = true;  // Bots cannot die (blocks lethal / wipe damage)
    bool botUnlimitedHP          = false; // Bots take 0 net HP loss and stay at full HP
    bool botUnlimitedMP          = false; // Bots consume 0 MP and stay at full MP
    int  botRetreatHpPercent     = 20;    // Fall back below this HP, 0 = never (tanks never do)
    int  botRecoverPercent       = 4;     // Max HP/MP regained per second out of combat or while falling back

    // [Damage] Final damage dealt by bots to monsters, as a percent of their computed damage
    int  botDamagePercent        = 30; // 100 = unscaled
    int  botDamagePercentHard    = 0;  // Per-difficulty override, 0 = use botDamagePercent
    int  botDamagePercentMaster  = 0;
    int  botDamagePercentAbyss   = 0;
    int  botPartyDamageLimit     = 0;  // Cap for all bots together in percent of one bot, 0 = no cap

    // [PartyTactics] Pacing and teamwork in dungeons and Nests; 0 switches a rule off
    bool waitForHumanPull        = true;
    bool splitTrashTargets       = true;
    bool rescueHuman             = true;
    int  rescueHpPercent         = 35;
    int  rescueSurroundCount     = 4;
    int  ultimateIntervalSec     = 8;    // One ultimate per interval for all bots together
    int  fightOpenerSec          = 6;    // No ultimates in the first seconds of a fight
    bool burstOnLowBossHp        = false; // Old behaviour: treat boss HP <= 35% as a burst window
    int  reactionDelayMinMs      = 250;
    int  reactionDelayMaxMs      = 450;
    int  dodgeMistakePercent     = 10;   // Attacks a bot fails to notice; never room wipes or stomps
    bool trashFootworkOnly       = true; // Tumble only against elites, bosses and heavy hits
    bool personalities           = true;
    bool gatherInPartyAreas      = true; // Join a player who waits in an area that needs the whole party
    bool stageMechanics          = true; // Push hounds, take one platform each, share buff areas

    // [PartyBuffs]
    bool enableBotPartyGlobalBuffs    = true; // Global buffs active ONLY while in a party with AI bots
    int  botPartyAtkBonusPercent      = 25;   // +P.Atk / +M.Atk %
    int  botPartyDefBonusPercent      = 25;   // +P.Def / +M.Def %
    int  botPartyHpMpBonusPercent     = 25;   // +Max HP / +Max MP %
    int  botPartySpeedBonusPercent    = 15;   // +Move Speed % (and scaled Action Speed %)
    int  botPartyFinalDmgBonusPercent = 15;   // +Final Damage %

    // [Skills]
    bool learnAllClassSkills       = true; // Learn & use ALL skills of the bot's chosen final class tree (Base + 1st + 2nd job, incl. EX, auras, toggles, stances, both Ultimates)
    bool syncSkillsToLevel         = true;
    bool respectSkillPrerequisites = true;
    int  skillPowerPercent         = 0;  // 0 = full learnable rank when LearnAllClassSkills=1, else match player ratio
    int  healerManaReservePercent  = 25;
    int  dpsManaConservePercent    = 15;
    bool skillTagsV2               = true; // Tell debuffs, taunts and healing relics from plain damage
    bool classRules                = true; // Guardian and Saint keep their key skills for the right moment

    // [Strategies]
    std::string defaultCombatStrategies    = "+aoe,+burst,+threat,+avoid_aoe,+assist,+save_mana,+break_props,+dodge_cancel";
    std::string defaultNonCombatStrategies = "+follow,+buff,+gather_gate";
    bool        applyInstanceStrategies    = true;

    // [CombatAI]
    int  aggroRange               = 1500;
    int  followDistance           = 300;
    int  globalSkillDelayMs       = 260;
    int  reactionJitterMs         = 55;
    int  healThresholdDungeon     = 75;
    int  healThresholdNest        = 82;
    int  criticalHealThreshold    = 42;
    int  selfDefensiveHpThreshold = 35;
    int  overkillSkipHpPercent    = 18;
    int  allySpreadRadius         = 115;
    bool assistHumanLeader        = true;
    bool smartDodgeAllFoes        = true; // Reactively dodge telegraphs & attacks from ALL enemies (not only bosses)
    bool allowBotChatCommands     = true;
    bool enableTacticalCallouts   = true;

    // [PvP] - bots that fill short-handed player-made arena rooms
    bool enablePvPBots            = true;
    bool pvpModeRound             = true;
    bool pvpModeRespawn           = true;
    bool pvpModeFreeForAll        = true;
    bool pvpModeCaptain           = true;
    bool pvpModeOccupation        = true;
    bool pvpModeGuildWar          = true;
    bool pvpModeAllKill           = true;
    bool pvpModeGhoul             = true;
    bool pvpModeRacing            = true;
    bool pvpModeTournament        = true;
    int  pvpDifficulty            = PVP_BOT_NORMAL;
    int  pvpReactionMs            = -1; // -1 = take the value from pvpDifficulty
    int  pvpDodgeChancePercent    = -1;
    int  pvpPunishChancePercent   = -1;
    int  pvpBotDamagePercent      = -1;
    int  pvpComboMaxHpPercent     = -1;
    int  pvpComboMaxSkills        = -1;

    // Never read from the .ini. Set by MakePvPBuildConfig: the bot gets costumes, crests and item options
    // only where the player it is modelled on has them, and options are rolled instead of picked.
    bool strictPlayerMatch        = false;
};

// Effective PvP bot behaviour after the difficulty preset and the overrides are merged
struct PvPBotTuning
{
    int reactionMs          = 450;
    int dodgeChancePercent  = 50;
    int punishChancePercent = 60;
    int damagePercent       = 85;
    int comboMaxHpPercent   = 25; // HP share one opponent may lose in one combo before the bots back off
    int comboMaxSkills      = 3;  // Skills the whole bot team may use in that combo
};

// Limits one combo on one opponent. Shared by all bots of a room, so they cannot take turns to keep a player locked.
struct PvPComboBudget
{
    bool     active        = false;
    bool     backingOff    = false;
    float    freeHp        = -1.f; // HP ratio when the opponent could last act
    float    startHp       = 1.f;
    float    worstLoss     = 0.f;  // Largest HP share lost in one combo, for the match log
    int      skills        = 0;
    int      bigSkills     = 0;
    uint32_t lastActiveMs  = 0;
    uint32_t lastSkillMs   = 0;
    uint32_t backOffEndMs  = 0;
};

// Survivability cheats that apply to a bot in its current room
struct BotSurvivalRules
{
    bool immortal    = false;
    bool unlimitedHP = false;
    bool unlimitedMP = false;
};

// Room snapshot used to decide whether a short-handed PvP room may start with bots
struct PvPBotStartRequest
{
    bool isSupportedMode   = false; // Bots can play this mode and it is switched on
    bool fillByTotal       = false; // Teams are set during the match: only the total number of players matters
    bool isOrdinaryRoom    = false; // Not an event / system guild war / cross-world / ladder room
    bool isWaiting         = false; // Room has not started yet
    bool normalStartAllowed = false; // The original start condition already passes
    int  maxUser           = 0;
    int  maxAllowedUsers   = PVP_BOT_MAX_ROOM_USERS; // Mode-specific upper bound (32 for Guild War, 16 otherwise)
    int  readyTeamA        = 0;
    int  readyTeamB        = 0;
    int  notReadyPlayers   = 0;
};

// Pure helpers shared between GameServer and test suite
namespace BotStrategyUtil
{
    // Job tier: 0 = Base Class (Lv 1-14), 1 = 1st Job (Lv 15-44), 2 = 2nd Job (Lv 45-60)
    int ResolveUnlockedJobTier(int level, bool unlockByLevel) noexcept;
    int ComputeSyncedBotLevel(int humanLevel, const PlayerBotsConfig& cfg) noexcept;
    int ComputeBaselineGearRankForLevel(int botLevel) noexcept;
    int ComputeSyncedGearRank(int botLevel, int humanEquippedCount, float humanAvgRank, const PlayerBotsConfig& cfg) noexcept;
    int ComputeSyncedEnchantLevel(int botLevel, int targetRank, int humanEquippedCount, float humanAvgEnchant, const PlayerBotsConfig& cfg) noexcept;

    // Percent applied to bot damage. Difficulty: 0=Easy, 1=Normal, 2=Hard, 3=Master, 4=Abyss
    int ResolveBotDamagePercent(int difficulty, const PlayerBotsConfig& cfg) noexcept;

    // Bots that join 2-4 real players in a Nest made for at least five (0 = the original party size rule applies).
    // Both the gate check and the bot spawn use this, so nobody is let in without the bots.
    int ComputeRaidFillBots(int realPlayers, int minParty, int maxParty, const PlayerBotsConfig& cfg) noexcept;

    // PvP rooms
    bool ShouldStartPvPWithBots(const PvPBotStartRequest& req, const PlayerBotsConfig& cfg) noexcept;
    // Maximum room capacity bots can fill for the given mode (32 for Guild War, 16 for standard arena modes)
    int GetPvPBotMaxRoomUsers(int gameMode) noexcept;
    // True for an arena mode that bots can play and that is not switched off in the .ini
    bool IsPvPBotModeEnabled(int gameMode, const PlayerBotsConfig& cfg) noexcept;
    // Free-for-all, Ghoul, Racing and Tournament rooms have no fixed teams
    bool IsPvPTotalFillMode(int gameMode) noexcept;
    // Bracket slots in the order they should be given out, so that the first entries meet as late as possible.
    // Holds 0..entries-1 once each; slotCount is the bracket size (4, 8 or 16).
    std::vector<int> MakePvPBracketOrder(int slotCount, int entries);
    // Bots needed per team so both teams reach maxUser / 2 (0 when a team is already full).
    // Rooms without fixed teams also seat players as A or B until the match sets the teams itself.
    // There the bots fill the room up to maxUser, however the players are split.
    void ComputePvPFillCounts(int maxUser, int realTeamA, int realTeamB, bool fillByTotal, int& outBotsA, int& outBotsB) noexcept;
    PvPBotTuning ResolvePvPTuning(const PlayerBotsConfig& cfg) noexcept;
    // One reaction delay. roll01 adds human spread; the result never drops below PVP_MIN_REACTION_MS.
    int ComputePvPReactionMs(int reactionMs, float roll01, float scale) noexcept;
    void UpdatePvPCombo(PvPComboBudget& budget, float hpRatio, bool helpless, uint32_t nowMs, uint32_t backOffMs, const PvPBotTuning& tuning) noexcept;
    // Counts big skills, skills used on an opening, and any skill while a combo is running
    void NotePvPComboSkill(PvPComboBudget& budget, bool onOpening, bool bigSkill, float hpRatio, uint32_t nowMs) noexcept;
    bool CanContinuePvPCombo(const PvPComboBudget& budget, float hpRatio, const PvPBotTuning& tuning) noexcept;
    // Extra dodge / punish chance against an action seen "repeats" times among the opponent's latest attacks
    int ComputePvPHabitBonus(int repeats) noexcept;
    // Pressure (0-1) rises with HP lost, low HP and the number of close enemies, and fades in calm moments
    float StepPvPPressure(float pressure, float hpLostRatio, float hpRatio, int closeEnemies, float deltaSec) noexcept;
    // Copy of cfg with every power bonus removed so PvP bots only get gear comparable to the room master
    PlayerBotsConfig MakePvPBuildConfig(const PlayerBotsConfig& cfg);
    BotSurvivalRules ResolveSurvivalRules(const PlayerBotsConfig& cfg, bool isPvPRoom) noexcept;

    // Strategy parser & formatter (+name, -name, name, reset)
    uint32_t ApplyCombatStrategyModifiers(uint32_t currentMask, const std::string& expr, std::string* pOutUnknown = nullptr);
    uint32_t ApplyNonCombatStrategyModifiers(uint32_t currentMask, const std::string& expr, std::string* pOutUnknown = nullptr);
    std::string FormatCombatStrategies(uint32_t mask);
    std::string FormatNonCombatStrategies(uint32_t mask);
}

class PlayerBotsModule final : public IModule
{
public:
    const char* GetName() const noexcept override { return "Player-Bots"; }
    bool        IsEnabled() const noexcept override { return m_config.enabled; }

    bool OnLoadConfig(const WCHAR* moduleConfigDirPath) override;

    // Difficulty: 0=Easy, 1=Normal, 2=Hard, 3=Master, 4=Abyss
    bool ShouldAutoSummonBots(int difficulty, bool isNest) const noexcept;
    const PlayerBotsConfig& GetConfig() const noexcept { return m_config; }
    // Callout line from Player-Bots-Callouts.conf; fallback when the file or the key is missing
    static std::wstring GetCalloutText(const char* key, const WCHAR* fallback);

    // Safe accessor for GameServer components (falls back to default config if module not registered)
    static const PlayerBotsConfig& GetActiveConfig() noexcept;

private:
    PlayerBotsConfig m_config;
    std::map<std::string, std::wstring> m_callouts;
};

} // namespace Modules
} // namespace Irine
