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

bool HealReachesAlly(int skillID, float allyDistance) noexcept
{
    const float kDefaultReach = 820.f;
    const float kHealReach    = 340.f; // The skill heals within 4 m, and the ally keeps moving during the cast
    if (allyDistance > (skillID == 3003 ? kHealReach : kDefaultReach))
        return false;
    const BotRelicInfo* relic = FindRelic(skillID);
    return !relic || RelicReachesAlly(*relic, allyDistance);
}

bool MayUseEmergencyHeal(float hpRatio, float criticalRatio, bool allyMayDie, bool inFight) noexcept
{
    return inFight && allyMayDie && hpRatio < criticalRatio;
}

namespace
{
    const int kGuardian = 41;
    const int kSaint    = 43;

    BotSkillAdvice Hold() noexcept { BotSkillAdvice a; a.hold = true; return a; }
    BotSkillAdvice Use(float bonus) noexcept { BotSkillAdvice a; a.bonus = bonus; return a; }
    BotSkillAdvice UseOrHold(bool use, float bonus) noexcept { return use ? Use(bonus) : Hold(); }

    // An attack ultimate that would put the life saver on cooldown: only while everybody is healthy,
    // and the fight is in its burst or about to end
    bool MaySpendLifeSaver(const BotRotationState& s, float healthy) noexcept
    {
        return s.allyHp >= healthy && s.myHp >= 0.60f && (s.burst || s.bossHp <= 0.20f);
    }

    BotSkillAdvice AdviseGuardian(int skillID, const BotRotationState& s) noexcept
    {
        const bool loose = s.foeHitsAlly || (s.foeIsBig && !s.foeHitsMe);
        switch (skillID)
        {
        case 3208: // Provoke. Spent on a small foe that attacks another bot, it is missing when the player needs it.
            return UseOrHold(loose, 160.f);
        case 3303: // Justice Crash, the second taunt
            return (s.foeHitsAlly && !s.tauntReady) ? Use(140.f) : BotSkillAdvice();
        case 3207: // Armor Break lasts 14 s and is ready every 10 s
            if (s.foeArmorBreakLeft >= 3.f)
                return Hold();
            return s.foeIsBig ? Use(100.f) : BotSkillAdvice();
        case 3302: // Guardian Force: shield for the party, costs 2 of 10 bubbles
            return UseOrHold(s.inFight && (s.allyHp < 0.70f || s.myHp < 0.50f || s.guardianBubbles >= 8), 80.f);
        case 3210: // Avatar: 20 s invincible
            return UseOrHold(s.inFight && s.myHp < 0.35f, 90.f);
        case 3214: // Iron Will: 75 % less damage taken
            return UseOrHold(s.inFight && s.myHp < 0.50f, 70.f);
        case 3221: // Stance of Faith: 33 s without attacking. It only pays off when the jump key is timed to block a hit.
            return Hold();
        case 3209: // Attack ultimate
            return (s.knowsAvatar && !MaySpendLifeSaver(s, 0.60f)) ? Hold() : BotSkillAdvice();
        default:
            return BotSkillAdvice();
        }
    }

    BotSkillAdvice AdviseSaint(int skillID, const BotRotationState& s) noexcept
    {
        switch (skillID)
        {
        case 3003: // Heal: at once, for a serious wound
            return UseOrHold(s.allyHp < 0.50f, 4.f);
        case 3403: // Relic of Heal: a bot that cannot die gets it only when nearly down
            return (s.allyHp < s.healThreshold || s.healHp < 0.35f) ? BotSkillAdvice() : Hold();
        case 3501: // Holy Shield: heals the party whenever it is hit
            return UseOrHold(s.inFight && s.foeIsBig, 60.f);
        case 3407: // Lightning storm prepares the detonation below
            return s.foeShockLeft < 2.f ? Use(60.f) : BotSkillAdvice();
        case 3408: // Detonates shocked foes. A foe that resists shock gets it as a plain attack.
            if (s.foeShockLeft >= 1.f)
                return Use(80.f);
            return s.shockReady ? Hold() : BotSkillAdvice();
        case 3503: // Every own relic bursts
            return UseOrHold(s.relicsAtFoe > 0, 50.f);
        case 3411: // Heaven's Judgment
            return (s.knowsMiracle && !MaySpendLifeSaver(s, 0.70f)) ? Hold() : BotSkillAdvice();
        default:
            return BotSkillAdvice();
        }
    }
}

bool HasClassRules(int jobID) noexcept
{
    return jobID == kGuardian || jobID == kSaint;
}

BotSkillAdvice AdviseSkill(int jobID, int skillID, const BotRotationState& state) noexcept
{
    switch (jobID)
    {
    case kGuardian: return AdviseGuardian(skillID, state);
    case kSaint:    return AdviseSaint(skillID, state);
    default:        return BotSkillAdvice();
    }
}

} // namespace BotStrategyUtil
} // namespace Modules
} // namespace Irine
