// =============================================================================
// IrineCore — modules/Player-Bots/src/PlayerBotsModule.cpp
// Autonomous AI Party Companion Bots Module with modular strategy engine,
// player-synced level/gear/skill scaling, and full INI configuration.
// =============================================================================
#include "PlayerBotsModule.h"
#include "BotPartyTactics.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>

namespace Irine {
namespace Modules {

namespace {

float ClampFloat(float v, float lo, float hi) noexcept
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

int ClampInt(int v, int lo, int hi) noexcept
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int ReadIniInt(const WCHAR* section, const WCHAR* key, int defaultVal, const std::wstring& path)
{
    return static_cast<int>(::GetPrivateProfileIntW(section, key, defaultVal, path.c_str()));
}

int ReadIniSignedInt(const WCHAR* section, const WCHAR* key, int defaultVal, const std::wstring& path)
{
    WCHAR buf[64] = { 0 };
    WCHAR defBuf[32] = { 0 };
    swprintf_s(defBuf, L"%d", defaultVal);
    ::GetPrivateProfileStringW(section, key, defBuf, buf, _countof(buf), path.c_str());
    return _wtoi(buf);
}

std::string ReadIniStringA(const WCHAR* section, const WCHAR* key, const char* defaultVal, const std::wstring& path)
{
    WCHAR defWide[512] = { 0 };
    if (defaultVal)
    {
        for (size_t i = 0; defaultVal[i] && i + 1 < _countof(defWide); ++i)
            defWide[i] = static_cast<WCHAR>(static_cast<unsigned char>(defaultVal[i]));
    }
    WCHAR buf[512] = { 0 };
    ::GetPrivateProfileStringW(section, key, defWide, buf, _countof(buf), path.c_str());

    std::string out;
    for (size_t i = 0; buf[i] != L'\0'; ++i)
        out.push_back(static_cast<char>(buf[i] & 0x7F));
    return out;
}

// The Win32 .ini API reads files without a BOM in the system code page, so callout text is read as raw UTF-8
std::string ReadFileBytes(const std::wstring& path)
{
    std::string out;
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || !file)
        return out;
    char buf[1024];
    size_t got = 0;
    while (out.size() < 65536 && (got = std::fread(buf, 1, sizeof(buf), file)) > 0)
        out.append(buf, got);
    std::fclose(file);
    return out;
}

std::string TrimLower(const std::string& in)
{
    size_t start = 0;
    while (start < in.size() && std::isspace(static_cast<unsigned char>(in[start])))
        ++start;
    size_t end = in.size();
    while (end > start && std::isspace(static_cast<unsigned char>(in[end - 1])))
        --end;

    std::string out;
    out.reserve(end - start);
    for (size_t i = start; i < end; ++i)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(in[i]))));
    return out;
}

struct StrategyNamedFlag
{
    const char* name;
    uint32_t    flag;
};

static const StrategyNamedFlag kCombatStrategyTable[] = {
    { "tank",         CS_TANK },
    { "healer",       CS_HEALER },
    { "heal",         CS_HEALER },
    { "dps",          CS_DPS },
    { "icestack",     CS_ICESTACK },
    { "ice",          CS_ICESTACK },
    { "support",      CS_SUPPORT },
    { "aoe",          CS_AOE },
    { "burst",        CS_BURST },
    { "threat",       CS_THREAT },
    { "avoid_aoe",    CS_AVOID_AOE },
    { "avoid",        CS_AVOID_AOE },
    { "dodge",        CS_AVOID_AOE },
    { "defensive",    CS_DEFENSIVE },
    { "def",          CS_DEFENSIVE },
    { "assist",       CS_ASSIST },
    { "focus_boss",   CS_FOCUS_BOSS },
    { "boss",         CS_FOCUS_BOSS },
    { "clear_adds",   CS_CLEAR_ADDS },
    { "adds",         CS_CLEAR_ADDS },
    { "save_mana",    CS_SAVE_MANA },
    { "mana",         CS_SAVE_MANA },
    { "break_props",  CS_BREAK_PROPS },
    { "props",        CS_BREAK_PROPS },
    { "dodge_cancel", CS_DODGE_CANCEL },
    { "cancel",       CS_DODGE_CANCEL },
};

static const StrategyNamedFlag kCombatCanonicalNames[] = {
    { "tank",         CS_TANK },
    { "healer",       CS_HEALER },
    { "dps",          CS_DPS },
    { "icestack",     CS_ICESTACK },
    { "support",      CS_SUPPORT },
    { "aoe",          CS_AOE },
    { "burst",        CS_BURST },
    { "threat",       CS_THREAT },
    { "avoid_aoe",    CS_AVOID_AOE },
    { "defensive",    CS_DEFENSIVE },
    { "assist",       CS_ASSIST },
    { "focus_boss",   CS_FOCUS_BOSS },
    { "clear_adds",   CS_CLEAR_ADDS },
    { "save_mana",    CS_SAVE_MANA },
    { "break_props",  CS_BREAK_PROPS },
    { "dodge_cancel", CS_DODGE_CANCEL },
};

static const StrategyNamedFlag kNonCombatStrategyTable[] = {
    { "follow",      NCS_FOLLOW },
    { "stay",        NCS_STAY },
    { "hold",        NCS_STAY },
    { "buff",        NCS_BUFF },
    { "gather_gate", NCS_GATHER_GATE },
    { "gate",        NCS_GATHER_GATE },
    { "passive",     NCS_PASSIVE },
};

