// =============================================================================
// IrineCore — tests/unit/TestActAndAiExtensions.cpp
// Unit tests for ACT v1..v6 loading, unknown signal filtering, STE_ChangeAxis
// angle payload, mixed-version LoadActionMulti, and g_Lua_RandomSkill parsing.
// =============================================================================
#include "../../common/platform/Platform.h"
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "DNDefine.h"
#include "SundriesFunc.h"
#include "EtMathWrapperD3D.h"
#include "Stream.h"
#include "EtResourceMng.h"
#include "EtActionBase.h"
#include "EtActionCoreMng.h"
#include "EtActionSignal.h"
#include "SignalHeader.h"
extern "C" {
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
}
#include "lua_tinker.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_actTestFailures = 0;

void CheckCond(bool cond, const char* msg)
{
    if (!cond) {
        std::fprintf(stderr, "  [FAIL] %s\n", msg);
        ++g_actTestFailures;
    }
}

void AppendBytes(std::vector<unsigned char>& out, const void* p, size_t n)
{
    const unsigned char* b = static_cast<const unsigned char*>(p);
    out.insert(out.end(), b, b + n);
}

void AppendInt32(std::vector<unsigned char>& out, int v)
{
    AppendBytes(out, &v, sizeof(v));
}

void AppendUInt32(std::vector<unsigned char>& out, unsigned int v)
{
    AppendBytes(out, &v, sizeof(v));
}

void AppendStdStr(std::vector<unsigned char>& out, const std::string& s)
{
    // Match ReadStdString format: int length (including trailing NUL) + raw bytes.
    int len = static_cast<int>(s.size()) + 1;
    AppendInt32(out, len);
    AppendBytes(out, s.c_str(), static_cast<size_t>(len));
}

struct TestSignalSpec {
    int signalIdx;
    int startFrame;
    int endFrame;
    int order;
    unsigned char payload[256];
    bool hasVec3;
    float vec3[3];
    bool hasStr;
    std::string strVal;

    TestSignalSpec()
        : signalIdx(0), startFrame(0), endFrame(1), order(0), hasVec3(false), hasStr(false)
    {
        std::memset(payload, 0, sizeof(payload));
        vec3[0] = vec3[1] = vec3[2] = 0.f;
    }
};

struct TestActionSpec {
    std::string name;
    std::string ani;
    unsigned int length;
    std::string nextAction;
    unsigned int blendFrame;
    unsigned int nextActionFrame;
    std::vector<unsigned char> extraBytes;
    bool hasV6SignalTrailer;
    std::vector<TestSignalSpec> signals;

    TestActionSpec() : length(60), blendFrame(3), nextActionFrame(0), hasV6SignalTrailer(false) {}
};

std::vector<unsigned char> BuildActBinary(int version, const std::vector<TestActionSpec>& actions)
{
    std::vector<unsigned char> buf;
    char headerStr[32];
    std::memset(headerStr, 0, sizeof(headerStr));
    std::strcpy(headerStr, "Eternity Action File");
    AppendBytes(buf, headerStr, sizeof(headerStr));
    AppendInt32(buf, version);
    AppendInt32(buf, static_cast<int>(actions.size()));

    for (size_t i = 0; i < actions.size(); ++i) {
        const TestActionSpec& a = actions[i];
        AppendStdStr(buf, a.name);
        AppendStdStr(buf, a.ani);
        AppendUInt32(buf, a.length);
        AppendStdStr(buf, a.nextAction);
        AppendUInt32(buf, a.blendFrame);
        AppendUInt32(buf, a.nextActionFrame);
        if (!a.extraBytes.empty()) {
            AppendBytes(buf, &a.extraBytes[0], a.extraBytes.size());
        }
        AppendInt32(buf, static_cast<int>(a.signals.size()));
        for (size_t j = 0; j < a.signals.size(); ++j) {
            const TestSignalSpec& s = a.signals[j];
            AppendInt32(buf, s.signalIdx);
            AppendInt32(buf, s.startFrame);
            AppendInt32(buf, s.endFrame);
            AppendInt32(buf, s.order);
            AppendBytes(buf, s.payload, 256);

            // Vec2 table (empty)
            AppendInt32(buf, 0);
            // Vec3 table
            if (s.hasVec3) {
                AppendInt32(buf, 1);
                AppendInt32(buf, 4); // slot index 4
                AppendBytes(buf, s.vec3, sizeof(s.vec3));
            } else {
                AppendInt32(buf, 0);
            }
            // Vec4 table (empty)
            AppendInt32(buf, 0);
            // String table
            if (s.hasStr) {
                AppendInt32(buf, 1);
                AppendInt32(buf, 0); // slot index 0
                AppendStdStr(buf, s.strVal);
            } else {
                AppendInt32(buf, 0);
            }

            if (version == 6 && a.hasV6SignalTrailer) {
                unsigned char trailer = 0x5A;
                AppendBytes(buf, &trailer, 1);
            }
        }
    }
    return buf;
}

