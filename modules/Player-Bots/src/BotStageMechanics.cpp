#include "BotStageMechanics.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>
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

static bool HasArea(const std::vector<int>& areas, int id) noexcept
{
    return std::find(areas.begin(), areas.end(), id) != areas.end();
}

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
    if (!std::strcmp(name, "alldiemonsterarea.lua"))                  return STAGE_SCRIPT_ALL_DEAD;
    if (!std::strcmp(name, "notalldiemonsterarea.lua"))               return STAGE_SCRIPT_NOT_ALL_DEAD;
    if (!std::strcmp(name, "rebirthmonster.lua"))                     return STAGE_SCRIPT_REBIRTH;
    if (!std::strcmp(name, "lastaimprop.lua"))                        return STAGE_SCRIPT_PROP_CLICKED;
    if (!std::strcmp(name, "definevalueaddinteger.lua"))              return STAGE_SCRIPT_VALUE_ADD;
    if (!std::strcmp(name, "endcountdown.lua"))                       return STAGE_SCRIPT_END_COUNTDOWN;
    if (std::strstr(name, "partycountinarea"))                        return STAGE_SCRIPT_ONE_PER_AREA;

    static const char* const kProgress[] = {
        "warp", "gate", "generation", "playcutscene", "destroyallmonster", "stageclear", "arrowby",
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

std::vector<BotReviveRule> FindReviveRules(const std::vector<BotSpawnTrigger>& triggers)
{
    // One trigger notices the death, another one spawns the monster again a few seconds later
    std::vector<BotReviveRule> rules;
    for (size_t t = 0; t < triggers.size(); ++t)
    {
        const BotSpawnTrigger& spawn = triggers[t];
        for (size_t r = 0; r < spawn.reborn.size(); ++r)
        {
            const int boss = spawn.reborn[r];
            bool known = HasArea(spawn.alive, boss);
            for (size_t k = 0; k < rules.size() && !known; ++k)
                known = rules[k].boss == boss;
            for (size_t d = 0; d < triggers.size() && !known; ++d)
            {
                if (!HasArea(triggers[d].dead, boss))
                    continue;
                BotReviveRule rule;
                rule.boss = boss;
                for (size_t h = 0; h < spawn.alive.size(); ++h)
                {
                    if (!HasArea(triggers[d].alive, spawn.alive[h]))
                        continue;
                    rule.helpers.push_back(spawn.alive[h]);
                    rule.group.push_back(h < spawn.group.size() ? spawn.group[h] : -1);
                    if (HasArea(spawn.reborn, spawn.alive[h]))
                        rule.refreshed.push_back(spawn.alive[h]);
                }
                if (rule.helpers.empty())
                    continue;
                rules.push_back(rule);
                known = true;
            }
        }
    }
    return rules;
}

static bool IsOrGroupAlive(const std::vector<BotHelperGroup>& groups, int id) noexcept
{
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (groups[i].group == id && groups[i].alive <= 0)
            return false;
    }
    return true;
}

int PickHelperGroup(const std::vector<BotHelperGroup>& groups, int current) noexcept
{
    bool anyOr = false;
    bool orHolds = false;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (groups[i].group < 0)
        {
            if (groups[i].alive <= 0)
                return -1;
            continue;
        }
        anyOr = true;
        orHolds = orHolds || IsOrGroupAlive(groups, groups[i].group);
    }
    if (anyOr && !orHolds)
        return -1;

    const BotHelperGroup* best = nullptr;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        const BotHelperGroup& group = groups[i];
        if (group.group >= 0 && !IsOrGroupAlive(groups, group.group))
            continue;
        if (!best || group.refreshed != best->refreshed)
        {
            if (!best || !group.refreshed)
                best = &group;
        }
        else if (best->area != current && (group.area == current || group.hp < best->hp))
            best = &group;
    }
    return best ? best->area : -1;
}

static bool SetsValue(const BotRuleTrigger& trigger, int id, int value) noexcept
{
    for (size_t i = 0; i < trigger.sets.size(); ++i)
    {
        if (trigger.sets[i].id == id && trigger.sets[i].value == value)
            return true;
    }
    return false;
}