static const StrategyNamedFlag kNonCombatCanonicalNames[] = {
    { "follow",      NCS_FOLLOW },
    { "stay",        NCS_STAY },
    { "buff",        NCS_BUFF },
    { "gather_gate", NCS_GATHER_GATE },
    { "passive",     NCS_PASSIVE },
};

uint32_t ApplyModifierList(uint32_t mask,
                           const std::string& expr,
                           const StrategyNamedFlag* table,
                           size_t tableSize,
                           bool isNonCombat,
                           std::string* pOutUnknown)
{
    std::string token;
    auto processToken = [&](const std::string& raw) {
        std::string s = TrimLower(raw);
        if (s.empty()) return;

        bool bRemove = false;
        if (s[0] == '+')
            s.erase(0, 1);
        else if (s[0] == '-')
        {
            bRemove = true;
            s.erase(0, 1);
        }
        if (s.empty()) return;

        uint32_t found = 0;
        for (size_t i = 0; i < tableSize; ++i)
        {
            if (s == table[i].name)
            {
                found = table[i].flag;
                break;
            }
        }
        if (found == 0)
        {
            if (pOutUnknown)
            {
                if (!pOutUnknown->empty()) pOutUnknown->append(", ");
                pOutUnknown->append(s);
            }
            return;
        }

        if (bRemove)
        {
            mask &= ~found;
        }
        else
        {
            mask |= found;
            // Enforce mutual exclusions for clarity
            if (isNonCombat)
            {
                if (found == NCS_STAY)   mask &= ~NCS_FOLLOW;
                if (found == NCS_FOLLOW) mask &= ~NCS_STAY;
            }
            else
            {
                if (found == CS_FOCUS_BOSS) mask &= ~CS_CLEAR_ADDS;
                if (found == CS_CLEAR_ADDS) mask &= ~CS_FOCUS_BOSS;
            }
        }
    };

    for (size_t i = 0; i <= expr.size(); ++i)
    {
        char ch = (i < expr.size()) ? expr[i] : ',';
        if (ch == ',' || ch == ';' || ch == ' ')
        {
            if (!token.empty())
            {
                processToken(token);
                token.clear();
            }
        }
        else
        {
            token.push_back(ch);
        }
    }
    return mask;
}

std::string FormatFlagMask(uint32_t mask, const StrategyNamedFlag* table, size_t tableSize)
{
    std::string out;
    for (size_t i = 0; i < tableSize; ++i)
    {
        if (mask & table[i].flag)
        {
            if (!out.empty()) out.append(", ");
            out.append(table[i].name);
        }
    }
    return out.empty() ? std::string("none") : out;
}

} // namespace

