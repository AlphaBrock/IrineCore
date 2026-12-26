// =============================================================================
// IrineCore - modules/Player-Bots/src/BotClassRotation.h
// Tells what a skill does from its skill table effects. No engine types, so the
// test suite can cover it.
// =============================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace Irine {
namespace Modules {

// Same values as CDnSkill::TargetTypeEnum
enum BotSkillTarget : int
{
    BOT_TARGET_SELF   = 0,
    BOT_TARGET_ENEMY  = 1,
    BOT_TARGET_FRIEND = 2,
    BOT_TARGET_PARTY  = 3,
    BOT_TARGET_ALL    = 4,
};

// Same values as CDnSkill::StateEffectApplyType
enum BotEffectApply : int
{
    BOT_APPLY_SELF   = 0,
    BOT_APPLY_TARGET = 1,
    BOT_APPLY_ALL    = 2,
    BOT_APPLY_ENEMY  = 3,
    BOT_APPLY_FRIEND = 4,
};

enum BotSkillTag : uint32_t
{
    SKILL_TAG_NONE            = 0,
    SKILL_TAG_DAMAGE          = 1u << 0,
    SKILL_TAG_DAMAGE_TAKEN_UP = 1u << 1, // The foe takes more damage from everybody
    SKILL_TAG_RESIST_DOWN     = 1u << 2,
    SKILL_TAG_ATTACK_DOWN     = 1u << 3,
    SKILL_TAG_AILMENT         = 1u << 4, // Freeze, burn, shock, poison, contagion, frostbite, curse
    SKILL_TAG_CONTROL         = 1u << 5, // The foe cannot act, cannot move or is slowed
    SKILL_TAG_TAUNT           = 1u << 6, // Taunts or adds threat
    SKILL_TAG_HEAL            = 1u << 7,
    SKILL_TAG_CURE            = 1u << 8,
    SKILL_TAG_EMERGENCY       = 1u << 9, // Kept for a player who is about to die

    SKILL_TAG_DEBUFF = SKILL_TAG_DAMAGE_TAKEN_UP | SKILL_TAG_RESIST_DOWN | SKILL_TAG_ATTACK_DOWN | SKILL_TAG_AILMENT,
};

struct BotSkillEffect
{
    int   blow  = 0;               // STATE_BLOW index
    int   apply = BOT_APPLY_SELF;
    float value = 0.f;             // First number of the effect value
};

// Relics work through the monster they summon, so their own effects say nothing about their purpose
struct BotRelicInfo
{
    int      skillID = 0;
    uint32_t tags    = SKILL_TAG_NONE;
    float    offset  = 0.f; // Where the relic lands in front of the caster
    float    reach   = 0.f; // How far from the relic an ally is still helped, 0 = not for allies
};

namespace BotStrategyUtil
{
    uint32_t ClassifySkillEffect(int skillTarget, const BotSkillEffect& effect) noexcept;
    uint32_t ClassifySkill(int skillID, int skillTarget, int addThreat, const std::vector<BotSkillEffect>& effects) noexcept;

    // nullptr for every other skill
    const BotRelicInfo* FindRelic(int skillID) noexcept;
    bool RelicReachesAlly(const BotRelicInfo& relic, float allyDistance) noexcept;

    // allyMayDie: a player, or a bot while bots are mortal. Between fights the normal heal is enough.
    bool MayUseEmergencyHeal(float hpRatio, float criticalRatio, bool allyMayDie, bool inFight) noexcept;
}

} // namespace Modules
} // namespace Irine
