#pragma once

#include <cstdint>
#include <map>
#include <vector>

// Rules for stage mechanics that a bot party has to solve together. The stage triggers say what is
// expected; these functions only decide, the game objects are read in DnAIBotStageMechanic.cpp.

namespace Irine {
namespace Modules {

// What a trigger script means for the bots
enum BotStageScript : int
{
    STAGE_SCRIPT_OTHER = 0,
    STAGE_SCRIPT_VALUE_CHECK,    // DefineValueOperationInteger( variable, value, operator )
    STAGE_SCRIPT_VALUE_SET,      // DefineValueChangeInteger( variable, value )
    STAGE_SCRIPT_DELAY,          // Delay( ms )
    STAGE_SCRIPT_ONE_PER_AREA,   // Every living member stands alone in one of several areas
    STAGE_SCRIPT_WHOLE_PARTY,    // Every living member stands in one area
    STAGE_SCRIPT_MONSTER_INSIDE, // MonsterIsInsideArea( spawn area, area )
    STAGE_SCRIPT_PROP_DESTROYED,
    STAGE_SCRIPT_NO_DAMAGE,      // SetMosterNodamage( spawn area, on )
    STAGE_SCRIPT_ALL_DEAD,       // AllDieMonsterArea( spawn area )
    STAGE_SCRIPT_NOT_ALL_DEAD,   // NotAllDieMonsterArea( spawn area )
    STAGE_SCRIPT_REBIRTH,        // RebirthMonster( spawn area )
    STAGE_SCRIPT_PROGRESS,       // Warps, gates, spawns, cut scenes: the stage goes on, no help in a fight
};

// Condition on a stage variable. op: 0 ==, 1 !=, 2 >, 3 <, 4 >=, 5 <=
struct BotStageCheck
{
    int id    = -1;
    int value = 0;
    int op    = 0;
};

// One action of a running trigger: a delay, or an assignment when id >= 0
struct BotStageStep
{
    int   id       = -1;
    int   value    = 0;
    float delaySec = 0.f; // Time left
    bool  done     = false;
};

struct BotStagePlatform
{
    int   id = -1;
    float x  = 0.f;
    float z  = 0.f;
};

struct BotStageMember
{
    uint32_t uid    = 0;
    bool     bot    = false;
    float    x      = 0.f;
    float    z      = 0.f;
    int      inside = -1; // Platform this member stands on
    int      claim  = -1; // Platform this bot was sent to before
};

struct BotStageMoveContext
{
    bool  inside     = false;
    bool  linked     = true;  // The walk mesh leads to the spot
    bool  stuck      = false;
    bool  busy       = false; // In the air, down, staggered, in a skill or an attack
    int   placed     = 0;     // Times the bot was put on its spot without staying there
    float distance   = 0.f;
    float outsideSec = 0.f;
    float etaSec     = 0.f;   // Time until the stage checks the positions
};

enum BotStageMove : int
{
    STAGE_MOVE_HOLD = 0,
    STAGE_MOVE_WALK,
    STAGE_MOVE_WAIT,
    STAGE_MOVE_PLACE,
};

// Where to stand to knock a monster in a direction. Hits push it straight away from the attacker.
struct BotPushStance
{
    float x      = 0.f;
    float z      = 0.f;
    float angle  = 0.f;   // Degrees between the wanted direction and the one a hit would give now
    bool  mayHit = false;
    bool  around = false; // On the wrong side: this is a stop on the way around the monster
};

// A bot that is in the middle of something decides nothing until that ends
struct BotBusyContext
{
    float actionSec  = 0.f;   // In the same action, without leaving the place
    float busySec    = 0.f;   // In any action, without a break or leaving the place
    bool  selfLoop   = false; // The action follows itself: only an input, a landing or a timer ends it
    bool  timed      = false; // Channelled skill with a timer of its own
    bool  stance     = false; // Siege Stance and the like: many attacks from one place
    bool  fighting   = false;
    bool  controlled = false; // A state effect holds the bot
};

// Spawn areas named by one trigger
struct BotSpawnTrigger
{
    std::vector<int> dead;   // Condition: nobody of the area lives
    std::vector<int> alive;  // Condition: somebody of the area lives
    std::vector<int> group;  // Per entry of alive: -1 = always needed, else the "or" group it belongs to
    std::vector<int> reborn; // Action: spawns the area again
};

// A monster that comes back after its death while its helper groups live. One "or" group whose entries all
// live is enough for that, together with every entry that is always needed (group -1).
struct BotReviveRule
{
    int              boss = -1;
    std::vector<int> helpers;
    std::vector<int> group; // Per helper, see BotSpawnTrigger
    std::vector<int> refreshed; // Helper groups that come back together with it
};

struct BotHelperGroup
{
    int     area      = -1;
    int     alive     = 0;
    int     group     = -1; // See BotReviveRule
    int64_t hp        = 0;
    bool    refreshed = false;
};

namespace BotStageUtil
{
    BotStageScript ClassifyScript(const char* scriptPath) noexcept;

    bool IsCheckMet(int current, const BotStageCheck& check) noexcept;
    bool AreChecksMet(const std::vector<BotStageCheck>& checks, const std::map<int, int>& values);
    // Time until a running trigger makes all checks hold: 0 = it has just done so, -1 = it never does
    float SecondsUntilMet(const std::vector<BotStageCheck>& checks, const std::vector<BotStageStep>& steps, const std::map<int, int>& values);

    // Platform of every member, -1 = none. Players keep the one they stand on, and the one closest to a
    // player on the way stays free while others are left. Bots keep their platform between two calls.
    std::vector<int> AssignPlatforms(const std::vector<BotStagePlatform>& platforms, const std::vector<BotStageMember>& members);

    BotStageMove DecideMove(const BotStageMoveContext& ctx) noexcept;
    // True if nothing will end what the bot is doing, so that it would stand there for good
    bool IsStuckBusy(const BotBusyContext& ctx) noexcept;

    std::vector<BotReviveRule> FindReviveRules(const std::vector<BotSpawnTrigger>& triggers);
    // Helper group to kill first, -1 = the monster does not come back any more
    int PickHelperGroup(const std::vector<BotHelperGroup>& groups, int current) noexcept;

    // dirX/dirZ: unit vector the monster should move along. sideDeg spreads several bots on the arc behind it.
    BotPushStance ComputePushStance(float botX, float botZ, float monX, float monZ, float dirX, float dirZ, float standDist, float sideDeg) noexcept;
}

} // namespace Modules
} // namespace Irine