namespace BotStrategyUtil {

int ResolveUnlockedJobTier(int level, bool unlockByLevel) noexcept
{
    if (!unlockByLevel)
        return 2;
    if (level >= 45)
        return 2;
    if (level >= 15)
        return 1;
    return 0;
}

int ComputeSyncedBotLevel(int humanLevel, const PlayerBotsConfig& cfg) noexcept
{
    int minLv = ClampInt(cfg.minBotLevel, 1, 60);
    int maxLv = ClampInt(cfg.maxBotLevel, minLv, 60);
    if (!cfg.syncLevelToPlayer)
        return maxLv;

    int raw = (humanLevel > 0 ? humanLevel : 1) + cfg.levelOffset;
    return ClampInt(raw, minLv, maxLv);
}

int ComputeBaselineGearRankForLevel(int botLevel) noexcept
{
    // Standard Dragon Nest progression ranks by level bracket:
    // 0=Normal(D), 1=Magic(C), 2=Rare(B), 3=Epic(A)
    if (botLevel < 15) return 1; // Magic (Lv 1-14)
    if (botLevel < 32) return 2; // Rare  (Lv 15-31)
    if (botLevel < 50) return 2; // Rare  (Lv 32-49)
    return 3;                    // Epic  (Lv 50-60)
}

int ComputeSyncedGearRank(int botLevel, int humanEquippedCount, float humanAvgRank, const PlayerBotsConfig& cfg) noexcept
{
    int minR = ClampInt(cfg.minGearRank, 0, 5);
    int maxR = ClampInt(cfg.maxGearRank, minR, 5);

    if (cfg.gearSyncMode == GEAR_SYNC_FIXED_ENDGAME)
        return ClampInt(4, minR, maxR); // Unique/Epic endgame

    int baseRank = ComputeBaselineGearRankForLevel(botLevel);
    if (cfg.gearSyncMode == GEAR_SYNC_MATCH_PLAYER && (humanEquippedCount >= 3 || cfg.strictPlayerMatch))
    {
        baseRank = static_cast<int>(std::floor(humanAvgRank + 0.5f));
    }

    int finalRank = baseRank + cfg.gearQualityOffset;
    return ClampInt(finalRank, minR, maxR);
}

int ComputeSyncedEnchantLevel(int botLevel, int targetRank, int humanEquippedCount, float humanAvgEnchant, const PlayerBotsConfig& cfg) noexcept
{
    int maxE = ClampInt(cfg.maxEnchantLevel, 0, 15);
    if (cfg.gearSyncMode == GEAR_SYNC_FIXED_ENDGAME)
        return maxE;

    // Normal (white) items generally don't need high enhancement
    if (targetRank <= 0)
        return 0;

    int baseEnchant = 0;
    if (cfg.gearSyncMode == GEAR_SYNC_MATCH_PLAYER && cfg.matchPlayerEnchant && (humanEquippedCount >= 3 || cfg.strictPlayerMatch))
    {
        baseEnchant = static_cast<int>(std::floor(humanAvgEnchant + 0.5f));
    }
    else
    {
        // Gentle level-appropriate baseline when not matching player enchant
        if (botLevel >= 50)      baseEnchant = 8;
        else if (botLevel >= 40) baseEnchant = 6;
        else if (botLevel >= 24) baseEnchant = 4;
        else if (botLevel >= 15) baseEnchant = 2;
        else                     baseEnchant = 0;
    }

    return ClampInt(baseEnchant + cfg.enchantOffset, 0, maxE);
}

int ResolveBotDamagePercent(int difficulty, const PlayerBotsConfig& cfg) noexcept
{
    int overridePercent = 0;
    switch (difficulty)
    {
    case 2: overridePercent = cfg.botDamagePercentHard;   break;
    case 3: overridePercent = cfg.botDamagePercentMaster; break;
    case 4: overridePercent = cfg.botDamagePercentAbyss;  break;
    default: break;
    }
    return ClampInt((overridePercent > 0) ? overridePercent : cfg.botDamagePercent, 1, 300);
}

int ComputeRaidFillBots(int realPlayers, int minParty, int maxParty, const PlayerBotsConfig& cfg) noexcept
{
    const int raidPartyMin = 5; // Smaller minimums belong to ordinary dungeons, which keep their own rules
    const int raidPartyMax = 8;
    if (!cfg.enabled || !cfg.fillShortRaidParties)
        return 0;
    if (realPlayers < 2 || realPlayers >= raidPartyMin || minParty < raidPartyMin)
        return 0;

    const int seats = (maxParty <= 0 || maxParty > raidPartyMax) ? raidPartyMax : maxParty;
    const int bots = ClampInt(seats - realPlayers, 0, ClampInt(cfg.maxBotsPerParty, 0, raidPartyMax - 1));
    return (realPlayers + bots >= minParty) ? bots : 0;
}

int GetPvPBotMaxRoomUsers(int gameMode) noexcept
{
    return (gameMode == PVP_BOT_MODE_GUILD_WAR) ? PVP_BOT_GUILD_WAR_MAX_USERS : PVP_BOT_MAX_ROOM_USERS;
}

bool IsPvPBotModeEnabled(int gameMode, const PlayerBotsConfig& cfg) noexcept
{
    switch (gameMode)
    {
    case PVP_BOT_MODE_RESPAWN:      return cfg.pvpModeRespawn;
    case PVP_BOT_MODE_ROUND:        return cfg.pvpModeRound;
    case PVP_BOT_MODE_CAPTAIN:      return cfg.pvpModeCaptain;
    case PVP_BOT_MODE_FREE_FOR_ALL: return cfg.pvpModeFreeForAll;
    case PVP_BOT_MODE_GHOUL:        return cfg.pvpModeGhoul;
    case PVP_BOT_MODE_GUILD_WAR:    return cfg.pvpModeGuildWar;
    case PVP_BOT_MODE_OCCUPATION:   return cfg.pvpModeOccupation;
    case PVP_BOT_MODE_ALL_KILL:     return cfg.pvpModeAllKill;
    case PVP_BOT_MODE_RACING:       return cfg.pvpModeRacing;
    case PVP_BOT_MODE_TOURNAMENT:   return cfg.pvpModeTournament;
    }
    return false;
}

bool IsPvPTotalFillMode(int gameMode) noexcept
{
    return gameMode == PVP_BOT_MODE_FREE_FOR_ALL || gameMode == PVP_BOT_MODE_GHOUL ||
           gameMode == PVP_BOT_MODE_RACING || gameMode == PVP_BOT_MODE_TOURNAMENT;
}

std::vector<int> MakePvPBracketOrder(int slotCount, int entries)
{
    // 0; 0 1; 0 2 1 3; 0 4 2 6 1 5 3 7; ... keeps neighbours in opposite halves of the bracket
    std::vector<int> order(1, 0);
    while (static_cast<int>(order.size()) < slotCount)
    {
        const size_t half = order.size();
        for (size_t i = 0; i < half; ++i)
            order[i] *= 2;
        for (size_t i = 0; i < half; ++i)
            order.push_back(order[i] + 1);
    }

    if (entries < 0)
        entries = 0;
    if (entries < static_cast<int>(order.size()))
        order.resize(entries);

    // The match list has no room for empty slots, so close the gaps
    std::vector<int> packed(order.size(), 0);
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t j = 0; j < order.size(); ++j)
            packed[i] += (order[j] < order[i]) ? 1 : 0;
    return packed;
}

bool ShouldStartPvPWithBots(const PvPBotStartRequest& req, const PlayerBotsConfig& cfg) noexcept
{
    if (!cfg.enabled || !cfg.enablePvPBots)
        return false;
    if (!req.isSupportedMode || !req.isOrdinaryRoom || !req.isWaiting || req.normalStartAllowed)
        return false;
    const int maxAllowed = ClampInt(req.maxAllowedUsers, 2, PVP_BOT_GUILD_WAR_MAX_USERS);
    // 1v1 up to 8v8 (or 16v16 for Guild War)
    if (req.maxUser < 2 || req.maxUser > maxAllowed || (req.maxUser % 2) != 0)
        return false;
    // Everyone who takes part must be ready, exactly as in a normal start
    if (req.notReadyPlayers > 0)
        return false;

    const int perTeam = req.maxUser / 2;
    const int real = req.readyTeamA + req.readyTeamB;
    if (real < 1 || real >= req.maxUser)
        return false;
    return req.fillByTotal || (req.readyTeamA <= perTeam && req.readyTeamB <= perTeam);
}

