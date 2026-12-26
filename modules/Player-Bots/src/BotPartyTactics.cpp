// =============================================================================
// IrineCore - modules/Player-Bots/src/BotPartyTactics.cpp
// Pure decision helpers for dungeon and Nest party bots.
// =============================================================================
#include "BotPartyTactics.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Irine {
namespace Modules {
namespace BotStrategyUtil {

namespace {

float ClampFloat(float v, float lo, float hi) noexcept
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

float FlatDistance(float x1, float z1, float x2, float z2) noexcept
{
    return std::sqrt((x1 - x2) * (x1 - x2) + (z1 - z2) * (z1 - z2));
}

// fileName in lower case; scriptPath may have folders in front
bool IsScriptFile(const char* scriptPath, const char* fileName) noexcept
{
    if (!scriptPath)
        return false;
    const char* name = scriptPath;
    for (const char* p = scriptPath; *p; ++p)
    {
        if (*p == '\\' || *p == '/')
            name = p + 1;
    }
    for (; *name && *fileName; ++name, ++fileName)
    {
        const char c = (*name >= 'A' && *name <= 'Z') ? static_cast<char>(*name - 'A' + 'a') : *name;
        if (c != *fileName)
            return false;
    }
    return !*name && !*fileName;
}

bool ContainsNoCase(const char* text, const char* needle) noexcept
{
    for (; *text; ++text)
    {
        const char* t = text;
        const char* n = needle;
        while (*t && *n)
        {
            char a = *t;
            char b = *n;
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) break;
            ++t;
            ++n;
        }
        if (!*n) return true;
    }
    return false;
}

std::wstring DecodeUtf8(const std::string& in, size_t maxChars)
{
    std::wstring out;
    size_t i = 0;
    while (i < in.size() && out.size() < maxChars)
    {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        uint32_t cp = 0;
        size_t extra = 0;
        if (c < 0x80)                { cp = c; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else                         { ++i; continue; }

        if (i + extra >= in.size())
            break;
        bool valid = true;
        for (size_t k = 1; k <= extra; ++k)
        {
            const unsigned char cc = static_cast<unsigned char>(in[i + k]);
            if ((cc & 0xC0) != 0x80) { valid = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!valid) { ++i; continue; }
        i += extra + 1;

        if (cp < 0x20 || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            continue;
        if (cp >= 0x10000)
        {
            if (out.size() + 2 > maxChars)
                break;
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        }
        else
        {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
    return out;
}

std::string TrimBlanks(const std::string& in)
{
    const char* const blanks = " \t\r\n";
    const size_t first = in.find_first_not_of(blanks);
    if (first == std::string::npos)
        return std::string();
    return in.substr(first, in.find_last_not_of(blanks) - first + 1);
}

} // namespace

float ComputeSharedBotDamagePercent(int perBotPercent, int partyLimitPercent, int botCount, bool rescue) noexcept
{
    const float perBot = static_cast<float>(perBotPercent);
    if (partyLimitPercent <= 0 || botCount <= 0 || rescue)
        return perBot;
    const float share = perBot * (static_cast<float>(partyLimitPercent) / 100.f) / static_cast<float>(botCount);
    return (share < perBot) ? share : perBot;
}

bool IsFightOpener(const BotUltimateContext& ctx, uint32_t nowMs, uint32_t openerMs) noexcept
{
    return openerMs > 0 && ctx.hasFightStart && (nowMs - ctx.fightStartMs) < openerMs;
}

bool IsUltimateAllowed(const BotUltimateContext& ctx, uint32_t nowMs, uint32_t intervalMs, uint32_t openerMs) noexcept
{
    if (IsFightOpener(ctx, nowMs, openerMs))
        return false;
    return intervalMs == 0 || !ctx.hasLastUltimate || (nowMs - ctx.lastUltimateMs) >= intervalMs;
}

bool MayEngageFoe(const BotPullContext& ctx) noexcept
{
    if (ctx.isHumanTarget)
        return true;
    return ctx.isFightRunning && (ctx.isAggroOnParty || ctx.isWounded || ctx.isNearHumanTarget);
}

int PickAssistIndex(uint32_t targetUID, int candidateCount) noexcept
{
    return (candidateCount > 0) ? static_cast<int>(targetUID % static_cast<uint32_t>(candidateCount)) : -1;
}

int ComputeTrashSplitScore(const BotSplitContext& ctx) noexcept
{
    int score = -140 * ((ctx.otherBotsOnFoe > 0) ? ctx.otherBotsOnFoe : 0);
    if (ctx.isAssistBot && ctx.isHumanTarget)
        return 0;
    if (ctx.isHumanTarget)
        score -= 780; // Cancels the assist bonus every bot gets for the player's target
    if (ctx.isAggroOnHealer && !ctx.isTank)
        score += 460;
    // Leave foes next to the player alone unless they attack the player. Tanks never get that proximity bonus.
    if (ctx.isNearHuman && !ctx.isAggroOnHuman && !ctx.isTank)
        score -= 360;
    return score;
}

bool IsHumanInTrouble(float hpRatio, bool isDown, int attackersNearby, int hpPercentThreshold, int surroundCount) noexcept
{
    if (attackersNearby <= 0)
        return false;
    return isDown || hpRatio * 100.f <= static_cast<float>(hpPercentThreshold) ||
           (surroundCount > 0 && attackersNearby >= surroundCount);
}

int ComputeReactionMs(int minMs, int maxMs, float roll01, bool alreadyAlert) noexcept
{
    if (minMs < 0) minMs = 0;
    if (maxMs < minMs) maxMs = minMs;
    const int ms = minMs + static_cast<int>(static_cast<float>(maxMs - minMs) * ClampFloat(roll01, 0.f, 1.f));
    return alreadyAlert ? ms / 2 : ms;
}

bool ShouldTumble(bool isEliteOrBoss, bool isWipeOrStomp, float threatDamageRatio, bool selfCritical, bool trashFootworkOnly) noexcept
{
    if (!trashFootworkOnly || isEliteOrBoss || isWipeOrStomp || selfCritical)
        return true;
    return threatDamageRatio >= 0.25f;
}

bool IsFoeCombatAction(const char* actionName) noexcept
{
    if (!actionName || !actionName[0])
        return false;
    // Battle idles (Attack_Stand, Stand_Attack_*), strafing (Move_*_Skill) and reactions (Hit_*, *_Behit)
    static const char* const kNeverAttack[] = { "Attack_Stand", "AttackStand", "Behit" };
    for (const char* name : kNeverAttack)
    {
        if (ContainsNoCase(actionName, name))
            return false;
    }
    static const char* const kIdlePrefixes[] = { "Stand", "Move", "Hit" };
    for (const char* prefix : kIdlePrefixes)
    {
        if (std::strncmp(actionName, prefix, std::strlen(prefix)) == 0)
            return false;
    }
    if (ContainsNoCase(actionName, "Attack") || ContainsNoCase(actionName, "Skill"))
        return true;
    static const char* const kIdleNames[] = { "Stand", "Move", "Hit", "Down", "Die" };
    for (const char* idle : kIdleNames)
    {
        if (std::strstr(actionName, idle) != nullptr)
            return false;
    }
    return true;
}

bool UpdateRetreat(bool retreating, float hpRatio, int enterPercent, bool isTank) noexcept
{
    // A tank would drag the boss into the healer and the player
    if (enterPercent <= 0 || isTank)
        return false;
    const float enter = static_cast<float>(enterPercent) / 100.f;
    return hpRatio <= (retreating ? enter + 0.25f : enter);
}

float ComputeHealOrder(float hpRatio, bool isBot, bool botImmortal) noexcept
{
    if (isBot)
        return hpRatio;
    if (botImmortal && hpRatio < 0.60f)
        return hpRatio - 1.f;
    return hpRatio - 0.14f;
}

bool LearnSkillRange(BotRangeLearnState& state, float castDist, float staticMax, bool hit) noexcept
{
    const float kMinRange = 80.f;
    const int   kWhiffsBeforeShrink = 3;
    if (staticMax < kMinRange)
        staticMax = kMinRange;
    if (state.learnedMax <= 0.f)
        state.learnedMax = staticMax;

    if (hit)
    {
        state.consecutiveWhiffs = 0;
        const float verified = ClampFloat(castDist, 0.f, staticMax);
        if (verified > state.verifiedHitMax)
            state.verifiedHitMax = verified;
        if (castDist > state.learnedMax * 0.92f)
            state.learnedMax = ClampFloat(state.learnedMax + 18.f, kMinRange, staticMax);
        if (state.learnedMax < state.verifiedHitMax)
            state.learnedMax = state.verifiedHitMax;
        return false;
    }

    if (++state.consecutiveWhiffs < kWhiffsBeforeShrink)
        return false;
    state.consecutiveWhiffs = 0;

    const float floorRange = (state.verifiedHitMax > kMinRange) ? state.verifiedHitMax : kMinRange;
    const float candidate = ClampFloat(castDist * 0.82f, floorRange, staticMax);
    if (candidate >= state.learnedMax - 8.f)
        return false;
    state.learnedMax = candidate;
    return true;
}

BotPersonality PickPersonality(uint32_t seed, int slotIndex) noexcept
{
    const uint32_t slot = static_cast<uint32_t>(slotIndex > 0 ? slotIndex : 0);
    return static_cast<BotPersonality>((seed % 3u + slot) % 3u);
}

BotPersonalityTuning GetPersonalityTuning(BotPersonality personality, bool enabled) noexcept
{
    BotPersonalityTuning tuning;
    if (!enabled)
        return tuning;
    switch (personality)
    {
    case BOT_AGGRESSIVE:
        tuning.rangeScale = 0.88f;
        tuning.delayScale = 0.90f;
        break;
    case BOT_PROTECTIVE:
        tuning.rangeScale = 1.08f;
        tuning.delayScale = 1.12f;
        tuning.peelBonus  = 220;
        break;
    default:
        break;
    }
    return tuning;
}

BotGateStep DecideGateStep(const BotGateContext& ctx) noexcept
{
    if (!ctx.playerWaiting || !ctx.gateOpen)
        return GATE_IDLE;
    if (ctx.botReady || ctx.stageRequested || ctx.cancelled || ctx.fightRunning)
        return GATE_HOLD;
    if (ctx.botInside)
        return GATE_MARK_READY;

    // Walking comes first. A bot that cannot walk in (portal on an altar or behind a ledge) gets
    // placed inside once it stands next to it.
    float limitSec = 4.5f;
    if (ctx.distance > 1800.f)
        limitSec = 0.f;
    else if (!ctx.walkable && ctx.distance < 350.f)
        limitSec = 1.f;
    else if (ctx.stuck)
        limitSec = 2.2f;

    // Let a jump, knockdown or skill end first, but never wait for it forever
    if (ctx.inAir || ctx.isDown || ctx.staggered || ctx.acting)
        limitSec += 2.5f;

    return ctx.waitSec >= limitSec ? GATE_TELEPORT : GATE_WALK;
}

bool ShouldEnterGateAhead(const BotGateContext& ctx) noexcept
{
    if (ctx.playerWaiting || !ctx.playerNear || !ctx.gateOpen || ctx.stageRequested || ctx.cancelled || ctx.fightRunning)
        return false;
    if (ctx.botInside || ctx.walkable)
        return false;
    float limitSec = ctx.floorKnown ? 2.5f : 6.f;
    if (ctx.inAir || ctx.isDown || ctx.staggered || ctx.acting)
        limitSec += 2.5f;
    return ctx.waitSec >= limitSec;
}

float StepGateWait(float waitSec, bool playerWaiting, float deltaSec) noexcept
{
    if (playerWaiting)
        return waitSec + deltaSec;
    return waitSec > deltaSec ? waitSec - deltaSec : 0.f;
}

const char* DescribeGateWait(const BotGateContext& ctx) noexcept
{
    if (!ctx.playerWaiting && !ctx.playerNear) return "no-player-in-gate";
    if (!ctx.gateOpen)          return "gate-closed";
    if (ctx.botReady)           return "ready";
    if (ctx.stageRequested)     return "stage-requested";
    if (ctx.cancelled)          return "player-cancelled";
    if (ctx.fightRunning)       return "fight";
    if (!ctx.playerWaiting)     return ctx.playerInBox ? "player-not-registered" : "player-outside-gate";
    if (ctx.botInside)          return ctx.refused ? "server-refused" : "inside";
    if (ctx.inAir)              return "in-air";
    if (ctx.isDown)             return "down";
    if (ctx.staggered)          return "staggered";
    if (ctx.acting)             return "acting";
    if (!ctx.walkable)          return "no-walk-path";
    return ctx.stuck ? "stuck" : "walking";
}

void RecordTrail(std::vector<BotTrailPoint>& trail, float x, float y, float z, bool airborne, float minStep, size_t maxPoints)
{
    BotTrailPoint point;
    point.x = x;
    point.y = y;
    point.z = z;
    if (!trail.empty())
    {
        const BotTrailPoint& last = trail.back();
        const float flat = FlatDistance(last.x, last.z, x, z);
        const float rise = std::fabs(y - last.y);
        if (flat < minStep && rise < 40.f)
            return;
        // Too far for one step between two samples: the player was moved
        point.jumped = airborne || flat > 220.f || rise > 120.f;
    }
    trail.push_back(point);
    if (trail.size() > maxPoints)
        trail.erase(trail.begin());
}

int FindTrailPoint(const std::vector<BotTrailPoint>& trail, float x, float y, float z) noexcept
{
    for (int i = (int)trail.size() - 1; i >= 0; --i)
    {
        if (std::fabs(trail[i].y - y) < 60.f && FlatDistance(trail[i].x, trail[i].z, x, z) < 75.f)
            return i;
    }
    return -1;
}

std::vector<int> OrderTrailSpots(const std::vector<BotTrailPoint>& trail, float playerX, float playerY, float playerZ, int slot)
{
    std::vector<int> apart, close;
    for (int i = (int)trail.size() - 1; i >= 0; --i)
    {
        const BotTrailPoint& p = trail[i];
        const float flat = FlatDistance(p.x, p.z, playerX, playerZ);
        if (p.badSec > 0.f || flat > 700.f || std::fabs(p.y - playerY) > 260.f)
            continue;
        (flat < 60.f ? close : apart).push_back(i);
    }
    // The first four free spots are shared out, so the bots do not all end up in one place
    const size_t shared = apart.size() < 4 ? apart.size() : 4;
    if (shared > 1 && slot > 0)
        std::rotate(apart.begin(), apart.begin() + (slot % (int)shared), apart.begin() + shared);
    apart.insert(apart.end(), close.begin(), close.end());
    return apart;
}

bool IsFollowBlocked(const BotFollowContext& ctx) noexcept
{
    if (!ctx.linked && (ctx.heightGap > 80.f || ctx.distance > 350.f))
        return true;
    return ctx.stuck && ctx.distance > 250.f;
}

BotFollowStep DecideFollowStep(const BotFollowContext& ctx) noexcept
{
    if (!IsFollowBlocked(ctx))
        return FOLLOW_NORMAL;
    // Foes in reach come first: a bot is taken out of a fight only when it cannot take part in it,
    // or when it would have to fight inside a trap
    if (ctx.fighting && ctx.foeInReach && !ctx.inTrap)
        return FOLLOW_WAIT;
    if (ctx.onTrail && !ctx.busy && !ctx.fighting)
        return FOLLOW_TRAIL;
    if (!ctx.spotKnown)
        return FOLLOW_WAIT;

    float limitSec = ctx.approachable ? 4.f : 1.2f;
    if (ctx.fighting)
        limitSec = 3.f;
    else if (ctx.inTrap)
        limitSec = 0.5f;
    if (ctx.busy)
        limitSec += 2.5f;
    return ctx.blockedSec >= limitSec ? FOLLOW_PLACE : FOLLOW_WAIT;
}

const char* DescribeFollowGap(const BotFollowContext& ctx) noexcept
{
    if (!IsFollowBlocked(ctx))             return "reachable";
    if (ctx.fighting && ctx.foeInReach && !ctx.inTrap) return "fight";
    if (!ctx.onTrail && !ctx.spotKnown)    return "no-solid-spot";
    if (ctx.busy)                          return "busy";
    if (ctx.linked)                        return "stuck";
    return ctx.heightGap > 80.f ? "other-level" : "no-walk-path";
}

float ComputeJumpReach(float jumpSpeed, float gravity, float moveSpeed, float rise) noexcept
{
    if (jumpSpeed <= 0.f || gravity <= 0.f || moveSpeed <= 0.f)
        return -1.f;
    // Feet have to clear the edge by a little
    const float apex = jumpSpeed * jumpSpeed / (2.f * gravity) * 100.f;
    if (rise > apex - 20.f)
        return -1.f;
    const float airSec = (jumpSpeed + std::sqrt(jumpSpeed * jumpSpeed - 2.f * gravity * rise * 0.01f)) / gravity;
    return airSec * moveSpeed;
}

bool IsWholePartyAreaScript(const char* scriptPath) noexcept
{
    return IsScriptFile(scriptPath, "allplayerisinsideareal.lua") || IsScriptFile(scriptPath, "allplayerisinsideareawithoutghost.lua");
}

bool IsAnyMemberAreaScript(const char* scriptPath) noexcept
{
    return IsScriptFile(scriptPath, "playerisinsidearea.lua") || IsScriptFile(scriptPath, "playerisinsideareabutnotall.lua") ||
           IsScriptFile(scriptPath, "playerandgostisinsidearea.lua") || IsScriptFile(scriptPath, "onemoreplayerisinsideareawithoutghost.lua");
}

float ComputeAreaMargin(float halfSize) noexcept
{
    return ClampFloat(halfSize * 0.5f, 0.f, 35.f);
}

std::vector<BotAreaSpot> OrderAreaSpots(float halfWidth, float halfDepth, float playerX, float playerZ, int slot)
{
    const int GRID = 7;
    const int SLOTS = 8;
    const float REACH = 180.f;
    const float limitX = halfWidth - ComputeAreaMargin(halfWidth);
    const float limitZ = halfDepth - ComputeAreaMargin(halfDepth);
    const float midX = ClampFloat(playerX, -limitX, limitX);
    const float midZ = ClampFloat(playerZ, -limitZ, limitZ);
    const float loX = ClampFloat(midX - REACH, -limitX, limitX);
    const float hiX = ClampFloat(midX + REACH, -limitX, limitX);
    const float loZ = ClampFloat(midZ - REACH, -limitZ, limitZ);
    const float hiZ = ClampFloat(midZ + REACH, -limitZ, limitZ);

    std::vector<BotAreaSpot> open;
    std::vector<float> room; // Distance to the player and to the spots taken before
    for (int i = 0; i < GRID; ++i)
    {
        for (int k = 0; k < GRID; ++k)
        {
            BotAreaSpot spot;
            spot.x = loX + (hiX - loX) * (float)i / (float)(GRID - 1);
            spot.z = loZ + (hiZ - loZ) * (float)k / (float)(GRID - 1);
            open.push_back(spot);
            room.push_back(FlatDistance(spot.x, spot.z, playerX, playerZ));
        }
    }

    std::vector<BotAreaSpot> spread;
    while (!open.empty())
    {
        const size_t best = (size_t)(std::max_element(room.begin(), room.end()) - room.begin());
        const BotAreaSpot taken = open[best];
        spread.push_back(taken);
        open.erase(open.begin() + best);
        room.erase(room.begin() + best);
        for (size_t i = 0; i < open.size(); ++i)
            room[i] = (std::min)(room[i], FlatDistance(open[i].x, open[i].z, taken.x, taken.z));
    }

    // Every slot has its own series, so a bot whose first spot is unusable does not take another's
    const int own = ((slot % SLOTS) + SLOTS) % SLOTS;
    std::vector<BotAreaSpot> out, rest;
    for (int i = 0; i < (int)spread.size(); ++i)
        (i % SLOTS == own ? out : rest).push_back(spread[i]);
    // Too few usable spots for everybody: start at different places, so the bots do not all share one
    if (!rest.empty())
        std::rotate(rest.begin(), rest.begin() + (own * rest.size() / SLOTS), rest.end());
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

BotAreaStep DecideAreaStep(const BotAreaContext& ctx) noexcept
{
    if (ctx.inside)
        return AREA_HOLD;
    if (ctx.placed >= 3)
        return AREA_GIVE_UP;
    float limitSec = 3.f + ctx.distance / 300.f;
    if (!ctx.linked)
        limitSec = 1.2f;
    else if (ctx.stuck)
        limitSec = 2.f;
    if (ctx.busy)
        limitSec += 2.5f;
    if (ctx.outsideSec >= limitSec)
        return AREA_PLACE;
    return ctx.linked ? AREA_WALK : AREA_WAIT;
}

std::map<std::string, std::wstring> ParseCalloutText(const std::string& utf8, size_t maxChars)
{
    std::map<std::string, std::wstring> out;
    size_t pos = (utf8.compare(0, 3, "\xEF\xBB\xBF") == 0) ? 3 : 0;
    while (pos < utf8.size())
    {
        size_t end = utf8.find('\n', pos);
        if (end == std::string::npos)
            end = utf8.size();
        const std::string line = TrimBlanks(utf8.substr(pos, end - pos));
        pos = end + 1;

        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = TrimBlanks(line.substr(0, eq));
        if (!key.empty())
            out[key] = DecodeUtf8(TrimBlanks(line.substr(eq + 1)), maxChars);
    }
    return out;
}

} // namespace BotStrategyUtil
} // namespace Modules
} // namespace Irine