TestSignalSpec MakeChangeAxisSignal(float angle, int startFrame = 79, int endFrame = 80)
{
    TestSignalSpec s;
    s.signalIdx = STE_ChangeAxis;
    s.startFrame = startFrame;
    s.endFrame = endFrame;
    std::memcpy(s.payload, &angle, sizeof(float));
    return s;
}

TestSignalSpec MakeTriggerEventSignal(int eventId, int startFrame = 10, int endFrame = 11)
{
    TestSignalSpec s;
    s.signalIdx = STE_TriggerEvent;
    s.startFrame = startFrame;
    s.endFrame = endFrame;
    std::memcpy(s.payload, &eventId, sizeof(int));
    return s;
}

TestSignalSpec MakeUnknownSignal(int unknownId)
{
    TestSignalSpec s;
    s.signalIdx = unknownId;
    s.startFrame = 5;
    s.endFrame = 6;
    s.hasVec3 = true;
    s.vec3[0] = 1.f;
    s.vec3[1] = 2.f;
    s.vec3[2] = 3.f;
    s.hasStr = true;
    s.strVal = "unknown_v739_signal_payload";
    return s;
}

void TestActV1ToV6AndChangeAxis()
{
    std::printf("[Unit] Testing ACT v1..v6 loader, unknown signal filtering, and STE_ChangeAxis fAngle...\n");

    CheckCond(IsKnownSignalIndex(STE_ChangeAxis), "IsKnownSignalIndex(STE_ChangeAxis) must be true");
    CheckCond(IsKnownSignalIndex(STE_TriggerEvent), "IsKnownSignalIndex(STE_TriggerEvent) must be true");
    CheckCond(!IsKnownSignalIndex(129), "IsKnownSignalIndex(129) must be false");
    CheckCond(!IsKnownSignalIndex(132), "IsKnownSignalIndex(132) must be false");
    CheckCond(GetSignalDataUsingCount(STE_ChangeAxis) == 1, "GetSignalDataUsingCount(127) == 1");
    CheckCond(GetSignalDataUsingCount64(STE_ChangeAxis) == 1, "GetSignalDataUsingCount64(127) == 1");

    const int extraLens[6] = { 0, 4, 8, 9, 13, 14 };
    for (int ver = 1; ver <= 6; ++ver) {
        for (int trailerPass = 0; trailerPass < (ver == 6 ? 2 : 1); ++trailerPass) {
            bool useTrailer = (ver == 6 && trailerPass == 1);

            TestActionSpec a1;
            a1.name = "Attack17_LeftMove";
            a1.ani = "Pather_jump_right";
            a1.length = 80;
            a1.nextAction = "Stand";
            a1.extraBytes.assign(static_cast<size_t>(extraLens[ver - 1]), 0);
            if (ver == 3 && !a1.extraBytes.empty()) a1.extraBytes[0] = 0x1E;
            if (useTrailer) {
                a1.extraBytes[13] = 1;
                a1.hasV6SignalTrailer = true;
            }
            // Place an unknown signal (with vec3 + string table) BEFORE known signals to prove stream alignment.
            a1.signals.push_back(MakeUnknownSignal(132));
            a1.signals.push_back(MakeChangeAxisSignal(90.0f));
            a1.signals.push_back(MakeTriggerEventSignal(104));

            TestActionSpec a2;
            a2.name = "Attack17_RightMove";
            a2.ani = "Pather_jump_left";
            a2.length = 80;
            a2.nextAction = "none";
            a2.extraBytes.assign(static_cast<size_t>(extraLens[ver - 1]), 0);
            if (useTrailer) {
                a2.extraBytes[13] = 1;
                a2.hasV6SignalTrailer = true;
            }
            a2.signals.push_back(MakeUnknownSignal(129));
            a2.signals.push_back(MakeChangeAxisSignal(270.0f));

            std::vector<TestActionSpec> list;
            list.push_back(a1);
            list.push_back(a2);
            std::vector<unsigned char> raw = BuildActBinary(ver, list);

            char virtualName[64];
            std::snprintf(virtualName, sizeof(virtualName), "mem_test_v%d_t%d.act", ver, trailerPass);
            CMemoryStream memStream(&raw[0], static_cast<int>(raw.size()));
            memStream.SetName(virtualName);

            CEtActionBase actionBase;
            std::vector<CEtActionBase::ActionElementStruct*>* pElems =
                CEtActionCoreMng::GetInstance().LoadActionBasic(&memStream, &actionBase);

            CheckCond(pElems != NULL, "LoadActionBasic succeeded for ACT v1..v6");
            if (pElems) {
                CheckCond(pElems->size() == 2, "Loaded exactly 2 actions");
                CEtActionBase::ActionElementStruct* pA1 = (*pElems)[0];
                CEtActionBase::ActionElementStruct* pA2 = (*pElems)[1];
                CheckCond(pA1->szName == "Attack17_LeftMove", "Action 1 name matches");
                CheckCond(pA1->dwLength == 80, "Action 1 length matches");
                CheckCond(pA1->szNextActionName == "Stand", "Action 1 next action matches");
                // Unknown signal 132 must be discarded; only ChangeAxis + TriggerEvent survive.
                CheckCond(pA1->pVecSignalList.size() == 2, "Unknown signal 132 filtered out, 2 known signals kept");
                CheckCond(pA1->MapSearch.find(132) == pA1->MapSearch.end(), "Signal 132 absent from MapSearch");

                std::map<int, std::vector<CEtActionSignal*> >::iterator itCa = pA1->MapSearch.find(STE_ChangeAxis);
                CheckCond(itCa != pA1->MapSearch.end() && itCa->second.size() == 1, "Action 1 has STE_ChangeAxis");
                if (itCa != pA1->MapSearch.end() && !itCa->second.empty()) {
                    ChangeAxisStruct* pCa = static_cast<ChangeAxisStruct*>(itCa->second[0]->GetData());
                    CheckCond(pCa != NULL && std::fabs(pCa->fAngle - 90.0f) < 0.001f, "Action 1 ChangeAxis fAngle == 90.0f");
                }

                std::map<int, std::vector<CEtActionSignal*> >::iterator itTr = pA1->MapSearch.find(STE_TriggerEvent);
                CheckCond(itTr != pA1->MapSearch.end() && itTr->second.size() == 1, "Action 1 has STE_TriggerEvent");
                if (itTr != pA1->MapSearch.end() && !itTr->second.empty()) {
                    TriggerEventStruct* pTr = static_cast<TriggerEventStruct*>(itTr->second[0]->GetData());
                    CheckCond(pTr != NULL && pTr->nEventID == 104, "Action 1 TriggerEvent nEventID == 104");
                }

                CheckCond(pA2->szName == "Attack17_RightMove", "Action 2 name matches");
                CheckCond(pA2->szNextActionName.empty(), "Action 2 'none' cleared to empty");
                CheckCond(pA2->pVecSignalList.size() == 1, "Action 2 unknown signal 129 filtered out");
                std::map<int, std::vector<CEtActionSignal*> >::iterator itCa2 = pA2->MapSearch.find(STE_ChangeAxis);
                if (itCa2 != pA2->MapSearch.end() && !itCa2->second.empty()) {
                    ChangeAxisStruct* pCa2 = static_cast<ChangeAxisStruct*>(itCa2->second[0]->GetData());
                    CheckCond(pCa2 != NULL && std::fabs(pCa2->fAngle - 270.0f) < 0.001f, "Action 2 ChangeAxis fAngle == 270.0f");
                }
            }
            CEtActionCoreMng::GetInstance().RemoveAction(virtualName, &actionBase);
            CEtActionCoreMng::GetInstance().FlushWaitDelete();
        }
    }

    // Unsupported version (v99) must be rejected cleanly.
    {
        TestActionSpec a;
        a.name = "Bad";
        a.ani = "BadAni";
        std::vector<TestActionSpec> list;
        list.push_back(a);
        std::vector<unsigned char> raw = BuildActBinary(99, list);
        CMemoryStream memStream(&raw[0], static_cast<int>(raw.size()));
        memStream.SetName("mem_test_bad_v99.act");
        CEtActionBase actionBase;
        CheckCond(CEtActionCoreMng::GetInstance().LoadActionBasic(&memStream, &actionBase) == NULL,
            "Unsupported ACT version 99 rejected cleanly");
    }
}