void ComputePvPFillCounts(int maxUser, int realTeamA, int realTeamB, bool fillByTotal, int& outBotsA, int& outBotsB) noexcept
{
    if (fillByTotal)
    {
        outBotsA = outBotsB = 0;
        for (int left = ClampInt(maxUser, 0, PVP_BOT_GUILD_WAR_MAX_USERS) - realTeamA - realTeamB; left > 0; --left)
            ++((realTeamA + outBotsA <= realTeamB + outBotsB) ? outBotsA : outBotsB);
        return;
    }

    const int perTeam = ClampInt(maxUser, 0, PVP_BOT_GUILD_WAR_MAX_USERS) / 2;
    outBotsA = ClampInt(perTeam - realTeamA, 0, perTeam);
    outBotsB = ClampInt(perTeam - realTeamB, 0, perTeam);
}

PvPBotTuning ResolvePvPTuning(const PlayerBotsConfig& cfg) noexcept
{
    PvPBotTuning t;
    if (cfg.pvpDifficulty <= PVP_BOT_EASY)
    {
        t.reactionMs = 700;
        t.dodgeChancePercent = 25;
        t.punishChancePercent = 30;
        t.damagePercent = 70;
        t.comboMaxHpPercent = 15;
        t.comboMaxSkills = 2;
    }
    else if (cfg.pvpDifficulty >= PVP_BOT_HARD)
    {
        t.reactionMs = 280;
        t.dodgeChancePercent = 75;
        t.punishChancePercent = 85;
        t.damagePercent = 100;
        t.comboMaxHpPercent = 35;
        t.comboMaxSkills = 4;
    }

    if (cfg.pvpReactionMs >= 0)          t.reactionMs = ClampInt(cfg.pvpReactionMs, PVP_MIN_REACTION_MS, 2000);
    if (cfg.pvpDodgeChancePercent >= 0)  t.dodgeChancePercent = ClampInt(cfg.pvpDodgeChancePercent, 0, 100);
    if (cfg.pvpPunishChancePercent >= 0) t.punishChancePercent = ClampInt(cfg.pvpPunishChancePercent, 0, 100);
    if (cfg.pvpBotDamagePercent >= 0)    t.damagePercent = ClampInt(cfg.pvpBotDamagePercent, 1, 300);
    if (cfg.pvpComboMaxHpPercent >= 0)   t.comboMaxHpPercent = ClampInt(cfg.pvpComboMaxHpPercent, 5, 100);
    if (cfg.pvpComboMaxSkills >= 0)      t.comboMaxSkills = ClampInt(cfg.pvpComboMaxSkills, 1, 20);
    return t;
}

int ComputePvPReactionMs(int reactionMs, float roll01, float scale) noexcept
{
    const float ms = static_cast<float>(reactionMs) * (0.75f + ClampFloat(roll01, 0.f, 1.f) * 0.6f) * scale;
    return ClampInt(static_cast<int>(ms), PVP_MIN_REACTION_MS, 3000);
}

void UpdatePvPCombo(PvPComboBudget& b, float hpRatio, bool helpless, uint32_t nowMs, uint32_t backOffMs, const PvPBotTuning& tuning) noexcept
{
    const uint32_t comboGapMs = 900;      // Free for this long: the next hit starts a new combo
    const uint32_t lastSkillMs = 700;     // Time for the last allowed skill to land

    if (b.backingOff)
    {
        if (static_cast<int32_t>(nowMs - b.backOffEndMs) < 0)
            return;
        b.backingOff = false;
        b.freeHp = hpRatio;
    }

    if (!b.active)
    {
        if (!helpless)
        {
            b.freeHp = hpRatio;
            return;
        }
        // The hit that started the combo counts as well
        b.active = true;
        b.startHp = (b.freeHp > hpRatio) ? b.freeHp : hpRatio;
        b.skills = 0;
        b.bigSkills = 0;
        b.lastActiveMs = nowMs;
        b.lastSkillMs = nowMs;
    }

    if (helpless)
    {
        b.lastActiveMs = nowMs;
    }
    else if (nowMs - b.lastActiveMs > comboGapMs)
    {
        b.active = false;
        b.freeHp = hpRatio;
        return;
    }

    const float loss = b.startHp - hpRatio;
    if (loss > b.worstLoss)
        b.worstLoss = loss;
    if (loss * 100.f >= static_cast<float>(tuning.comboMaxHpPercent) ||
        (b.skills >= tuning.comboMaxSkills && nowMs - b.lastSkillMs >= lastSkillMs))
    {
        b.active = false;
        b.backingOff = true;
        b.backOffEndMs = nowMs + backOffMs;
    }
}

void NotePvPComboSkill(PvPComboBudget& b, bool onOpening, bool bigSkill, float hpRatio, uint32_t nowMs) noexcept
{
    if (b.backingOff)
        return;
    if (!b.active)
    {
        // A big skill always opens a budget, or a second one could follow in the same combo
        if (!onOpening && !bigSkill)
            return;
        b.active = true;
        b.startHp = hpRatio;
        b.skills = 0;
        b.bigSkills = 0;
    }
    ++b.skills;
    if (bigSkill)
        ++b.bigSkills;
    b.lastActiveMs = nowMs;
    b.lastSkillMs = nowMs;
}