std::vector<BotSwitchRule> FindSwitchRules(const std::vector<BotRuleTrigger>& triggers)
{
    std::vector<BotSwitchRule> rules;
    for (size_t t = 0; t < triggers.size(); ++t)
    {
        const BotRuleTrigger& success = triggers[t];
        if (success.prop >= 0 || success.other || !success.endCountdown || !success.dead.empty())
            continue;
        BotSwitchRule rule;
        rule.trigger = static_cast<int>(t);
        std::set<int> props;
        size_t switches = 0;
        for (size_t k = 0; k < success.checks.size(); ++k)
        {
            // Every prop has a variable of its own here. One that several props set tells of a wrong
            // click, or is a counter where any of them will do.
            const BotStageCheck& check = success.checks[k];
            std::vector<BotSwitchClick> clicks;
            std::set<int> setters;
            bool added = false;
            for (size_t c = 0; c < triggers.size(); ++c)
            {
                const BotRuleTrigger& click = triggers[c];
                if (click.prop < 0 || click.other || !click.dead.empty() || click.checks.empty())
                    continue;
                added = added || HasArea(click.adds, check.id);
                if (check.op != 0 || !SetsValue(click, check.id, check.value))
                    continue;
                BotSwitchClick entry;
                entry.prop = click.prop;
                entry.done = check;
                entry.checks = click.checks;
                clicks.push_back(entry);
                setters.insert(click.prop);
            }
            if (setters.empty())
            {
                if (!added)
                    rule.gate.push_back(check);
                continue;
            }
            if (setters.size() != 1 || !props.insert(*setters.begin()).second)
                continue;
            ++switches;
            rule.clicks.insert(rule.clicks.end(), clicks.begin(), clicks.end());
        }
        if (switches >= 2 && !rule.gate.empty())
            rules.push_back(rule);
    }
    return rules;
}

std::vector<int> AssignSwitches(const std::vector<BotSwitchSpot>& spots, const std::vector<BotStageMember>& members)
{
    std::vector<int> out(members.size(), -1);
    std::vector<bool> taken(spots.size(), false);
    for (size_t m = 0; m < members.size(); ++m)
    {
        for (size_t i = 0; members[m].bot && i < spots.size(); ++i)
        {
            if (!taken[i] && spots[i].prop == members[m].claim)
            {
                taken[i] = true;
                out[m] = spots[i].prop;
                break;
            }
        }
    }
    // Props that can be used now come first: with few bots the others wait for their turn
    for (int pass = 0; pass < 2; ++pass)
    {
        for (;;)
        {
            int bestMember = -1, best = -1;
            for (size_t m = 0; m < members.size(); ++m)
            {
                if (!members[m].bot || out[m] != -1)
                    continue;
                for (size_t i = 0; i < spots.size(); ++i)
                {
                    if (taken[i] || (pass == 0 && !spots[i].ready))
                        continue;
                    const bool first = bestMember < 0;
                    const float dist = FlatDist(members[m].x, members[m].z, spots[i].x, spots[i].z);
                    if (first || members[m].rank < members[bestMember].rank ||
                        (members[m].rank == members[bestMember].rank &&
                         dist < FlatDist(members[bestMember].x, members[bestMember].z, spots[best].x, spots[best].z)))
                    {
                        bestMember = static_cast<int>(m);
                        best = static_cast<int>(i);
                    }
                }
            }
            if (bestMember < 0)
                break;
            taken[best] = true;
            out[bestMember] = spots[best].prop;
        }
    }
    return out;
}

