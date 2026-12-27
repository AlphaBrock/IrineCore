// =============================================================================
// IrineCore - tests/unit/TestBlowFixes.cpp
// Unit tests for Black Dragon Nest StateBlow fixes and extensions:
//   - BLOW_314 (CDnDecreaseSuperArmorBlow) param parsing & SA reduction math
//   - BLOW_305 (CDnFearBlow) 2-token and 6-token param parsing
//   - BLOW_302 (CDnDeliveryHPBlow) interval / EventAreaID / HP param parsing
//   - BLOW_319 (CDnDuplicateExplosionAndPassByDisconnectBlow) damage parsing & int32 clamp
//   - BLOW_302 / BLOW_305 / BLOW_308 / BLOW_314 / BLOW_319 / BLOW_326 enum invariants
// =============================================================================
#include "../../game/combat/DnBlowParamUtil.h"
#include "../../game/characters/DnBlowDef.h"

#include <cmath>
#include <cstdio>

namespace {

int g_blowTestFailures = 0;

void CheckBlowCond(bool cond, const char* msg)
{
    if (!cond) {
        std::fprintf(stderr, "  [FAIL] %s\n", msg);
        ++g_blowTestFailures;
    }
}

bool NearFloat(float a, float b, float eps = 1e-5f)
{
    return std::fabs(a - b) <= eps;
}

void TestBlow314ParsingAndMath()
{
    float ratio = -1.0f;
    float prob = -1.0f;

    // Official Black Dragon attacks (64 skills): "1;1" -> 100% SA break, 100% chance
    DnBlowParamUtil::ParseDecreaseSuperArmorParam("1;1", ratio, prob);
    CheckBlowCond(NearFloat(ratio, 1.0f), "BLOW_314 '1;1' ratio == 1.0");
    CheckBlowCond(NearFloat(prob, 1.0f), "BLOW_314 '1;1' prob == 1.0");
    CheckBlowCond(DnBlowParamUtil::CalcDecreaseSuperArmorExtraDamage(5000, ratio) == 5000,
        "BLOW_314 ratio 1.0 reduces full remaining SA (5000 -> 5000)");

    // Official pet skills (270231..270234): "1;0.1", "1;0.25"
    DnBlowParamUtil::ParseDecreaseSuperArmorParam("1;0.1", ratio, prob);
    CheckBlowCond(NearFloat(ratio, 1.0f), "BLOW_314 '1;0.1' ratio == 1.0");
    CheckBlowCond(NearFloat(prob, 0.1f), "BLOW_314 '1;0.1' prob == 0.1");

    DnBlowParamUtil::ParseDecreaseSuperArmorParam("0.5;25", ratio, prob);
    CheckBlowCond(NearFloat(ratio, 0.5f), "BLOW_314 '0.5;25' ratio == 0.5");
    CheckBlowCond(NearFloat(prob, 0.25f), "BLOW_314 '0.5;25' percent prob normalized to 0.25");
    CheckBlowCond(DnBlowParamUtil::CalcDecreaseSuperArmorExtraDamage(1000, ratio) == 500,
        "BLOW_314 ratio 0.5 reduces 50% of current SA (1000 -> 500)");

    // Legacy single-token format: defaults to prob 1.0
    DnBlowParamUtil::ParseDecreaseSuperArmorParam("0.3", ratio, prob);
    CheckBlowCond(NearFloat(ratio, 0.3f), "BLOW_314 single-token '0.3' ratio == 0.3");
    CheckBlowCond(NearFloat(prob, 1.0f), "BLOW_314 single-token '0.3' defaults prob == 1.0");

    // Empty / NULL (e.g., skill 34850 has empty value): safe no-op
    DnBlowParamUtil::ParseDecreaseSuperArmorParam("", ratio, prob);
    CheckBlowCond(NearFloat(ratio, 0.0f) && NearFloat(prob, 0.0f), "BLOW_314 empty string -> 0/0");
    DnBlowParamUtil::ParseDecreaseSuperArmorParam(NULL, ratio, prob);
    CheckBlowCond(NearFloat(ratio, 0.0f) && NearFloat(prob, 0.0f), "BLOW_314 NULL -> 0/0");
    CheckBlowCond(DnBlowParamUtil::CalcDecreaseSuperArmorExtraDamage(0, 1.0f) == 0,
        "BLOW_314 zero SA -> 0 extra damage");

    // Stacked / large Super Armor saturation (no signed 32-bit overflow, never shrinks base damage)
    CheckBlowCond(DnBlowParamUtil::ApplyDecreaseSuperArmorDamage(1000, 200, 0.5f) == 700,
        "BLOW_314 ApplyDecreaseSuperArmorDamage(1000, 200, 0.5) == 700");
    CheckBlowCond(DnBlowParamUtil::ApplyDecreaseSuperArmorDamage(1000, 200, 1.0f) == 1000,
        "BLOW_314 ApplyDecreaseSuperArmorDamage(1000, 200, 1.0) saturates at current SA 1000");
    CheckBlowCond(DnBlowParamUtil::ApplyDecreaseSuperArmorDamage(1000, 5000, 1.0f) == 5000,
        "BLOW_314 ApplyDecreaseSuperArmorDamage preserves larger base damage (5000)");
    CheckBlowCond(DnBlowParamUtil::ApplyDecreaseSuperArmorDamage(2000000000, 500000000, 2.0f) == 2000000000,
        "BLOW_314 stacked ratio on 2B SA saturates cleanly without int overflow");
}

void TestBlow305FearParsing()
{
    int probPct = -1;
    float reduceSec = -1.0f;

    // Official Black Dragon Fear (34733, 34854, 34855): "100;2000"
    DnBlowParamUtil::ParseFearBlowParam("100;2000", probPct, reduceSec);
    CheckBlowCond(probPct == 100, "BLOW_305 '100;2000' prob == 100");
    CheckBlowCond(NearFloat(reduceSec, 2.0f), "BLOW_305 '100;2000' reduceTime == 2.0s");

    // Extended 6-token Fear format (36616, 300344): "100;1000;1;8;1;10"
    DnBlowParamUtil::ParseFearBlowParam("100;1000;1;8;1;10", probPct, reduceSec);
    CheckBlowCond(probPct == 100, "BLOW_305 6-token prob == 100");
    CheckBlowCond(NearFloat(reduceSec, 1.0f), "BLOW_305 6-token reduceTime == 1.0s");

    // Partial probability and trailing semicolon
    DnBlowParamUtil::ParseFearBlowParam("45;1500;", probPct, reduceSec);
    CheckBlowCond(probPct == 45, "BLOW_305 '45;1500;' prob == 45");
    CheckBlowCond(NearFloat(reduceSec, 1.5f), "BLOW_305 '45;1500;' reduceTime == 1.5s");

    // Empty / NULL
    DnBlowParamUtil::ParseFearBlowParam("", probPct, reduceSec);
    CheckBlowCond(probPct == 0 && NearFloat(reduceSec, 0.0f), "BLOW_305 empty string -> 0/0");
    DnBlowParamUtil::ParseFearBlowParam(NULL, probPct, reduceSec);
    CheckBlowCond(probPct == 0 && NearFloat(reduceSec, 0.0f), "BLOW_305 NULL -> 0/0");
}

void TestBlow302DeliveryHPParsing()
{
    float intervalSec = 0.0f;
    int areaID = -1;
    int64_t deliveryHP = -1;

    // Cap 60 Gate 2 Valine HP delivery (skill 34749): "2000;655;1000000;"
    DnBlowParamUtil::ParseDeliveryHPParam("2000;655;1000000;", intervalSec, areaID, deliveryHP);
    CheckBlowCond(NearFloat(intervalSec, 2.0f), "BLOW_302 Cap 60 '2000;655;1000000;' interval == 2.0s");
    CheckBlowCond(areaID == 655, "BLOW_302 Cap 60 EventAreaID == 655 (Z2_Valine)");
    CheckBlowCond(deliveryHP == 1000000, "BLOW_302 Cap 60 deliveryHP == 1000000");

    // Official reference format: "2000;655;2000000;"
    DnBlowParamUtil::ParseDeliveryHPParam("2000;655;2000000;", intervalSec, areaID, deliveryHP);
    CheckBlowCond(NearFloat(intervalSec, 2.0f), "BLOW_302 official interval == 2.0s");
    CheckBlowCond(areaID == 655 && deliveryHP == 2000000, "BLOW_302 official area 655 / 2000000 HP");

    // Guard against tiny/zero interval or negative values
    DnBlowParamUtil::ParseDeliveryHPParam("0;-5;-100", intervalSec, areaID, deliveryHP);
    CheckBlowCond(NearFloat(intervalSec, 0.1f), "BLOW_302 interval clamped to >= 0.1s");
    CheckBlowCond(areaID == 0 && deliveryHP == 0, "BLOW_302 negative area/HP clamped to 0");

    // Empty / NULL
    DnBlowParamUtil::ParseDeliveryHPParam("", intervalSec, areaID, deliveryHP);
    CheckBlowCond(areaID == 0 && deliveryHP == 0, "BLOW_302 empty string -> 0 area / 0 HP");
    DnBlowParamUtil::ParseDeliveryHPParam(NULL, intervalSec, areaID, deliveryHP);
    CheckBlowCond(areaID == 0 && deliveryHP == 0, "BLOW_302 NULL -> 0 area / 0 HP");
}

void TestBlow319DuplicateExplosionParsing()
{
    // Cap 60 Gate 4 Ruin Frost-Flame (skill 34821): "2000000"
    int64_t dmg60 = DnBlowParamUtil::ParseDuplicateExplosionDamage("2000000");
    CheckBlowCond(dmg60 == 2000000, "BLOW_319 Cap 60 '2000000' parsed cleanly");
    CheckBlowCond(DnBlowParamUtil::ClampBlowDamageToInt32(dmg60) == 2000000, "BLOW_319 Cap 60 damage fits int32");

    // Official Cap 70 value: "2000000000"
    int64_t dmg70 = DnBlowParamUtil::ParseDuplicateExplosionDamage("2000000000");
    CheckBlowCond(dmg70 == 2000000000LL, "BLOW_319 official '2000000000' parsed cleanly");
    CheckBlowCond(DnBlowParamUtil::ClampBlowDamageToInt32(dmg70) == 2000000000, "BLOW_319 2B fits int32");

    // > INT_MAX saturation guard
    int64_t dmgHuge = DnBlowParamUtil::ParseDuplicateExplosionDamage("5000000000");
    CheckBlowCond(dmgHuge == 5000000000LL, "BLOW_319 5B parsed as int64");
    CheckBlowCond(DnBlowParamUtil::ClampBlowDamageToInt32(dmgHuge) == INT_MAX, "BLOW_319 5B clamps to INT_MAX");

    // Negative / empty / NULL
    CheckBlowCond(DnBlowParamUtil::ParseDuplicateExplosionDamage("-50") == 0, "BLOW_319 negative -> 0");
    CheckBlowCond(DnBlowParamUtil::ParseDuplicateExplosionDamage("") == 0, "BLOW_319 empty -> 0");
    CheckBlowCond(DnBlowParamUtil::ParseDuplicateExplosionDamage(NULL) == 0, "BLOW_319 NULL -> 0");
}

void TestBlowEnumInvariants()
{
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_302) == 302, "STATE_BLOW::BLOW_302 == 302");
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_305) == 305, "STATE_BLOW::BLOW_305 == 305");
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_308) == 308, "STATE_BLOW::BLOW_308 == 308");
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_314) == 314, "STATE_BLOW::BLOW_314 == 314");
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_319) == 319, "STATE_BLOW::BLOW_319 == 319");
    CheckBlowCond(static_cast<int>(STATE_BLOW::BLOW_326) == 326, "STATE_BLOW::BLOW_326 == 326");
    CheckBlowCond(STATE_BLOW::BLOW_326 < STATE_BLOW::BLOW_MAX, "STATE_BLOW::BLOW_326 < BLOW_MAX");
}

} // namespace

int RunBlowFixTests()
{
    g_blowTestFailures = 0;
    std::printf("[Suite] StateBlow Unit Tests (BLOW_302 / 305 / 308 / 314 / 319 / 326)\n");
    TestBlow314ParsingAndMath();
    TestBlow305FearParsing();
    TestBlow302DeliveryHPParsing();
    TestBlow319DuplicateExplosionParsing();
    TestBlowEnumInvariants();
    if (g_blowTestFailures == 0)
        std::printf("  [PASS] All StateBlow unit tests passed\n");
    return g_blowTestFailures;
}