bool CanContinuePvPCombo(const PvPComboBudget& b, float hpRatio, const PvPBotTuning& tuning) noexcept
{
    if (b.backingOff)
        return false;
    return !b.active || (b.skills < tuning.comboMaxSkills &&
        (b.startHp - hpRatio) * 100.f < static_cast<float>(tuning.comboMaxHpPercent));
}

int ComputePvPHabitBonus(int repeats) noexcept
{
    return ClampInt((repeats - 1) * 8, 0, 25);
}

float StepPvPPressure(float pressure, float hpLostRatio, float hpRatio, int closeEnemies, float deltaSec) noexcept
{
    const float crowd = (closeEnemies > 1) ? static_cast<float>(closeEnemies - 1) * 0.12f : 0.f;
    const float base = ClampFloat((1.f - hpRatio) * 0.35f + crowd, 0.f, 0.6f);
    float p = pressure + ((hpLostRatio > 0.f) ? hpLostRatio * 1.5f : 0.f);
    if (p > base)
        p = (p - 0.15f * deltaSec > base) ? p - 0.15f * deltaSec : base;
    else
        p = (p + 0.5f * deltaSec < base) ? p + 0.5f * deltaSec : base;
    return ClampFloat(p, 0.f, 1.f);
}

PlayerBotsConfig MakePvPBuildConfig(const PlayerBotsConfig& cfg)
{
    PlayerBotsConfig out = cfg;
    out.syncLevelToPlayer       = true;
    out.levelOffset             = 0;
    out.minBotLevel             = 1;
    out.maxBotLevel             = IRINE_LEVEL_CAP;
    out.gearSyncMode            = GEAR_SYNC_MATCH_PLAYER;
    out.gearQualityOffset       = 0;
    out.minGearRank             = 0;
    out.maxGearRank             = 5;
    out.matchPlayerEnchant      = true;
    out.enchantOffset           = 0;
    out.maxEnchantLevel         = 15;
    out.matchPlayerPotentials   = true;
    out.fullBotGear             = false;
    out.fullBotCostume          = false;
    out.fullBotCrests           = false;
    out.equipBotWellsprings     = false;
    out.matchPlayerCashCostumes = true;
    out.matchPlayerGlyphs       = true;
    // Learn skills at the player's own investment level, with one skill per exclusive pair
    out.learnAllClassSkills     = false;
    out.syncSkillsToLevel       = true;
    out.respectSkillPrerequisites = true;
    out.skillPowerPercent       = 0;
    out.strictPlayerMatch       = true;
    return out;
}

BotSurvivalRules ResolveSurvivalRules(const PlayerBotsConfig& cfg, bool isPvPRoom) noexcept
{
    BotSurvivalRules rules;
    if (!isPvPRoom)
    {
        rules.immortal    = cfg.botImmortal;
        rules.unlimitedHP = cfg.botUnlimitedHP;
        rules.unlimitedMP = cfg.botUnlimitedMP;
    }
    return rules;
}

uint32_t ApplyCombatStrategyModifiers(uint32_t currentMask, const std::string& expr, std::string* pOutUnknown)
{
    return ApplyModifierList(currentMask, expr, kCombatStrategyTable, _countof(kCombatStrategyTable), false, pOutUnknown);
}

uint32_t ApplyNonCombatStrategyModifiers(uint32_t currentMask, const std::string& expr, std::string* pOutUnknown)
{
    return ApplyModifierList(currentMask, expr, kNonCombatStrategyTable, _countof(kNonCombatStrategyTable), true, pOutUnknown);
}

std::string FormatCombatStrategies(uint32_t mask)
{
    return FormatFlagMask(mask, kCombatCanonicalNames, _countof(kCombatCanonicalNames));
}

std::string FormatNonCombatStrategies(uint32_t mask)
{
    return FormatFlagMask(mask, kNonCombatCanonicalNames, _countof(kNonCombatCanonicalNames));
}

} // namespace BotStrategyUtil

