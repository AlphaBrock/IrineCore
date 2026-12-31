#include "BotStageMechanics.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>

namespace Irine {
namespace Modules {

namespace {

float FlatDist(float ax, float az, float bx, float bz) noexcept
{
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

int FindValue(const std::map<int, int>& values, int id)
{
    const std::map<int, int>::const_iterator it = values.find(id);
    return it == values.end() ? 0 : it->second;
}

bool IsCheckedVariable(const std::vector<BotStageCheck>& checks, int id) noexcept
{
    for (size_t i = 0; i < checks.size(); ++i)
    {
        if (checks[i].id == id)
            return true;
    }
    return false;
}

} // namespace

namespace BotStageUtil {

BotStageScript ClassifyScript(const char* scriptPath) noexcept
{
    if (!scriptPath)
        return STAGE_SCRIPT_OTHER;
    char name[96];
    size_t n = 0;
    for (const char* p = scriptPath; *p; ++p)
    {
        if (*p == '\\' || *p == '/')
            n = 0;
        else if (n + 1 < sizeof(name))
            name[n++] = (*p >= 'A' && *p <= 'Z') ? static_cast<char>(*p - 'A' + 'a') : *p;
    }
    name[n] = '\0';

    if (!std::strcmp(name, "definevalueoperationinteger.lua"))        return STAGE_SCRIPT_VALUE_CHECK;
    if (!std::strcmp(name, "definevaluechangeinteger.lua"))           return STAGE_SCRIPT_VALUE_SET;
    if (!std::strcmp(name, "delay.lua"))                              return STAGE_SCRIPT_DELAY;
    if (!std::strcmp(name, "allplayerisinsideareawithoutghost.lua"))  return STAGE_SCRIPT_WHOLE_PARTY;
    if (!std::strcmp(name, "monsterisinsidearea.lua"))                return STAGE_SCRIPT_MONSTER_INSIDE;
    if (!std::strcmp(name, "isprobdestroy.lua"))                      return STAGE_SCRIPT_PROP_DESTROYED;
    if (!std::strcmp(name, "setmosternodamage.lua"))                  return STAGE_SCRIPT_NO_DAMAGE;
    if (std::strstr(name, "partycountinarea"))                        return STAGE_SCRIPT_ONE_PER_AREA;

    static const char* const kProgress[] = {
        "warp", "gate", "rebirthmonster", "generation", "playcutscene", "destroyallmonster", "stageclear", "arrowby",
    };
    for (size_t i = 0; i < sizeof(kProgress) / sizeof(kProgress[0]); ++i)
    {
        if (std::strstr(name, kProgress[i]))
            return STAGE_SCRIPT_PROGRESS;
    }
    return STAGE_SCRIPT_OTHER;
}

bool IsCheckMet(int current, const BotStageCheck& check) noexcept
{
    switch (check.op)
    {
    case 0: return current == check.value;
    case 1: return current != check.value;
    case 2: return current > check.value;
    case 3: return current < check.value;
    case 4: return current >= check.value;
    case 5: return current <= check.value;
    }
    return false;
}

bool AreChecksMet(const std::vector<BotStageCheck>& checks, const std::map<int, int>& values)
{
    for (size_t i = 0; i < checks.size(); ++i)
    {
        if (!IsCheckMet(FindValue(values, checks[i].id), checks[i]))
            return false;
    }
    return true;
}

float SecondsUntilMet(const std::vector<BotStageCheck>& checks, const std::vector<BotStageStep>& steps, const std::map<int, int>& values)
{
    if (checks.empty())
        return -1.f;

    // Another trigger may have reset the variable already, so replay what this one has done
    std::map<int, int> replay = values;
    bool touched = false;
    for (size_t i = 0; i < steps.size(); ++i)
    {
        if (steps[i].done && steps[i].id >= 0 && IsCheckedVariable(checks, steps[i].id))
        {
            replay[steps[i].id] = steps[i].value;
            touched = true;
        }
    }
    if (touched && AreChecksMet(checks, replay))
        return 0.f;

    replay = values;
    float sec = 0.f;
    for (size_t i = 0; i < steps.size(); ++i)
    {
        if (steps[i].done)
            continue;
        sec += steps[i].delaySec;
        if (steps[i].id < 0)
            continue;
        replay[steps[i].id] = steps[i].value;
        if (IsCheckedVariable(checks, steps[i].id) && AreChecksMet(checks, replay))
            return sec;
    }
    return -1.f;
}

std::vector<int> AssignPlatforms(const std::vector<BotStagePlatform>& platforms, const std::vector<BotStageMember>& members)
{
    enum { FREE = 0, RESERVED, TAKEN };
    std::vector<int> state(platforms.size(), FREE);
    std::vector<int> out(members.size(), -1);

    auto indexOf = [&platforms](int id) {
        for (size_t i = 0; i < platforms.size(); ++i)
        {
            if (platforms[i].id == id)
                return static_cast<int>(i);
        }
        return -1;
    };

    for (size_t m = 0; m < members.size(); ++m)
    {
        const int at = indexOf(members[m].inside);
        if (members[m].bot || at < 0)
            continue;
        state[at] = TAKEN;
        out[m] = platforms[at].id;
    }
    for (size_t m = 0; m < members.size(); ++m)
    {
        const int at = indexOf(members[m].claim);
        if (!members[m].bot || at < 0 || state[at] != FREE)
            continue;
        state[at] = TAKEN;
        out[m] = platforms[at].id;
    }
    for (size_t m = 0; m < members.size(); ++m)
    {
        if (members[m].bot || out[m] != -1)
            continue;
        int best = -1;
        float bestDist = FLT_MAX;
        for (size_t i = 0; i < platforms.size(); ++i)
        {
            const float dist = FlatDist(members[m].x, members[m].z, platforms[i].x, platforms[i].z);
            if (state[i] == FREE && dist < bestDist)
            {
                best = static_cast<int>(i);
                bestDist = dist;
            }
        }
        if (best >= 0)
            state[best] = RESERVED;
    }

    // Shortest way first; the reserved ones only when nothing else is left
    for (int pass = FREE; pass <= RESERVED; ++pass)
    {
        for (;;)
        {
            int bestMember = -1, best = -1;
            float bestDist = FLT_MAX;
            for (size_t m = 0; m < members.size(); ++m)
            {
                if (!members[m].bot || out[m] != -1)
                    continue;
                for (size_t i = 0; i < platforms.size(); ++i)
                {
                    const float dist = FlatDist(members[m].x, members[m].z, platforms[i].x, platforms[i].z);
                    if (state[i] <= pass && dist < bestDist)
                    {
                        bestMember = static_cast<int>(m);
                        best = static_cast<int>(i);
                        bestDist = dist;
                    }
                }
            }
            if (bestMember < 0)
                break;
            state[best] = TAKEN;
            out[bestMember] = platforms[best].id;
        }
    }
    return out;
}

BotStageMove DecideMove(const BotStageMoveContext& ctx) noexcept
{
    if (ctx.inside)
        return STAGE_MOVE_HOLD;
    const bool urgent = ctx.etaSec <= 1.2f;
    if (ctx.busy)
        return (ctx.etaSec <= 0.6f && ctx.placed < 4) ? STAGE_MOVE_PLACE : STAGE_MOVE_WAIT;
    const bool retry = ctx.placed == 0 || ctx.outsideSec >= 0.4f;
    if (ctx.placed < 4 && retry &&
        (urgent || (!ctx.linked && ctx.outsideSec >= 0.8f) || (ctx.stuck && ctx.outsideSec >= 2.f)))
        return STAGE_MOVE_PLACE;
    return ctx.linked ? STAGE_MOVE_WALK : STAGE_MOVE_WAIT;
}

bool IsStuckBusy(const BotBusyContext& ctx) noexcept
{
    if (ctx.controlled)
        return false;
    if (ctx.selfLoop && !ctx.timed && !ctx.fighting && ctx.actionSec > 3.f)
        return true;
    // No skill action of any class lasts longer than 9 s, and a stance attacks more often than that
    if (!ctx.timed && ctx.actionSec > 10.f)
        return true;
    return ctx.busySec > 25.f && !(ctx.stance && ctx.fighting);
}

BotPushStance ComputePushStance(float botX, float botZ, float monX, float monZ, float dirX, float dirZ, float standDist, float sideDeg) noexcept
{
    const float kDegToRad = 3.14159265f / 180.f;
    BotPushStance out;
    const float relX = botX - monX;
    const float relZ = botZ - monZ;
    const float dist = std::sqrt(relX * relX + relZ * relZ);
    // On top of the monster: any direction could come out
    const float cosine = dist > 1.f ? (std::max)(-1.f, (std::min)(1.f, -(relX * dirX + relZ * dirZ) / dist)) : -1.f;
    out.angle = std::acos(cosine) / kDegToRad;
    out.mayHit = out.angle <= 35.f;

    if (out.angle > 80.f)
    {
        const float perpX = -dirZ;
        const float perpZ = dirX;
        const float side = (relX * perpX + relZ * perpZ) >= 0.f ? 1.f : -1.f;
        out.around = true;
        out.x = monX + perpX * side * (standDist + 80.f) - dirX * standDist * 0.5f;
        out.z = monZ + perpZ * side * (standDist + 80.f) - dirZ * standDist * 0.5f;
        return out;
    }
    const float c = std::cos(sideDeg * kDegToRad);
    const float s = std::sin(sideDeg * kDegToRad);
    out.x = monX - (dirX * c - dirZ * s) * standDist;
    out.z = monZ - (dirX * s + dirZ * c) * standDist;
    return out;
}

} // namespace BotStageUtil
} // namespace Modules
} // namespace Irine
