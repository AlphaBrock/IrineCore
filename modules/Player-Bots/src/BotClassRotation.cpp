// =============================================================================
// IrineCore - modules/Player-Bots/src/BotClassRotation.cpp
// =============================================================================
#include "BotClassRotation.h"

#include <cmath>

namespace Irine {
namespace Modules {
namespace BotStrategyUtil {

namespace
{
    // Offsets come from the summon signals of the cleric actions, reaches from the relic AI scripts
    const BotRelicInfo kRelics[] = {
        { 3403, SKILL_TAG_HEAL,                      200.f, 800.f }, // Relic of Heal
        { 3409, SKILL_TAG_DAMAGE,                    400.f, 0.f },   // Relic of Lightning
        { 3412, SKILL_TAG_HEAL | SKILL_TAG_EMERGENCY, 850.f, 800.f }, // Relic of Miracle
        { 3422, SKILL_TAG_CURE,                      200.f, 750.f }, // Relic of Cure
        { 3423, SKILL_TAG_CONTROL,                   400.f, 0.f },   // Relic of Hold
    };

    // Party skills reach allies through APPLY_TARGET too, so the skill's own target decides
    bool HitsFoe(int skillTarget, int apply) noexcept
    {
        if (skillTarget == BOT_TARGET_PARTY || skillTarget == BOT_TARGET_FRIEND)
            return false;
        return apply == BOT_APPLY_TARGET || apply == BOT_APPLY_ALL || apply == BOT_APPLY_ENEMY;
    }
}

uint32_t ClassifySkillEffect(int skillTarget, const BotSkillEffect& effect) noexcept
{
    const float value = effect.value;

    // Same rule for heals as before: an attack that heals on the side (blow 140) stays an attack
    if (skillTarget != BOT_TARGET_ENEMY)
    {
        switch (effect.blow)
        {
        case 11: case 12: case 15: case 16:
            return SKILL_TAG_HEAL;
        case 69:
            return SKILL_TAG_CURE;
        default:
            break;
        }
    }

    if (effect.blow == 66) // Threat change, stored on the caster
        return SKILL_TAG_TAUNT;

    if (effect.apply == BOT_APPLY_SELF)
    {
        const bool isAttackPower = effect.blow == 1 || effect.blow == 2 || effect.blow == 28 || effect.blow == 29;
        return (isAttackPower && value > 0.f) ? SKILL_TAG_DAMAGE : SKILL_TAG_NONE;
    }
    if (!HitsFoe(skillTarget, effect.apply))
        return SKILL_TAG_NONE;

    switch (effect.blow)
    {
    case 1: case 2: case 28: case 29:
        return value < 0.f ? SKILL_TAG_ATTACK_DOWN : SKILL_TAG_NONE;
    case 36: case 37: case 38: case 39:
        return value < 0.f ? SKILL_TAG_RESIST_DOWN : SKILL_TAG_NONE;
    case 134: case 135: // Factor of the damage taken: 1.37 = +37%
        return value > 1.f ? SKILL_TAG_DAMAGE_TAKEN_UP : SKILL_TAG_NONE;
    case 41:            // The first number is the chance; an upgrade may have to raise it above 0
        return value > 0.f ? (SKILL_TAG_AILMENT | SKILL_TAG_CONTROL) : SKILL_TAG_NONE;
    case 42: case 43: case 44: case 136: case 244:
        return value > 0.f ? SKILL_TAG_AILMENT : SKILL_TAG_NONE;
    case 144:           // Frostbite also lowers ice resistance
        return value != 0.f ? SKILL_TAG_AILMENT : SKILL_TAG_NONE;
    case 25: case 76:
        return value < 0.f ? SKILL_TAG_CONTROL : SKILL_TAG_NONE;
    case 45: case 63: case 70: case 71: case 86: case 146:
        return SKILL_TAG_CONTROL;
    case 132:
        return SKILL_TAG_TAUNT;
    default:
        return SKILL_TAG_NONE;
    }
}

uint32_t ClassifySkill(int skillID, int skillTarget, int addThreat, const std::vector<BotSkillEffect>& effects) noexcept
{
    uint32_t tags = addThreat > 0 ? SKILL_TAG_TAUNT : SKILL_TAG_NONE;
    if (const BotRelicInfo* relic = FindRelic(skillID))
        tags |= relic->tags;
    for (const BotSkillEffect& effect : effects)
        tags |= ClassifySkillEffect(skillTarget, effect);
    return tags;
}

const BotRelicInfo* FindRelic(int skillID) noexcept
{
    for (const BotRelicInfo& relic : kRelics)
    {
        if (relic.skillID == skillID)
            return &relic;
    }
    return nullptr;
}

bool RelicReachesAlly(const BotRelicInfo& relic, float allyDistance) noexcept
{
    const float kMargin = 50.f; // The ally keeps moving during the cast
    return relic.reach > 0.f && std::fabs(allyDistance - relic.offset) <= relic.reach - kMargin;
}

bool MayUseEmergencyHeal(float hpRatio, float criticalRatio, bool allyMayDie, bool inFight) noexcept
{
    return inFight && allyMayDie && hpRatio < criticalRatio;
}

} // namespace BotStrategyUtil
} // namespace Modules
} // namespace Irine