bool PlayerBotsModule::OnLoadConfig(const WCHAR* moduleConfigDirPath)
{
    const std::wstring path = ResolveModuleConfigPath(moduleConfigDirPath, this);
    m_callouts = BotStrategyUtil::ParseCalloutText(
        ReadFileBytes(ResolveModuleConfigPath(moduleConfigDirPath, L"Player-Bots", L"Player-Bots-Callouts.conf")), 80);

    // [PlayerBots]
    m_config.enabled                 = (ReadIniInt(L"PlayerBots", L"Enabled", 1, path) != 0);
    m_config.excludeEasyAndNormal    = (ReadIniInt(L"PlayerBots", L"ExcludeEasyAndNormal", 1, path) != 0);
    m_config.maxBotsPerParty         = ClampInt(ReadIniInt(L"PlayerBots", L"MaxBotsPerParty", 7, path), 0, 7);
    m_config.autoSummonInDungeons    = (ReadIniInt(L"PlayerBots", L"AutoSummonInDungeons", 1, path) != 0);
    m_config.autoSummonInNests       = (ReadIniInt(L"PlayerBots", L"AutoSummonInNests", 1, path) != 0);
    m_config.useRecommendedPartySize = (ReadIniInt(L"PlayerBots", L"UseRecommendedPartySize", 1, path) != 0);
    m_config.fillShortRaidParties    = (ReadIniInt(L"PlayerBots", L"FillShortRaidParties", 1, path) != 0);

    // [Scaling]
    m_config.syncLevelToPlayer       = (ReadIniInt(L"Scaling", L"SyncLevelToPlayer", 1, path) != 0);
    m_config.levelOffset             = ClampInt(ReadIniSignedInt(L"Scaling", L"LevelOffset", 0, path), -20, 20);
    m_config.minBotLevel             = ClampInt(ReadIniInt(L"Scaling", L"MinBotLevel", 1, path), 1, IRINE_LEVEL_CAP);
    m_config.maxBotLevel             = ClampInt(ReadIniInt(L"Scaling", L"MaxBotLevel", IRINE_LEVEL_CAP, path), m_config.minBotLevel, IRINE_LEVEL_CAP);
    m_config.unlockJobByLevel        = (ReadIniInt(L"Scaling", L"UnlockJobByLevel", 1, path) != 0);
    m_config.resyncOnStageTransition = (ReadIniInt(L"Scaling", L"ResyncOnStageTransition", 1, path) != 0);

    // [Gear]
    m_config.gearSyncMode            = ClampInt(ReadIniInt(L"Gear", L"GearSyncMode", GEAR_SYNC_MATCH_PLAYER, path), 0, 2);
    m_config.gearQualityOffset       = ClampInt(ReadIniSignedInt(L"Gear", L"GearQualityOffset", 0, path), -3, 3);
    m_config.minGearRank             = ClampInt(ReadIniInt(L"Gear", L"MinGearRank", 0, path), 0, 5);
    m_config.maxGearRank             = ClampInt(ReadIniInt(L"Gear", L"MaxGearRank", 5, path), m_config.minGearRank, 5);
    m_config.matchPlayerEnchant      = (ReadIniInt(L"Gear", L"MatchPlayerEnchant", 1, path) != 0);
    m_config.enchantOffset           = ClampInt(ReadIniSignedInt(L"Gear", L"EnchantOffset", 0, path), -15, 15);
    m_config.maxEnchantLevel         = ClampInt(ReadIniInt(L"Gear", L"MaxEnchantLevel", 12, path), 0, 15);
    m_config.matchPlayerPotentials   = (ReadIniInt(L"Gear", L"MatchPlayerPotentials", 1, path) != 0);
    m_config.fullBotGear             = (ReadIniInt(L"Gear", L"FullBotGear", 1, path) != 0);
    m_config.fullBotCostume          = (ReadIniInt(L"Gear", L"FullBotCostume", 1, path) != 0);
    m_config.fullBotCrests           = (ReadIniInt(L"Gear", L"FullBotCrests", 1, path) != 0);
    m_config.equipBotWellsprings     = (ReadIniInt(L"Gear", L"EquipBotWellsprings", (IRINE_FEATURE_WELLSPRING != 0) ? 1 : 0, path) != 0);
    m_config.matchPlayerCashCostumes = (ReadIniInt(L"Gear", L"MatchPlayerCashCostumes", 0, path) != 0);
    m_config.matchPlayerGlyphs       = (ReadIniInt(L"Gear", L"MatchPlayerGlyphs", 1, path) != 0);
#if IRINE_FEATURE_TALISMAN_GAMEPLAY
    m_config.matchPlayerTalismans    = (ReadIniInt(L"Gear", L"MatchPlayerTalismans", 1, path) != 0);
#else
    m_config.matchPlayerTalismans    = false; // Safeguarded OFF on CAP_60 (Cap 70+ feature)
#endif

    // [Survivability]
    m_config.botImmortal             = (ReadIniInt(L"Survivability", L"BotImmortal", 1, path) != 0);
    m_config.botUnlimitedHP          = (ReadIniInt(L"Survivability", L"BotUnlimitedHP", 0, path) != 0);
    m_config.botUnlimitedMP          = (ReadIniInt(L"Survivability", L"BotUnlimitedMP", 0, path) != 0);
    m_config.botRetreatHpPercent     = ClampInt(ReadIniInt(L"Survivability", L"BotRetreatHpPercent", 20, path), 0, 60);
    m_config.botRecoverPercent       = ClampInt(ReadIniInt(L"Survivability", L"BotRecoverPercent", 4, path), 0, 50);

    // [Damage]
    m_config.botDamagePercent        = ClampInt(ReadIniInt(L"Damage", L"BotDamagePercent", 30, path), 1, 300);
    m_config.botDamagePercentHard    = ClampInt(ReadIniInt(L"Damage", L"BotDamagePercentHard", 0, path), 0, 300);
    m_config.botDamagePercentMaster  = ClampInt(ReadIniInt(L"Damage", L"BotDamagePercentMaster", 0, path), 0, 300);
    m_config.botDamagePercentAbyss   = ClampInt(ReadIniInt(L"Damage", L"BotDamagePercentAbyss", 0, path), 0, 300);
    m_config.botPartyDamageLimit     = ClampInt(ReadIniInt(L"Damage", L"BotPartyDamageLimit", 0, path), 0, 700);

    // [PartyTactics]
    m_config.waitForHumanPull        = (ReadIniInt(L"PartyTactics", L"WaitForPlayerPull", 1, path) != 0);
    m_config.splitTrashTargets       = (ReadIniInt(L"PartyTactics", L"SplitTrashTargets", 1, path) != 0);
    m_config.rescueHuman             = (ReadIniInt(L"PartyTactics", L"RescuePlayer", 1, path) != 0);
    m_config.rescueHpPercent         = ClampInt(ReadIniInt(L"PartyTactics", L"RescueHpPercent", 35, path), 5, 90);
    m_config.rescueSurroundCount     = ClampInt(ReadIniInt(L"PartyTactics", L"RescueSurroundCount", 4, path), 0, 20);
    m_config.ultimateIntervalSec     = ClampInt(ReadIniInt(L"PartyTactics", L"UltimateIntervalSec", 8, path), 0, 120);
    m_config.fightOpenerSec          = ClampInt(ReadIniInt(L"PartyTactics", L"FightOpenerSec", 6, path), 0, 60);
    m_config.burstOnLowBossHp        = (ReadIniInt(L"PartyTactics", L"BurstOnLowBossHp", 0, path) != 0);
    m_config.reactionDelayMinMs      = ClampInt(ReadIniInt(L"PartyTactics", L"ReactionDelayMinMs", 250, path), 0, 1500);
    m_config.reactionDelayMaxMs      = ClampInt(ReadIniInt(L"PartyTactics", L"ReactionDelayMaxMs", 450, path), m_config.reactionDelayMinMs, 1500);
    m_config.dodgeMistakePercent     = ClampInt(ReadIniInt(L"PartyTactics", L"DodgeMistakePercent", 10, path), 0, 100);
    m_config.trashFootworkOnly       = (ReadIniInt(L"PartyTactics", L"TrashFootworkOnly", 1, path) != 0);
    m_config.personalities           = (ReadIniInt(L"PartyTactics", L"Personalities", 1, path) != 0);
    m_config.gatherInPartyAreas      = (ReadIniInt(L"PartyTactics", L"GatherInPartyAreas", 1, path) != 0);
    m_config.stageMechanics          = (ReadIniInt(L"PartyTactics", L"StageMechanics", 1, path) != 0);

    // [PartyBuffs]
    m_config.enableBotPartyGlobalBuffs    = (ReadIniInt(L"PartyBuffs", L"EnableBotPartyGlobalBuffs", 1, path) != 0);
    m_config.botPartyAtkBonusPercent      = ClampInt(ReadIniInt(L"PartyBuffs", L"BotPartyAtkBonusPercent", 25, path), 0, 300);
    m_config.botPartyDefBonusPercent      = ClampInt(ReadIniInt(L"PartyBuffs", L"BotPartyDefBonusPercent", 25, path), 0, 300);
    m_config.botPartyHpMpBonusPercent     = ClampInt(ReadIniInt(L"PartyBuffs", L"BotPartyHpMpBonusPercent", 25, path), 0, 300);
    m_config.botPartySpeedBonusPercent    = ClampInt(ReadIniInt(L"PartyBuffs", L"BotPartySpeedBonusPercent", 15, path), 0, 100);
    m_config.botPartyFinalDmgBonusPercent = ClampInt(ReadIniInt(L"PartyBuffs", L"BotPartyFinalDmgBonusPercent", 15, path), 0, 200);

    // [Skills]
    m_config.learnAllClassSkills       = (ReadIniInt(L"Skills", L"LearnAllClassSkills", 1, path) != 0);
    m_config.syncSkillsToLevel         = (ReadIniInt(L"Skills", L"SyncSkillsToLevel", 1, path) != 0);
    m_config.respectSkillPrerequisites = (ReadIniInt(L"Skills", L"RespectSkillPrerequisites", 1, path) != 0);
    m_config.skillPowerPercent         = ClampInt(ReadIniInt(L"Skills", L"SkillPowerPercent", 0, path), 0, 100);
    m_config.healerManaReservePercent  = ClampInt(ReadIniInt(L"Skills", L"HealerManaReservePercent", 25, path), 0, 80);
    m_config.dpsManaConservePercent    = ClampInt(ReadIniInt(L"Skills", L"DpsManaConservePercent", 15, path), 0, 80);
    m_config.skillTagsV2               = (ReadIniInt(L"Skills", L"SkillTagsV2", 1, path) != 0);
    m_config.classRules                = (ReadIniInt(L"Skills", L"ClassRules", 1, path) != 0);

    // [Strategies]
    m_config.defaultCombatStrategies = ReadIniStringA(
        L"Strategies", L"DefaultCombatStrategies",
        "+aoe,+burst,+threat,+avoid_aoe,+assist,+save_mana,+break_props,+dodge_cancel", path);
    m_config.defaultNonCombatStrategies = ReadIniStringA(
        L"Strategies", L"DefaultNonCombatStrategies",
        "+follow,+buff,+gather_gate", path);
    m_config.applyInstanceStrategies = (ReadIniInt(L"Strategies", L"ApplyInstanceStrategies", 1, path) != 0);

    // [CombatAI] — also read legacy [PlayerBots] keys as fallback so old configs keep working
    int legacyAggro  = ReadIniInt(L"PlayerBots", L"AggroRange", 1500, path);
    int legacyFollow = ReadIniInt(L"PlayerBots", L"FollowDistance", 300, path);
    m_config.aggroRange               = ClampInt(ReadIniInt(L"CombatAI", L"AggroRange", legacyAggro, path), 400, 4000);
    m_config.followDistance           = ClampInt(ReadIniInt(L"CombatAI", L"FollowDistance", legacyFollow, path), 120, 1200);
    m_config.globalSkillDelayMs       = ClampInt(ReadIniInt(L"CombatAI", L"GlobalSkillDelayMs", 260, path), 80, 1500);
    m_config.reactionJitterMs         = ClampInt(ReadIniInt(L"CombatAI", L"ReactionJitterMs", 55, path), 0, 300);
    m_config.healThresholdDungeon     = ClampInt(ReadIniInt(L"CombatAI", L"HealThresholdDungeon", 75, path), 30, 95);
    m_config.healThresholdNest        = ClampInt(ReadIniInt(L"CombatAI", L"HealThresholdNest", 82, path), 35, 95);
    m_config.criticalHealThreshold    = ClampInt(ReadIniInt(L"CombatAI", L"CriticalHealThreshold", 42, path), 15, 75);
    m_config.selfDefensiveHpThreshold = ClampInt(ReadIniInt(L"CombatAI", L"SelfDefensiveHpThreshold", 35, path), 10, 75);
    m_config.overkillSkipHpPercent    = ClampInt(ReadIniInt(L"CombatAI", L"OverkillSkipHpPercent", 18, path), 0, 50);
    m_config.allySpreadRadius         = ClampInt(ReadIniInt(L"CombatAI", L"AllySpreadRadius", 115, path), 0, 300);
    m_config.assistHumanLeader        = (ReadIniInt(L"CombatAI", L"AssistHumanLeader", 1, path) != 0);
    m_config.smartDodgeAllFoes        = (ReadIniInt(L"CombatAI", L"SmartDodgeAllFoes", 1, path) != 0);
    m_config.allowBotChatCommands     = (ReadIniInt(L"CombatAI", L"AllowBotChatCommands", 1, path) != 0);
    m_config.enableTacticalCallouts   = (ReadIniInt(L"CombatAI", L"EnableTacticalCallouts", 1, path) != 0);

    // [PvP]
    m_config.enablePvPBots          = (ReadIniInt(L"PvP", L"EnablePvPBots", 1, path) != 0);
    m_config.pvpModeRound           = (ReadIniInt(L"PvP", L"ModeRound", 1, path) != 0);
    m_config.pvpModeRespawn         = (ReadIniInt(L"PvP", L"ModeRespawn", 1, path) != 0);
    m_config.pvpModeFreeForAll      = (ReadIniInt(L"PvP", L"ModeFreeForAll", 1, path) != 0);
    m_config.pvpModeCaptain         = (ReadIniInt(L"PvP", L"ModeCaptain", 1, path) != 0);
    m_config.pvpModeOccupation      = (ReadIniInt(L"PvP", L"ModeOccupation", 1, path) != 0);
    m_config.pvpModeGuildWar        = (ReadIniInt(L"PvP", L"ModeGuildWar", 1, path) != 0);
    m_config.pvpModeAllKill         = (ReadIniInt(L"PvP", L"ModeAllKill", 1, path) != 0);
    m_config.pvpModeGhoul           = (ReadIniInt(L"PvP", L"ModeGhoul", 1, path) != 0);
    m_config.pvpModeRacing          = (ReadIniInt(L"PvP", L"ModeRacing", 1, path) != 0);
    m_config.pvpModeTournament      = (ReadIniInt(L"PvP", L"ModeTournament", 1, path) != 0);
    m_config.pvpDifficulty          = ClampInt(ReadIniSignedInt(L"PvP", L"Difficulty", PVP_BOT_NORMAL, path), PVP_BOT_EASY, PVP_BOT_HARD);
    m_config.pvpReactionMs          = ClampInt(ReadIniSignedInt(L"PvP", L"ReactionMs", -1, path), -1, 2000);
    m_config.pvpDodgeChancePercent  = ClampInt(ReadIniSignedInt(L"PvP", L"DodgeChancePercent", -1, path), -1, 100);
    m_config.pvpPunishChancePercent = ClampInt(ReadIniSignedInt(L"PvP", L"PunishChancePercent", -1, path), -1, 100);
    m_config.pvpBotDamagePercent    = ClampInt(ReadIniSignedInt(L"PvP", L"BotDamagePercent", -1, path), -1, 300);
    m_config.pvpComboMaxHpPercent   = ClampInt(ReadIniSignedInt(L"PvP", L"ComboMaxHpPercent", -1, path), -1, 100);
    m_config.pvpComboMaxSkills      = ClampInt(ReadIniSignedInt(L"PvP", L"ComboMaxSkills", -1, path), -1, 20);

    return true;
}