void WriteBinaryFile(const std::string& path, const void* data, size_t len)
{
    FILE* fp = std::fopen(path.c_str(), "wb");
    CheckCond(fp != NULL, "Created temp ACT file for LoadActionMulti test");
    if (fp) {
        std::fwrite(data, 1, len, fp);
        std::fclose(fp);
    }
}

void TestMixedVersionLoadActionMulti()
{
    std::printf("[Unit] Testing mixed-version LoadActionMulti (v1 + v2 + v6)...\n");

    const std::string dir = "./irine_test_act_multi_tmp";
#if defined(_WIN32)
    _mkdir(dir.c_str());
#else
    mkdir(dir.c_str(), 0755);
#endif

    // Subfile 1: ACT v1
    TestActionSpec a1;
    a1.name = "ActFromV1";
    a1.ani = "AniV1";
    a1.signals.push_back(MakeTriggerEventSignal(101));
    std::vector<TestActionSpec> l1(1, a1);
    std::vector<unsigned char> b1 = BuildActBinary(1, l1);

    // Subfile 2: ACT v2 with unknown signal + ChangeAxis(90)
    TestActionSpec a2;
    a2.name = "ActFromV2";
    a2.ani = "AniV2";
    a2.extraBytes.assign(4, 0);
    a2.signals.push_back(MakeUnknownSignal(132));
    a2.signals.push_back(MakeChangeAxisSignal(90.0f));
    std::vector<TestActionSpec> l2(1, a2);
    std::vector<unsigned char> b2 = BuildActBinary(2, l2);

    // Subfile 3: ACT v6 with per-signal 1-byte trailer
    TestActionSpec a3;
    a3.name = "ActFromV6";
    a3.ani = "AniV6";
    a3.extraBytes.assign(14, 0);
    a3.extraBytes[13] = 1;
    a3.hasV6SignalTrailer = true;
    a3.signals.push_back(MakeTriggerEventSignal(404));
    std::vector<TestActionSpec> l3(1, a3);
    std::vector<unsigned char> b3 = BuildActBinary(6, l3);

    const std::string p1 = dir + "/part_v1.act";
    const std::string p2 = dir + "/part_v2.act";
    const std::string p3 = dir + "/part_v6.act";
    const std::string pMulti = dir + "/mixed_multi.act";
    const std::string manifest = "part_v1.act\r\npart_v2.act\r\npart_v6.act\r\n";

    WriteBinaryFile(p1, &b1[0], b1.size());
    WriteBinaryFile(p2, &b2[0], b2.size());
    WriteBinaryFile(p3, &b3[0], b3.size());
    WriteBinaryFile(pMulti, manifest.data(), manifest.size());

    {
        CEtResourceMng resMng(false, false);
        resMng.AddResourcePath(dir.c_str(), false);

        CEtActionBase actionBase;
        std::string fullMultiPath = resMng.GetFullName("mixed_multi.act").c_str();
        bool bOk = actionBase.LoadAction(fullMultiPath.c_str());
        CheckCond(bOk, "Mixed v1+v2+v6 LoadActionMulti succeeded");
        if (bOk) {
            CheckCond(actionBase.GetElementCount() == 3, "LoadActionMulti merged 3 actions from v1/v2/v6");
            CheckCond(actionBase.IsExistAction("ActFromV1"), "Contains ActFromV1");
            CheckCond(actionBase.IsExistAction("ActFromV2"), "Contains ActFromV2");
            CheckCond(actionBase.IsExistAction("ActFromV6"), "Contains ActFromV6");

            int idxV2 = actionBase.GetElementIndex("ActFromV2");
            CheckCond(idxV2 >= 0, "ActFromV2 index valid");
            if (idxV2 >= 0) {
                CEtActionSignal* pSig = actionBase.GetSignal(static_cast<DWORD>(idxV2), STE_ChangeAxis, 0);
                CheckCond(pSig != NULL, "ActFromV2 has STE_ChangeAxis");
                if (pSig) {
                    ChangeAxisStruct* pCa = static_cast<ChangeAxisStruct*>(pSig->GetData());
                    CheckCond(pCa != NULL && std::fabs(pCa->fAngle - 90.0f) < 0.001f, "Mixed multi ActFromV2 fAngle == 90.0f");
                }
            }

            int idxV6 = actionBase.GetElementIndex("ActFromV6");
            CheckCond(idxV6 >= 0, "ActFromV6 index valid");
            if (idxV6 >= 0) {
                CEtActionSignal* pSig = actionBase.GetSignal(static_cast<DWORD>(idxV6), STE_TriggerEvent, 0);
                CheckCond(pSig != NULL, "ActFromV6 has STE_TriggerEvent");
                if (pSig) {
                    TriggerEventStruct* pTr = static_cast<TriggerEventStruct*>(pSig->GetData());
                    CheckCond(pTr != NULL && pTr->nEventID == 404, "Mixed multi ActFromV6 TriggerEvent == 404");
                }
            }
        }
        actionBase.FreeAction();
        CEtActionCoreMng::GetInstance().FlushWaitDelete();
    }

    std::remove(p1.c_str());
    std::remove(p2.c_str());
    std::remove(p3.c_str());
    std::remove(pMulti.c_str());
#if defined(_WIN32)
    _rmdir(dir.c_str());
#else
    rmdir(dir.c_str());
#endif
}