std::vector<BotTogetherRule> FindTogetherRules(const std::vector<BotRuleTrigger>& triggers)
{
    // One trigger per monster notes its death in a variable
    std::vector<BotTogetherMember> flags;
    for (size_t t = 0; t < triggers.size(); ++t)
    {
        const BotRuleTrigger& trigger = triggers[t];
        if (trigger.dead.size() != 1 || !trigger.reborn.empty() || trigger.other || trigger.prop >= 0)
            continue;
        for (size_t s = 0; s < trigger.sets.size(); ++s)
        {
            if (trigger.sets[s].value == 0)
                continue;
            size_t k = 0;
            while (k < flags.size() && (flags[k].id != trigger.sets[s].id || flags[k].value != trigger.sets[s].value))
                ++k;
            if (k == flags.size())
            {
                flags.push_back(BotTogetherMember());
                flags[k].id = trigger.sets[s].id;
                flags[k].value = trigger.sets[s].value;
            }
            if (!HasArea(flags[k].areas, trigger.dead[0]))
                flags[k].areas.push_back(trigger.dead[0]);
        }
    }

    // Another one brings the dead ones back while others of the group still live
    std::vector<std::set<size_t> > groups;
    for (size_t t = 0; !flags.empty() && t < triggers.size(); ++t)
    {
        const BotRuleTrigger& trigger = triggers[t];
        if (trigger.reborn.empty() || trigger.other || !trigger.dead.empty() || trigger.prop >= 0)
            continue;
        std::set<size_t> group;
        bool returns = false, lives = false;
        for (size_t c = 0; c < trigger.checks.size(); ++c)
        {
            const BotStageCheck& check = trigger.checks[c];
            for (size_t k = 0; check.op == 0 && k < flags.size(); ++k)
            {
                if (flags[k].id != check.id)
                    continue;
                if (check.value == 0)
                {
                    lives = true;
                    group.insert(k);
                }
                else if (check.value == flags[k].value && SetsValue(trigger, check.id, 0))
                {
                    for (size_t r = 0; r < trigger.reborn.size(); ++r)
                    {
                        if (HasArea(flags[k].areas, trigger.reborn[r]))
                        {
                            returns = true;
                            group.insert(k);
                        }
                    }
                }
            }
        }
        if (!returns || !lives)
            continue;
        for (size_t g = 0; g < groups.size();)
        {
            bool shared = false;
            for (std::set<size_t>::const_iterator it = group.begin(); it != group.end() && !shared; ++it)
                shared = groups[g].count(*it) > 0;
            if (shared)
            {
                group.insert(groups[g].begin(), groups[g].end());
                groups.erase(groups.begin() + g);
            }
            else
                ++g;
        }
        groups.push_back(group);
    }

    std::vector<BotTogetherRule> rules;
    for (size_t g = 0; g < groups.size(); ++g)
    {
        BotTogetherRule rule;
        for (std::set<size_t>::const_iterator it = groups[g].begin(); it != groups[g].end(); ++it)
            rule.push_back(flags[*it]);
        if (rule.size() >= 2)
            rules.push_back(rule);
    }
    return rules;
}

std::vector<bool> PickSpared(const std::vector<float>& hpRatios)
{
    const float kLow = 0.15f;
    const float kStep = 0.03f;
    const float kFinish = 0.04f; // Everybody is this low: finish them
    float highest = 0.f;
    for (size_t i = 0; i < hpRatios.size(); ++i)
        highest = (std::max)(highest, hpRatios[i]);
    std::vector<bool> spared(hpRatios.size(), false);
    for (size_t i = 0; i < hpRatios.size(); ++i)
        spared[i] = highest > kFinish && hpRatios[i] < kLow && highest - hpRatios[i] > kStep;
    return spared;
}

int PickShieldFocus(const std::vector<BotShieldMonster>& monsters) noexcept
{
    const float kIntact = 0.99f;
    int best = -1;
    for (size_t i = 0; i < monsters.size(); ++i)
    {
        if (best < 0)
        {
            best = static_cast<int>(i);
            continue;
        }
        const BotShieldMonster& a = monsters[i];
        const BotShieldMonster& b = monsters[best];
        const bool hurtA = a.hpRatio < kIntact;
        const bool hurtB = b.hpRatio < kIntact;
        bool better = false;
        if (hurtA != hurtB)
            better = hurtA; // It protects nobody any more
        else if (hurtA)
            better = a.hpRatio < b.hpRatio;
        else if (a.wanted != b.wanted)
            better = a.wanted;
        else if (a.current != b.current)
            better = a.current;
        else
            better = a.distance < b.distance;
        if (better)
            best = static_cast<int>(i);
    }
    return best;
}

std::vector<int> ParseSkillList(const char* text)
{
    std::vector<int> out;
    while (text && *text)
    {
        const int id = std::atoi(text);
        if (id > 0)
            out.push_back(id);
        text = std::strchr(text, ';');
        if (text)
            ++text;
    }
    return out;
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