bool PlayerBotsModule::ShouldAutoSummonBots(int difficulty, bool isNest) const noexcept
{
    if (!m_config.enabled)
        return false;
    // Easy (0) and Normal (1) regular stages never summon bots when ExcludeEasyAndNormal is active
    if (m_config.excludeEasyAndNormal && !isNest && (difficulty == 0 || difficulty == 1))
        return false;
    return isNest ? m_config.autoSummonInNests : m_config.autoSummonInDungeons;
}

const PlayerBotsConfig& PlayerBotsModule::GetActiveConfig() noexcept
{
    static const PlayerBotsConfig s_DefaultConfig;
    IModule* pMod = ModuleRegistry::Instance().GetModule("Player-Bots");
    if (pMod)
    {
        auto* pBots = dynamic_cast<PlayerBotsModule*>(pMod);
        if (pBots)
            return pBots->GetConfig();
    }
    return s_DefaultConfig;
}

std::wstring PlayerBotsModule::GetCalloutText(const char* key, const WCHAR* fallback)
{
    if (auto* bots = dynamic_cast<PlayerBotsModule*>(ModuleRegistry::Instance().GetModule("Player-Bots")))
    {
        const auto it = bots->m_callouts.find(key ? key : "");
        if (it != bots->m_callouts.end())
            return it->second; // An empty value mutes that callout
    }
    return fallback ? fallback : L"";
}

void Addmod_Player_BotsScripts()
{
    ModuleRegistry::Instance().RegisterModule(std::unique_ptr<IModule>(new PlayerBotsModule()));
}

} // namespace Modules
} // namespace Irine