struct ParsedRandomEntry {
    int skillIndex;
    int rate;
    int nextLuaSkillIndex;
};

// Mirror of MonsterSkillAI::LoadRandomSkillTable nesting detection to verify lua_tinker safety on all shapes.
bool ParseRandomSkillGroupsLua(const char* luaCode, std::vector<std::vector<ParsedRandomEntry> >& outGroups)
{
    outGroups.clear();
    lua_State* L = lua_open();
    if (!L) return false;
    luaL_openlibs(L);
    if (luaL_dostring(L, luaCode) != 0) {
        lua_close(L);
        return false;
    }

    lua_tinker::table rootTable = lua_tinker::get<lua_tinker::table>(L, "g_Lua_RandomSkill");
    if (!rootTable.m_obj || !rootTable.m_obj->validate()) {
        lua_close(L);
        return true;
    }
    if (rootTable.getSize() <= 0) {
        lua_close(L);
        return true;
    }

    lua_tinker::table first = rootTable.get<lua_tinker::table>(1);
    if (!first.m_obj || !first.m_obj->validate()) {
        lua_close(L);
        return true;
    }

    auto readGroup = [](lua_tinker::table& gt, std::vector<ParsedRandomEntry>& out) {
        if (!gt.m_obj || !gt.m_obj->validate()) return;
        int n = gt.getSize();
        for (int k = 1; k <= n; ++k) {
            lua_tinker::table et = gt.get<lua_tinker::table>(k);
            if (!et.m_obj || !et.m_obj->validate()) continue;
            int sid = et.get<int>("skill_index");
            if (sid <= 0) continue;
            ParsedRandomEntry e;
            e.skillIndex = sid;
            e.rate = et.get<int>("rate");
            if (e.rate <= 0) e.rate = 1;
            e.nextLuaSkillIndex = et.get<const char*>("next_lua_skill_index") ? et.get<int>("next_lua_skill_index") : -1;
            out.push_back(e);
        }
    };

    if (first.get<int>("skill_index") > 0) {
        std::vector<ParsedRandomEntry> g;
        readGroup(rootTable, g);
        outGroups.push_back(g);
        lua_close(L);
        return true;
    }

    lua_tinker::table second = first.get<lua_tinker::table>(1);
    bool bTwoLevel = (second.m_obj && second.m_obj->validate() && second.get<int>("skill_index") > 0);
    lua_tinker::table container = bTwoLevel ? rootTable : first;
    if (container.m_obj && container.m_obj->validate()) {
        int ng = container.getSize();
        for (int g = 1; g <= ng; ++g) {
            lua_tinker::table gt = container.get<lua_tinker::table>(g);
            std::vector<ParsedRandomEntry> grp;
            readGroup(gt, grp);
            outGroups.push_back(grp);
        }
    }

    lua_close(L);
    return true;
}

