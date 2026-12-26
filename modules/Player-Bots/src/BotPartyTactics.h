// =============================================================================
// IrineCore - modules/Player-Bots/src/BotPartyTactics.h
// Pure decision helpers for dungeon and Nest party bots. No engine types, so the
// test suite can cover them. Random rolls are passed in as 0..1 values.
// =============================================================================
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Irine {
namespace Modules {

enum BotPersonality : int
{
    BOT_STEADY     = 0,
    BOT_AGGRESSIVE = 1,
    BOT_PROTECTIVE = 2,
};

struct BotPersonalityTuning
{
    float rangeScale = 1.f;  // Preferred distance to the target
    float delayScale = 1.f;  // Pause between attacks
    int   peelBonus  = 0;    // Extra target score for foes attacking the player or a healer
};

// What a bot knows about one foe before deciding whether it may be attacked
struct BotPullContext
{
    bool isHumanTarget    = false; // The player hit it a moment ago
    bool isFightRunning   = false; // The player attacked, or a foe attacked the party
    bool isAggroOnParty   = false;
    bool isWounded        = false;
    bool isNearHumanTarget = false; // Same pack as the player's target
};

struct BotSplitContext
{
    bool isHumanTarget   = false;
    bool isAssistBot     = false; // The one bot that helps with the player's target
    bool isAggroOnHuman  = false;
    bool isAggroOnHealer = false;
    bool isNearHuman     = false;
    bool isTank          = false;
    int  otherBotsOnFoe  = 0;
};

struct BotUltimateContext
{
    bool     hasLastUltimate = false;
    uint32_t lastUltimateMs  = 0;
    bool     hasFightStart   = false;
    uint32_t fightStartMs    = 0;
};

// One bot while a player waits in a stage portal
struct BotGateContext
{
    bool  playerWaiting  = false; // The server accepted a living player into the portal
    bool  playerNear     = false; // Next to or inside the portal, but not accepted by the server
    bool  playerInBox    = false; // Stands inside, but not accepted by the server
    bool  gateOpen       = false;
    bool  stageRequested = false; // The party is ready and the next stage is being requested
    bool  cancelled      = false; // A player declined the prompt and has not left the portal yet
    bool  fightRunning   = false; // Foes near the waiting player attack the party
    bool  botReady       = false; // As stored by the server, not as the bot remembers it
    bool  botInside      = false;
    bool  walkable       = true;  // The walk mesh reaches into the portal
    bool  stuck          = false;
    bool  inAir          = false;
    bool  isDown         = false;
    bool  staggered      = false;
    bool  acting         = false; // Skill or attack animation
    bool  refused        = false; // The server refused the last ready request
    bool  floorKnown     = false; // A player stood in the portal, so the height of its platform is known
    float waitSec        = 0.f;   // For a near player: time spent near
    float distance       = 0.f;
};

enum BotGateStep : int
{
    GATE_IDLE = 0,   // Nobody waits in an open portal
    GATE_HOLD,       // Ready already, or not allowed to get ready now
    GATE_WALK,
    GATE_MARK_READY,
    GATE_TELEPORT,
};

// A spot the player stood on
struct BotTrailPoint
{
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    bool  jumped = false; // Reached from the point before by a jump, a fall or a teleport, not on foot
    float badSec = 0.f;   // A bot fell from here; not used again until this has run out
};

// One bot while the player may be somewhere it cannot walk to
struct BotFollowContext
{
    bool  linked        = true;  // The walk mesh connects the bot with the last spot the player stood on
    bool  stuck         = false; // Wants to walk, but has not moved for a while
    bool  onTrail       = false; // Stands on the player's own route
    bool  approachable  = false; // Can walk to an earlier spot of that route
    bool  spotKnown     = false; // A solid spot of that route is free
    bool  inTrap        = false;
    bool  busy          = false; // In the air, down, staggered, in a skill or an attack
    bool  fighting      = false; // Has a target
    bool  foeInReach    = false;
    float heightGap     = 0.f;
    float distance      = 0.f;
    float blockedSec    = 0.f;
};

enum BotFollowStep : int
{
    FOLLOW_NORMAL = 0, // Reachable, the usual movement applies
    FOLLOW_WAIT,       // Cut off, but not to be moved yet
    FOLLOW_TRAIL,      // Walk and jump along the player's route
    FOLLOW_PLACE,
};

// One bot while the player stands in a trigger area that needs the whole party
struct BotAreaContext
{
    bool  inside    = false;
    bool  linked    = true;  // The walk mesh leads to the bot's spot
    bool  stuck     = false;
    bool  busy      = false; // In the air, down, staggered, in a skill or an attack
    int   placed    = 0;     // Times the bot was put on its spot without staying there
    float distance  = 0.f;
    float outsideSec = 0.f;
};

enum BotAreaStep : int
{
    AREA_HOLD = 0,
    AREA_WALK,
    AREA_WAIT,    // Cannot walk there, but not to be moved yet
    AREA_PLACE,
    AREA_GIVE_UP,
};

struct BotAreaSpot
{
    float x = 0.f;
    float z = 0.f;
};

struct BotRangeLearnState
{
    float learnedMax        = 0.f;
    float verifiedHitMax    = 0.f;
    int   consecutiveWhiffs = 0;
};

namespace BotStrategyUtil
{
    // Percent of its computed damage that each bot deals. partyLimitPercent caps all bots together,
    // measured in shares of one bot: 150 = one and a half bots, 0 = no cap. A rescue lifts the cap.
    float ComputeSharedBotDamagePercent(int perBotPercent, int partyLimitPercent, int botCount, bool rescue) noexcept;

    // One ultimate per interval for the whole bot party, and none right after a fight starts
    bool IsUltimateAllowed(const BotUltimateContext& ctx, uint32_t nowMs, uint32_t intervalMs, uint32_t openerMs) noexcept;
    bool IsFightOpener(const BotUltimateContext& ctx, uint32_t nowMs, uint32_t openerMs) noexcept;

    bool MayEngageFoe(const BotPullContext& ctx) noexcept;

    // Index of the bot that assists the player on this target; stable while the target stays the same
    int PickAssistIndex(uint32_t targetUID, int candidateCount) noexcept;
    // Added to the normal target score in trash fights
    int ComputeTrashSplitScore(const BotSplitContext& ctx) noexcept;

    bool IsHumanInTrouble(float hpRatio, bool isDown, int attackersNearby, int hpPercentThreshold, int surroundCount) noexcept;

    // An alerted bot (foe chains one attack into the next) needs half the time
    int  ComputeReactionMs(int minMs, int maxMs, float roll01, bool alreadyAlert) noexcept;
    bool ShouldTumble(bool isEliteOrBoss, bool isWipeOrStomp, float threatDamageRatio, bool selfCritical, bool trashFootworkOnly) noexcept;

    // False for idle, movement and hit-reaction animations. Names such as Attack_Down_Left stay attacks.
    bool IsFoeCombatAction(const char* actionName) noexcept;

    bool UpdateRetreat(bool retreating, float hpRatio, int enterPercent, bool isTank) noexcept;
    // Lower value = healed first. A player below 60% always comes before bots, which cannot die.
    float ComputeHealOrder(float hpRatio, bool isBot, bool botImmortal) noexcept;

    // Returns true when the range was reduced. Whiffs on a target that moved away must not be reported.
    bool LearnSkillRange(BotRangeLearnState& state, float castDist, float staticMax, bool hit) noexcept;

    BotGateStep DecideGateStep(const BotGateContext& ctx) noexcept;
    // A portal the bots cannot walk into: go inside ahead of a player who stays next to it, as the
    // bots do on foot at other portals. The stage still starts only when the player enters.
    bool ShouldEnterGateAhead(const BotGateContext& ctx) noexcept;
    // Time a player has waited. Stepping out of the portal for a moment does not start it over.
    float StepGateWait(float waitSec, bool playerWaiting, float deltaSec) noexcept;
    // Log text: why the bot is not ready
    const char* DescribeGateWait(const BotGateContext& ctx) noexcept;

    // Records where the player stood. airborne: the player was in the air since the last call.
    void RecordTrail(std::vector<BotTrailPoint>& trail, float x, float y, float z, bool airborne, float minStep, size_t maxPoints);
    // Latest point the bot stands at, or -1
    int FindTrailPoint(const std::vector<BotTrailPoint>& trail, float x, float y, float z) noexcept;
    // Points where a bot may be placed, best first: close to the player, on the player's level, and a
    // different one for each slot. The spot the player stands on comes last.
    std::vector<int> OrderTrailSpots(const std::vector<BotTrailPoint>& trail, float playerX, float playerY, float playerZ, int slot);

    bool IsFollowBlocked(const BotFollowContext& ctx) noexcept;
    BotFollowStep DecideFollowStep(const BotFollowContext& ctx) noexcept;
    // Log text: why the bot cannot follow
    const char* DescribeFollowGap(const BotFollowContext& ctx) noexcept;
    // Distance in cm covered by a jump that lands "rise" cm higher, or -1 if it does not get that high.
    // Speeds in m/s, gravity in m/s2 (positive), moveSpeed in cm/s.
    float ComputeJumpReach(float jumpSpeed, float gravity, float moveSpeed, float rise) noexcept;

    // Trigger condition scripts that hold only while every party member is inside one area. The script
    // ending in "Areal_1" means the opposite, and others count members in several areas.
    bool IsWholePartyAreaScript(const char* scriptPath) noexcept;
    // Scripts that hold as soon as one member is inside the area
    bool IsAnyMemberAreaScript(const char* scriptPath) noexcept;
    // Spots around the player inside a rectangle, best first for this slot. Coordinates are measured
    // from the centre along the sides. Slots 0-7 share no spot while the area has room for it.
    std::vector<BotAreaSpot> OrderAreaSpots(float halfWidth, float halfDepth, float playerX, float playerZ, int slot);
    // How far from the sides a bot should stand
    float ComputeAreaMargin(float halfSize) noexcept;
    BotAreaStep DecideAreaStep(const BotAreaContext& ctx) noexcept;

    // Bots of one party get different personalities
    BotPersonality PickPersonality(uint32_t seed, int slotIndex) noexcept;
    BotPersonalityTuning GetPersonalityTuning(BotPersonality personality, bool enabled) noexcept;

    // Reads "Key = text" lines from UTF-8 bytes. '#' and ';' start a comment line.
    std::map<std::string, std::wstring> ParseCalloutText(const std::string& utf8, size_t maxChars);
}

} // namespace Modules
} // namespace Irine