void TestLuaRandomSkillParsing()
{
    std::printf("[Unit] Testing g_Lua_RandomSkill Lua table parsing (absent / 3-level / 2-level / 1-level)...\n");

    std::vector<std::vector<ParsedRandomEntry> > groups;

    // 1. Absent g_Lua_RandomSkill (must not crash lua_tinker::getSize)
    CheckCond(ParseRandomSkillGroupsLua("g_Lua_NearTableCount = 2\n", groups), "Absent g_Lua_RandomSkill handled safely");
    CheckCond(groups.empty(), "Absent g_Lua_RandomSkill yields 0 groups");

    // 2. Official 3-level Black Dragon Gate 5 Phase 1 format with next_lua_skill_index
    const char* p1Lua =
        "g_Lua_RandomSkill = {\n"
        "  {\n"
        "    {\n"
        "      { skill_index = 34865, rate = 50, next_lua_skill_index = 1 },\n"
        "      { skill_index = 34866, rate = 50, next_lua_skill_index = 2 },\n"
        "    },\n"
        "  }\n"
        "}\n";
    CheckCond(ParseRandomSkillGroupsLua(p1Lua, groups), "Parsed 3-level Phase 1 g_Lua_RandomSkill");
    CheckCond(groups.size() == 1 && groups[0].size() == 2, "Phase 1 has 1 group with 2 entries");
    if (groups.size() == 1 && groups[0].size() == 2) {
        CheckCond(groups[0][0].skillIndex == 34865 && groups[0][0].nextLuaSkillIndex == 1, "Entry 0: 34865 next=1");
        CheckCond(groups[0][1].skillIndex == 34866 && groups[0][1].nextLuaSkillIndex == 2, "Entry 1: 34866 next=2");
    }

    // 3. Official 3-level Black Dragon Gate 5 Phase 2&3 multi-group format
    const char* p2Lua =
        "g_Lua_RandomSkill = {\n"
        "  {\n"
        "    { { skill_index = 34856, rate = 50 }, { skill_index = 34857, rate = 50 } },\n"
        "    { { skill_index = 34852, rate = 50 }, { skill_index = 34853, rate = 50 } },\n"
        "    { { skill_index = 34881, rate = 65 }, { skill_index = 34846, rate = 35 } },\n"
        "    { { skill_index = 34882, rate = 65 }, { skill_index = 34847, rate = 35 } },\n"
        "  }\n"
        "}\n";
    CheckCond(ParseRandomSkillGroupsLua(p2Lua, groups), "Parsed 3-level Phase 2 multi-group g_Lua_RandomSkill");
    CheckCond(groups.size() == 4, "Phase 2 has 4 random skill groups");
    if (groups.size() == 4) {
        CheckCond(groups[1][0].skillIndex == 34852 && groups[1][1].skillIndex == 34853, "Group 2: 34852/34853");
        CheckCond(groups[2][0].rate == 65 && groups[2][1].rate == 35, "Group 3 rates: 65/35");
        CheckCond(groups[2][0].nextLuaSkillIndex == -1, "Unspecified next_lua_skill_index defaults to -1");
    }

    // 4. 2-level and 1-level fallback formats
    const char* twoLevelLua =
        "g_Lua_RandomSkill = {\n"
        "  { { skill_index = 1001, rate = 40 }, { skill_index = 1002, rate = 60 } },\n"
        "  { { skill_index = 2001, rate = 100 } },\n"
        "}\n";
    CheckCond(ParseRandomSkillGroupsLua(twoLevelLua, groups), "Parsed 2-level g_Lua_RandomSkill");
    CheckCond(groups.size() == 2 && groups[0].size() == 2 && groups[1].size() == 1, "2-level yields 2 groups");

    const char* oneLevelLua =
        "g_Lua_RandomSkill = { { skill_index = 311041, rate = 1 }, { skill_index = 311043, rate = 97 } }\n";
    CheckCond(ParseRandomSkillGroupsLua(oneLevelLua, groups), "Parsed 1-level g_Lua_RandomSkill");
    CheckCond(groups.size() == 1 && groups[0].size() == 2, "1-level yields 1 group with 2 entries");
}

} // namespace

int RunActAndAiExtensionTests()
{
    g_actTestFailures = 0;
    TestActV1ToV6AndChangeAxis();
    TestMixedVersionLoadActionMulti();
    TestLuaRandomSkillParsing();
    return g_actTestFailures;
}
