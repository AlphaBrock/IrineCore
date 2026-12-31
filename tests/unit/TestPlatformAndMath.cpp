// =============================================================================
// IrineCore — tests/unit/TestPlatformAndMath.cpp
// Unit tests for PlatformTypes, UTF-16LE WCHAR, and EtMathPortable.h.
// =============================================================================
#include "../../common/platform/Platform.h"
#include <windows.h>
#include "EtMathPortable.h"
#include "MtRandom.h"
#include <map>
#include <vector>
#ifndef ASSERT
#define ASSERT(x) ((void)0)
#endif
#include "DNTableFile.h"
#include "Stream.h"
#include "TimeSet.h"
#include "MultiSmartPtr.h"
#include "SundriesFunc.h"
#include "DNLevelCap.h"
#include "DNStaffIdentity.h"
#include "InventorySortUtil.h"
#include "AddStateOnHitParser.h"
#include <boost/format.hpp>
#include <cmath>
#include <cstdio>
#include <sstream>
#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace TestMultiSmartPtrInternal {
struct DummyFirstPolyBase {
    int pad = 0x12345678;
    virtual ~DummyFirstPolyBase() {}
    virtual int GetPad() const { return pad; }
};

// Matches CDnWorldProp layout: polymorphic first base + CMultiSmartPtrBase second base
class DummyMultiProp
    : public DummyFirstPolyBase
    , public CMultiSmartPtrBase<DummyMultiProp, 4>
{
public:
    explicit DummyMultiProp(CMultiRoom* pRoom)
        : CMultiSmartPtrBase<DummyMultiProp, 4>(pRoom)
    {}
    virtual ~DummyMultiProp() {}
    int propTag = 42;
};

struct DummyVirtualStateA {
    int stateA = 7;
    virtual ~DummyVirtualStateA() {}
};

// Matches CDnActor-style multi-virtual-base layout
class DummyMultiActor
    : virtual public CMultiElement
    , public CMultiSmartPtrBase<DummyMultiActor, 4>
    , virtual public DummyVirtualStateA
{
public:
    explicit DummyMultiActor(CMultiRoom* pRoom)
        : CMultiSmartPtrBase<DummyMultiActor, 4>(pRoom)
    {}
    virtual ~DummyMultiActor() {}
    int actorTag = 99;
};
} // namespace TestMultiSmartPtrInternal

DECL_MULTISMART_PTR_STATIC(TestMultiSmartPtrInternal::DummyMultiProp, 4, 8)
DECL_MULTISMART_PTR_STATIC(TestMultiSmartPtrInternal::DummyMultiActor, 4, 8)

namespace TestMissionUnswitchInternal {
#if defined(_MSC_VER)
#define IRINE_TEST_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define IRINE_TEST_NOINLINE __attribute__((noinline))
#else
#define IRINE_TEST_NOINLINE
#endif

enum MissionType {
    Daily = 0,
    Weekly,
    GuildWar,
    PCBang,
    GuildCommon,
    WeekendEvent,
    WeekendRepeat,
    Monthly,
    Amount
};

#pragma pack(push, 1)
struct MissionSlot {
    int nMissionID;
    bool bAchieve;
    int nCounter;
};
struct MissionStorage {
    MissionSlot DailyMission[15];
    MissionSlot WeeklyMission[15];
    MissionSlot WeekendEventMission[15];
    MissionSlot GuildWarMission[15];
    MissionSlot PCBangMission[20];
    MissionSlot GuildCommonMission[5];
    MissionSlot WeekendRepeatMission[15];
    MissionSlot MonthlyMission[5];
};
#pragma pack(pop)

struct MissionRule {
    int nCounterParam;
    char cCounterOperator;
};

struct QueryRecord {
    int typeCode;
    int slotIndex;
    int missionId;
    int counter;
    bool achieved;
};

struct Harness {
    MissionStorage storage;
    std::vector<int> lists[Amount];
    std::vector<QueryRecord> queries;
    std::vector<int> firedEvents;
    bool guildWarActive;
    bool hasGuild;
    int targetCount;

    Harness() : guildWarActive(false), hasGuild(false), targetCount(40) {
        std::memset(&storage, 0, sizeof(storage));
    }

    IRINE_TEST_NOINLINE bool IsGuildWarMission() const { return guildWarActive; }
    IRINE_TEST_NOINLINE bool HasGuild() const { return hasGuild; }
    IRINE_TEST_NOINLINE MissionRule GetRule(int) const {
        MissionRule r;
        r.nCounterParam = targetCount;
        r.cCounterOperator = 4; // >=
        return r;
    }
    IRINE_TEST_NOINLINE bool CheckCondition(int) const { return true; }
    IRINE_TEST_NOINLINE void OnSideEffect(int) {}
    IRINE_TEST_NOINLINE void OnEvent(int ev) { firedEvents.push_back(ev); }
    IRINE_TEST_NOINLINE void QueryMod(int typeCode, int slotIndex, const MissionSlot* pSlot) {
        QueryRecord rec;
        rec.typeCode = typeCode;
        rec.slotIndex = slotIndex;
        rec.missionId = pSlot->nMissionID;
        rec.counter = pSlot->nCounter;
        rec.achieved = pSlot->bAchieve;
        queries.push_back(rec);
    }

    MissionSlot* GetSlot(MissionType iMissionType, int nArrayIndex) {
        if (nArrayIndex < 0) return NULL;
        switch (iMissionType) {
        case Daily:         if (nArrayIndex >= 15) return NULL; return &storage.DailyMission[nArrayIndex];
        case Weekly:        if (nArrayIndex >= 15) return NULL; return &storage.WeeklyMission[nArrayIndex];
        case Monthly:       if (nArrayIndex >= 5)  return NULL; return &storage.MonthlyMission[nArrayIndex];
        case GuildWar:      if (nArrayIndex >= 15) return NULL; return &storage.GuildWarMission[nArrayIndex];
        case PCBang:        if (nArrayIndex >= 20) return NULL; return &storage.PCBangMission[nArrayIndex];
        case GuildCommon:   if (nArrayIndex >= 5)  return NULL; return &storage.GuildCommonMission[nArrayIndex];
        case WeekendEvent:  if (nArrayIndex >= 15) return NULL; return &storage.WeekendEventMission[nArrayIndex];
        case WeekendRepeat: if (nArrayIndex >= 15) return NULL; return &storage.WeekendRepeatMission[nArrayIndex];
        default:            return NULL;
        }
    }

    // Mirrors CDNMissionSystem::CheckDailyMissionAchieve to catch GCC -funswitch-loops wrong-code (PR 117100 / PR 109934)
    IRINE_TEST_NOINLINE void RunCheck() {
        for (int iMissionType = 0; iMissionType < Amount; iMissionType++) {
            if (iMissionType == GuildWar) {
                if (!IsGuildWarMission()) continue;
            }
            if (iMissionType == GuildCommon && !HasGuild())
                continue;

            for (unsigned i = 0; i < lists[iMissionType].size(); i++) {
                int nArrayIndex = lists[iMissionType][i];
                MissionSlot* pSlot = GetSlot(static_cast<MissionType>(iMissionType), nArrayIndex);
                if (!pSlot) continue;

                MissionRule rule = GetRule(pSlot->nMissionID);
                if (CheckCondition(pSlot->nMissionID))
                    pSlot->nCounter++;
                else
                    continue;

                bool bAchieve = true;
                switch (rule.cCounterOperator) {
                case 0: if (!(pSlot->nCounter == rule.nCounterParam)) bAchieve = false; break;
                case 1: if (!(pSlot->nCounter != rule.nCounterParam)) bAchieve = false; break;
                case 2: if (!(pSlot->nCounter >  rule.nCounterParam)) bAchieve = false; break;
                case 3: if (!(pSlot->nCounter <  rule.nCounterParam)) bAchieve = false; break;
                case 4: if (!(pSlot->nCounter >= rule.nCounterParam)) bAchieve = false; break;
                case 5: if (!(pSlot->nCounter <= rule.nCounterParam)) bAchieve = false; break;
                }

                if (bAchieve) {
                    pSlot->bAchieve = true;
                    OnSideEffect(pSlot->nMissionID);
                    if (iMissionType == WeekendRepeat || iMissionType == GuildWar || iMissionType == GuildCommon) {
                        pSlot->nCounter = 0;
                    } else {
                        lists[iMissionType].erase(lists[iMissionType].begin() + i);
                        i--;
                    }

                    if (iMissionType == GuildWar) OnSideEffect(100);
                    else if (iMissionType == PCBang) OnSideEffect(101);
                    else if (iMissionType == GuildCommon) OnSideEffect(102);

                    OnSideEffect(200 + iMissionType);

                    if (iMissionType == Daily || iMissionType == Weekly) {
                        if (IsGuildWarMission()) {
                            OnEvent(iMissionType == Daily ? 55 : 56);
                        }
                    }
                } else {
                    OnSideEffect(300 + iMissionType);
                }

                QueryMod(iMissionType + 1, nArrayIndex, pSlot);
            }
        }
    }
};
#undef IRINE_TEST_NOINLINE
} // namespace TestMissionUnswitchInternal

int RunUnitTests()
{
    int failures = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) { std::fprintf(stderr, "  [FAIL][Unit] %s\n", msg); ++failures; }
        else       { std::printf("  [PASS][Unit] %s\n", msg); }
    };

    // 1. Binary ABI layout checks
    check(sizeof(WCHAR) == 2, "sizeof(WCHAR) == 2 (UTF-16LE wire & ODBC ABI invariant)");
    check(sizeof(D3DXVECTOR2) == 8,  "sizeof(D3DXVECTOR2) == 8");
    check(sizeof(D3DXVECTOR3) == 12, "sizeof(D3DXVECTOR3) == 12");
    check(sizeof(D3DXVECTOR4) == 16, "sizeof(D3DXVECTOR4) == 16");
    check(sizeof(D3DXMATRIX)  == 64, "sizeof(D3DXMATRIX) == 64");
    check(sizeof(D3DXQUATERNION) == 16, "sizeof(D3DXQUATERNION) == 16");
    check(sizeof(D3DXPLANE)   == 16, "sizeof(D3DXPLANE) == 16");
    check(sizeof(D3DXCOLOR)   == 16, "sizeof(D3DXCOLOR) == 16");

    // 2. UTF-16LE <-> UTF-8 conversion round-trip & 2-byte WCHAR formatting
    std::string u8 = Irine::Platform::WideToUtf8(L"IrineCore Cap 60 Server");
    std::wstring w = Irine::Platform::Utf8ToWide(u8.c_str());
    check(u8 == "IrineCore Cap 60 Server" && w == L"IrineCore Cap 60 Server",
          "WideToUtf8 <-> Utf8ToWide round-trip fidelity");

    WCHAR fmtBuf[128] = { 0 };
    swprintf_s(fmtBuf, _countof(fmtBuf), L"Lv.%d %s", 60, L"IrineCore");
    check(std::wstring(fmtBuf) == L"Lv.60 IrineCore",
          "swprintf_s formats 2-byte WCHAR strings and integers");

    std::wostringstream woss;
    woss << L"Cap" << 60 << L":" << L"OK";
    check(woss.str() == L"Cap60:OK",
          "std::wostringstream works with 2-byte wchar_t");

    bool boostWformatOk = false;
    try {
        std::wstring bf = boost::str(boost::wformat(L"Player %s reached level %d (%.2f%%)") % L"Irine" % 60 % 99.5);
        std::wstring bfPos = boost::str(boost::wformat(L"[%1%] HP=%2%/%3%") % L"\xC544\xC774\xB9B0" % 12345 % 20000);
        boostWformatOk = (bf == L"Player Irine reached level 60 (99.50%)") &&
                         (bfPos == L"[\xC544\xC774\xB9B0] HP=12345/20000");
        if (!boostWformatOk) {
            std::fprintf(stderr, "    boost::wformat got: '%s' | '%s'\n",
                         Irine::Platform::WideToUtf8(bf.c_str()).c_str(),
                         Irine::Platform::WideToUtf8(bfPos.c_str()).c_str());
        }
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "    boost::wformat threw: %s\n", ex.what());
    }
    check(boostWformatOk, "boost::wformat (printf + positional + UTF-16LE CJK) works with 2-byte wchar_t");

    // 3. EtMathPortable vector & matrix operations
    D3DXVECTOR3 a(1.0f, 0.0f, 0.0f), b(0.0f, 1.0f, 0.0f), c;
    D3DXVec3Cross(&c, &a, &b);
    check(std::fabs(c.x) < 1e-6f && std::fabs(c.y) < 1e-6f && std::fabs(c.z - 1.0f) < 1e-6f,
          "D3DXVec3Cross((1,0,0), (0,1,0)) == (0,0,1)");

    D3DXMATRIX mTrans, mInv, mProd;
    D3DXMatrixTranslation(&mTrans, 10.0f, -20.0f, 30.5f);
    float det = 0.0f;
    D3DXMatrixInverse(&mInv, &det, &mTrans);
    D3DXMatrixMultiply(&mProd, &mTrans, &mInv);
    check(std::fabs(det - 1.0f) < 1e-5f && D3DXMatrixIsIdentity(&mProd) != 0,
          "D3DXMatrixTranslation * D3DXMatrixInverse == Identity");

    // 3b. CMtRandom 64-bit safety (exercises next_state() including M - N twist)
    {
        CMtRandom rng;
        rng.srand(123456789UL);
        bool rangeOk = true;
        for (int i = 0; i < 700; ++i)
        {
            int r = rng.rand(100);
            if (r < 0 || r >= 100) { rangeOk = false; break; }
        }
        check(rangeOk, "CMtRandom::next_state() & rand(100) work safely across full 624-word twist on x86_64");
    }

    // 3c. CDNTableFile::Cell null-this safety (requires -fno-delete-null-pointer-checks under GCC -O3)
    {
        volatile CDNTableFile::Cell* vNull = nullptr;
        const CDNTableFile::Cell* pNull = const_cast<const CDNTableFile::Cell*>(vNull);
        check(pNull->GetInteger() == 0 && pNull->GetFloat() == 0.0f && std::string(pNull->GetString()).empty(),
              "CDNTableFile::Cell null-this getters safely return defaults under Release optimization");
    }

    // 3d. CDNTableFile sorted-vector PK index, duplicate-ID first-occurrence, sparse inverse index & fallback scan
    {
        std::vector<char> dnt;
        auto appendBytes = [&](const void* p, size_t n) {
            const char* c = static_cast<const char*>(p);
            dnt.insert(dnt.end(), c, c + n);
        };
        auto appendI16 = [&](short v) { appendBytes(&v, sizeof(v)); };
        auto appendI32 = [&](int v) { appendBytes(&v, sizeof(v)); };
        auto appendU8  = [&](unsigned char v) { appendBytes(&v, sizeof(v)); };
        auto appendStr = [&](const char* s) {
            short len = static_cast<short>(std::strlen(s));
            appendI16(len);
            if (len > 0) appendBytes(s, static_cast<size_t>(len));
        };

        // Header: Version(2) + ReserveLen(2) + FieldCount(2) + DataCount(4)
        appendI16(1);
        appendI16(0);
        appendI16(3);
        appendI32(4); // 4 rows, including one duplicate ItemID=20

        // Fields: _GroupID (INT, indexed), _Tag (INT, unindexed), _Name (STRING, unindexed)
        appendStr("_GroupID"); appendU8(static_cast<unsigned char>(CDNTableFile::FieldType::INT));
        appendStr("_Tag");     appendU8(static_cast<unsigned char>(CDNTableFile::FieldType::INT));
        appendStr("_Name");    appendU8(static_cast<unsigned char>(CDNTableFile::FieldType::STRING));

        // Row 0: ID=30, GroupID=7, Tag=100, Name="Alpha"
        appendI32(30); appendI32(7); appendI32(100); appendStr("Alpha");
        // Row 1: ID=20, GroupID=7, Tag=200, Name="FirstTwenty"
        appendI32(20); appendI32(7); appendI32(200); appendStr("FirstTwenty");
        // Row 2: ID=10, GroupID=9, Tag=100, Name="Beta"
        appendI32(10); appendI32(9); appendI32(100); appendStr("Beta");
        // Row 3: duplicate ID=20, GroupID=99, Tag=999, Name="DupTwenty"
        appendI32(20); appendI32(99); appendI32(999); appendStr("DupTwenty");

        CMemoryStream memStream(&dnt[0], static_cast<int>(dnt.size()));
        std::vector<CStream*> streams;
        streams.push_back(&memStream);

        CDNTableFile tbl;
        char invLabel[] = "_GroupID";
        tbl.SetGenerationInverseLabel(invLabel);
        bool loaded = tbl.Load(streams, false);

        std::vector<int> group7;
        int group7Cnt = tbl.GetItemIDListFromField("_GroupID", 7, group7);
        std::vector<int> tag100;
        int tag100Cnt = tbl.GetItemIDListFromField("_Tag", 100, tag100);
        int byName = tbl.GetItemIDFromField("_Name", "Beta");
        int byTag  = tbl.GetItemIDFromField("_Tag", 200);

        check(loaded && tbl.GetItemCount() == 3 &&
              tbl.GetItemID(0) == 30 && tbl.GetItemID(1) == 20 && tbl.GetItemID(2) == 10 &&
              std::string(tbl.GetFieldFromLablePtr(20, "_Name")->GetString()) == "FirstTwenty",
              "CDNTableFile sorted-vector PK lookup preserves order & first occurrence on duplicate IDs");

        check(group7Cnt == 2 && group7.size() == 2 && group7[0] == 30 && group7[1] == 20 &&
              tag100Cnt == 2 && tag100.size() == 2 && tag100[0] == 30 && tag100[1] == 10 &&
              byName == 10 && byTag == 20,
              "CDNTableFile supports both sparse inverse indexes and lock-free fallback scans");
    }

    // 3e. 32-bit DWORD tick wraparound invariant (LP64 safety: must use UINT_MAX, not ULONG_MAX)
    {
        DWORD oldTick = 0xFFFFFFF0u;
        DWORD curTick = 0x00000010u;
        DWORD elapsed = (curTick >= oldTick) ? (curTick - oldTick) : (UINT_MAX - oldTick + curTick);
        check(elapsed == 0x1Fu, "32-bit DWORD tick wraparound uses UINT_MAX cleanly on LP64");
    }

    // 3f. CTimeSet NULL SQL date (0-0-0) must return MSVC sentinel -1 (prevents 0-0-0 2nd password popup)
    {
        CTimeSet nullDate(0, 0, 0, 0, 0, 0);
        CTimeSet validDate(2026, 12, 18, 8, 0, 0);
        check(nullDate.GetTimeT64_LC() == static_cast<__time64_t>(-1) &&
              nullDate.GetTimeT64_GM() == static_cast<__time64_t>(-1) &&
              validDate.GetTimeT64_LC() > 0 && validDate.GetTimeT64_GM() > 0,
              "CTimeSet returns -1 for all-zero/pre-1970 SQL NULL dates (MSVC CRT parity)");
    }

    // 3g. CMultiSmartPtrBase multi-inheritance / virtual-base construction safety under Itanium ABI (CDnWorldProp / CDnActor)
    {
        CMultiRoom room(1);
        CMultiSmartPtr<TestMultiSmartPtrInternal::DummyMultiProp> hProp;
        CMultiSmartPtr<TestMultiSmartPtrInternal::DummyMultiActor> hActor;
        check(!hProp && static_cast<TestMultiSmartPtrInternal::DummyMultiProp*>(hProp) == NULL,
              "CMultiSmartPtr default-constructed null handle evaluates safely without dereference");
        {
            TestMultiSmartPtrInternal::DummyMultiProp prop(&room);
            hProp = prop.GetMySmartPtr();
            check(!(!hProp) &&
                  static_cast<TestMultiSmartPtrInternal::DummyMultiProp*>(hProp) == &prop &&
                  hProp.GetRoom() == &room &&
                  hProp.GetRoomID() == 1 &&
                  hProp->GetRoom() == &room &&
                  hProp->propTag == 42 &&
                  hProp->GetPad() == 0x12345678,
                  "CMultiSmartPtrBase constructs safely as non-first polymorphic base (CDnWorldProp ABI)");

            TestMultiSmartPtrInternal::DummyMultiActor actor(&room);
            hActor = actor.GetMySmartPtr();
            check(!(!hActor) &&
                  static_cast<TestMultiSmartPtrInternal::DummyMultiActor*>(hActor) == &actor &&
                  hActor.GetRoom() == &room &&
                  hActor->GetRoom() == &room &&
                  hActor->actorTag == 99 &&
                  hActor->stateA == 7,
                  "CMultiSmartPtrBase constructs safely with multiple virtual bases (CDnActor ABI)");
        }
        check(!hProp && static_cast<TestMultiSmartPtrInternal::DummyMultiProp*>(hProp) == NULL &&
              !hActor && static_cast<TestMultiSmartPtrInternal::DummyMultiActor*>(hActor) == NULL,
              "CMultiSmartPtr handles automatically invalidate after object destruction");
    }

    // 3h. SetBitFlag / GetBitFlag unsigned-safe MSB-first bit layout across all 32 bits (cash equipment & helmet hide flags)
    {
        char bits[4] = { 0, 0, 0, 0 };
        bool bitOk = true;
        // Toggle every bit 0..31 individually (includes CASHEQUIP_WEAPON1=13, CASHEQUIP_WEAPON2=14, HIDEHELMET=31)
        for (int b = 0; b < 32; ++b)
        {
            SetBitFlag(bits, b, true);
            for (int j = 0; j < 32; ++j)
            {
                if (GetBitFlag(bits, j) != (j == b)) { bitOk = false; break; }
            }
            SetBitFlag(bits, b, false);
            if (GetBitFlag(bits, b)) { bitOk = false; break; }
            if (!bitOk) break;
        }
        // Verify MSB-first byte layout matches Dragon Nest client protocol (bit 0 -> 0x80, bit 7 -> 0x01, bit 13 -> byte1 0x04)
        SetBitFlag(bits, 0, true);
        SetBitFlag(bits, 13, true);
        SetBitFlag(bits, 14, true);
        SetBitFlag(bits, 31, true);
        bool layoutOk = (static_cast<unsigned char>(bits[0]) == 0x80u) &&
                        (static_cast<unsigned char>(bits[1]) == 0x06u) &&
                        (static_cast<unsigned char>(bits[2]) == 0x00u) &&
                        (static_cast<unsigned char>(bits[3]) == 0x01u);
        check(bitOk && layoutOk, "SetBitFlag / GetBitFlag operate cleanly across all 32 bits with MSB-first layout");
    }

#if !defined(_WIN32)
    // 4. Case-insensitive path resolution on Linux (ext4 / GameRes paths)
    {
        char rootBuf[128] = { 0 };
        std::snprintf(rootBuf, sizeof(rootBuf), "/tmp/irine_ci_test_%d", static_cast<int>(::getpid()));
        std::string root = rootBuf;
        std::string dir1 = root + "/GameRes";
        std::string dir2 = dir1 + "/Resource";
        std::string dir3 = dir2 + "/Ext";
        std::string realFile = dir3 + "/SampleTable.dnt";

        ::mkdir(root.c_str(), 0755);
        ::mkdir(dir1.c_str(), 0755);
        ::mkdir(dir2.c_str(), 0755);
        ::mkdir(dir3.c_str(), 0755);
        FILE* wf = std::fopen(realFile.c_str(), "wb");
        if (wf) { std::fputs("IRINE_OK", wf); std::fclose(wf); }

        std::string mixedQuery = root + "\\gameres\\RESOURCE\\ext\\sampletable.dnt";
        std::string resolved = Irine::Platform::ResolveCaseInsensitivePath(mixedQuery, false);
        check(resolved == realFile,
              "ResolveCaseInsensitivePath maps mixed-case backslash GameRes path on Linux");

        FILE* rf = nullptr;
        errno_t ferc = fopen_s(&rf, mixedQuery.c_str(), "rb");
        char readBuf[16] = { 0 };
        if (rf) { std::fread(readBuf, 1, 8, rf); std::fclose(rf); }
        check(ferc == 0 && std::string(readBuf) == "IRINE_OK",
              "fopen_s opens mixed-case backslash GameRes file on Linux");

        ::unlink(realFile.c_str());
        ::rmdir(dir3.c_str());
        ::rmdir(dir2.c_str());
        ::rmdir(dir1.c_str());
        ::rmdir(root.c_str());
    }

    // 5. MSVC-compatible sscanf_s / swscanf_s with extra buffer-size arguments (CTimeSet / DnGameTask / DNFieldData)
    {
        char y[5] = { 0 }, mo[3] = { 0 }, d[3] = { 0 }, h[3] = { 0 }, mi[3] = { 0 };
        int n1 = sscanf_s("202612180530", "%4s%2s%2s%2s%2s",
            y, static_cast<unsigned int>(sizeof(y)),
            mo, static_cast<unsigned int>(sizeof(mo)),
            d, static_cast<unsigned int>(sizeof(d)),
            h, static_cast<unsigned int>(sizeof(h)),
            mi, static_cast<unsigned int>(sizeof(mi)));
        check(n1 == 5 && std::string(y) == "2026" && std::string(mo) == "12" &&
              std::string(d) == "18" && std::string(h) == "05" && std::string(mi) == "30",
              "sscanf_s parses CTimeSet YYYYMMDDHHMM format with MSVC buffer-size args safely");

        char area[32] = { 0 };
        int monsterId = 0;
        int n2 = sscanf_s("MonsterArea_Boss 40123", "%s %d", area, static_cast<unsigned int>(sizeof(area)), &monsterId);
        check(n2 == 2 && std::string(area) == "MonsterArea_Boss" && monsterId == 40123,
              "sscanf_s parses '%s %d' with buffer-size argument before integer output");

        char tiny[4] = { 0 };
        int n3 = sscanf_s("LongTokenName", "%s", tiny, static_cast<unsigned int>(sizeof(tiny)));
        check(n3 == 1 && std::string(tiny) == "Lon",
              "sscanf_s clamps %s output cleanly to caller buffer size");
    }

    // 6. MultiByteToWideChar partial-copy Win32 parity + _wsplitpath_s/_snwprintf_s Talk XML path extraction
    {
        const char* sample = "n125_lily.xml";
        WCHAR partialBuf[64] = { 0 };
        int rcExactLen = MultiByteToWideChar(CP_ACP, 0, sample, -1, partialBuf, static_cast<int>(std::strlen(sample)));
        check(rcExactLen == 0 && std::wstring(partialBuf) == L"n125_lily.xml",
              "MultiByteToWideChar matches Win32 partial copy when cchWideChar == strlen(src)");

        WCHAR fullPath[2048] = { 0 };
        const char* linuxPath = "/srv/irine/GameRes/Resource/script/talk_npc/n125_lily.xml";
        int rcFull = MultiByteToWideChar(CP_ACP, 0, linuxPath, -1, fullPath, _countof(fullPath));
        WCHAR fname[MAX_PATH] = { 0 };
        WCHAR fext[MAX_PATH] = { 0 };
        errno_t spRc = _wsplitpath_s(fullPath, NULL, 0, NULL, 0, fname, _countof(fname), fext, _countof(fext));
        _snwprintf_s(fullPath, _countof(fullPath), L"%s%s", fname, fext);
        check(rcFull > 0 && spRc == 0 && std::wstring(fullPath) == L"n125_lily.xml",
              "ReadTalkFile path conversion + _wsplitpath_s + _snwprintf_s extracts Talk XML basename");
    }
#endif

    // 7. Compile-time Level Cap feature guards (DNLevelCap.h)
    {
        check(IRINE_LEVEL_CAP == 60, "IRINE_LEVEL_CAP defaults to 60");
#if defined(CAP_60)
        check(IRINE_CAP_EQ(60) && IRINE_CAP_AT_LEAST(60) && !IRINE_CAP_AT_LEAST(70),
              "CAP_60 macro and IRINE_CAP_* predicates evaluate accurately");
        check(IRINE_FEATURE_WELLSPRING == 1 &&
              IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH == 1 &&
              IRINE_FEATURE_PREFIX_POTENTIAL == 1 &&
              IRINE_FEATURE_TALISMAN_GAMEPLAY == 0 &&
              IRINE_FEATURE_DRAGON_JADE_GAMEPLAY == 0,
              "CAP_60 isolates Cap 60 Wellsprings/Crests ON and Cap 70 Talismans/Dragon Jades OFF");
#else
        check(IRINE_LEVEL_CAP >= 40 && IRINE_LEVEL_CAP <= 90,
              "IRINE_LEVEL_CAP is within supported Dragon Nest cap bounds");
#endif
    }

    // 8. GM / Developer title & [GM]/[Dev] display-name fallback helpers (DNStaffIdentity.h)
    {
        using namespace Irine::StaffIdentity;
        check(ClassifyAccountLevel(0) == StaffRole::None &&
              ClassifyAccountLevel(10) == StaffRole::GM &&
              ClassifyAccountLevel(30) == StaffRole::GM &&
              ClassifyAccountLevel(99) == StaffRole::GM &&
              ClassifyAccountLevel(100) == StaffRole::Developer &&
              ClassifyAccountLevel(110) == StaffRole::None,
              "StaffIdentity::ClassifyAccountLevel maps Player/GM/Developer/DWC cleanly");

        WCHAR dispBuf[17] = { 0 };
        // GM with existing [GM] title keeps clean character name (overhead title handles badge)
        FormatStaffDisplayName(L"Aria", 99, true, dispBuf, _countof(dispBuf));
        check(std::wstring(dispBuf) == L"Aria",
              "StaffIdentity keeps raw character name when matching appellation title exists");

        // GM without title gets "[GM] " prefix
        FormatStaffDisplayName(L"Aria", 99, false, dispBuf, _countof(dispBuf));
        check(std::wstring(dispBuf) == L"[GM] Aria",
              "StaffIdentity prepends [GM] when GM title is absent");

        // Developer without [Dev] title gets "[Dev] " prefix, safely clamped to 16 WCHARs (NAMELENMAX - 1)
        FormatStaffDisplayName(L"VeryLongDeveloperName", 100, false, dispBuf, _countof(dispBuf));
        check(std::wstring(dispBuf) == L"[Dev] VeryLongDe" && std::wcslen(dispBuf) == 16,
              "StaffIdentity prepends [Dev] and clamps safely to NAMELENMAX - 1 (16 WCHARs)");

        // Already-prefixed name is not double-prefixed
        FormatStaffDisplayName(L"[Dev] Boss", 100, false, dispBuf, _countof(dispBuf));
        check(std::wstring(dispBuf) == L"[Dev] Boss",
              "StaffIdentity avoids double-prefixing already-tagged names");

        // StripStaffNamePrefix recovers raw DB name for whispers/invites/lookups
        check(std::wstring(StripStaffNamePrefix(L"[Dev] Moonlord")) == L"Moonlord" &&
              std::wstring(StripStaffNamePrefix(L"[GM] Admin")) == L"Admin" &&
              std::wstring(StripStaffNamePrefix(L"NormalPlayer")) == L"NormalPlayer",
              "StaffIdentity::StripStaffNamePrefix cleanly recovers underlying DB character name");

        check(IsGMTitleName(L"[GM]") && !IsGMTitleName(L"[RGM]") &&
              IsDevTitleName(L"[Dev]") && IsDevTitleName(L"Developer") && !IsDevTitleName(L"[GM]"),
              "StaffIdentity title matchers accurately distinguish [GM] vs [Dev] appellations");
    }

    // 9. Stage / Time-Attack countdown timer 64-bit elapsed precision at 2026 Unix timestamps
    {
        auto computeRemainCentis = [](int nTotalSec, int64_t tStartSec, int nStartMs, int64_t tNowSec, int nNowMs,
                                      int& outMin, int& outSec, int& outCenti) {
            double dElapsed = static_cast<double>(tNowSec - tStartSec)
                            + (static_cast<double>(nNowMs) / 1000.0 - static_cast<double>(nStartMs) / 1000.0);
            if (dElapsed < 0.0) dElapsed = 0.0;
            double dRemain = static_cast<double>(nTotalSec) - dElapsed;
            float fRemain = (dRemain > 0.0) ? static_cast<float>(dRemain) : 0.0f;
            int nTotalCentis = (fRemain > 0.0f) ? static_cast<int>(static_cast<double>(fRemain) * 100.0 + 0.5) : 0;
            outMin = nTotalCentis / 6000;
            outSec = (nTotalCentis / 100) % 60;
            outCenti = nTotalCentis % 100;
        };

        const int64_t tEpoch2026 = 1797639103LL;
        int m = 0, s = 0, c = 0;

        // 0.00s elapsed from 30:00 -> 30:00:00 (centiseconds never 100)
        computeRemainCentis(1800, tEpoch2026, 400, tEpoch2026, 400, m, s, c);
        check(m == 30 && s == 0 && c == 0, "Stage timer starts cleanly at 30:00:00");

        // 1.37s elapsed -> 29:58:63 (would freeze at 30:00 under legacy 32-bit float epoch cast!)
        computeRemainCentis(1800, tEpoch2026, 400, tEpoch2026 + 1, 770, m, s, c);
        check(m == 29 && s == 58 && c == 63,
              "Stage timer counts down smoothly at 1s/1cs granularity at 2026 Unix timestamps");

        // 167.40s elapsed -> 27:12:60 (exact scenario from Hardcore Nest timer report)
        computeRemainCentis(1800, tEpoch2026, 400, tEpoch2026 + 167, 800, m, s, c);
        check(m == 27 && s == 12 && c == 60,
              "Stage timer tracks multi-minute elapsed intervals without 128s float quantization jumps");

        // Past expiration -> clamped cleanly to 00:00:00
        computeRemainCentis(1800, tEpoch2026, 400, tEpoch2026 + 2000, 0, m, s, c);
        check(m == 0 && s == 0 && c == 0, "Stage timer clamps cleanly to 00:00:00 after expiration");
    }

    // 10. GCC loop-unswitching switch-in-loop miscompilation guard (-fno-unswitch-loops, PR 117100 / PR 109934)
    {
        using namespace TestMissionUnswitchInternal;
        Harness h;
        h.guildWarActive = true;
        h.targetCount = 2;

        h.storage.DailyMission[0].nMissionID = 54;
        h.storage.DailyMission[0].nCounter = 0;
        h.storage.WeeklyMission[0].nMissionID = 275;
        h.storage.WeeklyMission[0].nCounter = 0;
        h.storage.MonthlyMission[0].nMissionID = 890;
        h.storage.MonthlyMission[0].nCounter = 0;

        h.lists[Daily].push_back(0);
        h.lists[Weekly].push_back(0);
        h.lists[Monthly].push_back(0);

        // Pass 1: increment counters without achieving yet (must keep Daily/Weekly/Monthly isolated)
        h.RunCheck();
        bool pass1Ok = (h.storage.DailyMission[0].nCounter == 1) &&
                       (h.storage.WeeklyMission[0].nCounter == 1) &&
                       (h.storage.MonthlyMission[0].nCounter == 1) &&
                       (h.queries.size() == 3) &&
                       (h.queries[0].typeCode == 1 && h.queries[0].missionId == 54  && h.queries[0].counter == 1) &&
                       (h.queries[1].typeCode == 2 && h.queries[1].missionId == 275 && h.queries[1].counter == 1) &&
                       (h.queries[2].typeCode == 8 && h.queries[2].missionId == 890 && h.queries[2].counter == 1);
        check(pass1Ok, "Switch-in-loop mission dispatch isolates Daily, Weekly, and Monthly slots (GCC PR 117100 guard)");

        // Pass 2: achieve all three (must also trigger OnDailyMissionClear and OnWeeklyMissionClear events)
        h.queries.clear();
        h.RunCheck();
        bool pass2Ok = h.storage.DailyMission[0].bAchieve &&
                       h.storage.WeeklyMission[0].bAchieve &&
                       h.storage.MonthlyMission[0].bAchieve &&
                       (h.firedEvents.size() == 2 && h.firedEvents[0] == 55 && h.firedEvents[1] == 56);
        check(pass2Ok, "Switch-in-loop mission achieve preserves Daily/Weekly clear events under Release optimization");
    }

    // 11. Inventory sort permutation race regression (SC_PICKUP / SC_REMOVEITEM mid-sort)
    {
        struct MockItem {
            int id;
            int slot;
            int count;
        };
        struct MockSlotEntry {
            BYTE cCurrent;
            BYTE cNew;
        };

        // 11a. Stackable SC_PICKUP replaces CDnItem* in-place while CS_SORTINVENTORY is in flight
        {
            MockItem itemA = { 101, 2, 1 };
            MockItem itemB_old = { 202, 5, 3 };
            MockItem itemB_new = { 202, 5, 4 }; // Replaces itemB_old after SC_PICKUP stacks onto slot 5

            std::map<int, MockItem*> inv;
            inv[2] = &itemA;
            inv[5] = &itemB_old;

            MockSlotEntry perm[2] = { { 5, 0 }, { 2, 1 } };

            // Simulate SC_PICKUP arriving before SC_SORTINVENTORY(ERROR_NONE)
            inv[5] = &itemB_new;

            int resetCalls = 0;
            bool ok = IrineInventorySort::ApplySortPermutation(
                inv, perm, 2, 0, 150,
                [&resetCalls](MockItem*) { ++resetCalls; },
                [](MockItem* p, int newSlot) { p->slot = newSlot; });

            check(ok && resetCalls == 2 &&
                  inv.size() == 2 &&
                  inv[0] == &itemB_new && itemB_new.slot == 0 && itemB_new.count == 4 &&
                  inv[1] == &itemA && itemA.slot == 1,
                  "ApplySortPermutation handles in-place SC_PICKUP pointer replacement without UAF or false failure");
        }

        // 11b. SC_REMOVEITEM frees a slot mid-sort; ApplySortPermutation leaves new slot empty instead of re-inserting freed pointer
        {
            MockItem itemA = { 101, 4, 1 };
            std::map<int, MockItem*> inv;
            inv[4] = &itemA; // Slot 7 was removed before SC_SORTINVENTORY(ERROR_NONE)

            MockSlotEntry perm[2] = { { 4, 0 }, { 7, 1 } };

            int resetCalls = 0;
            bool ok = IrineInventorySort::ApplySortPermutation(
                inv, perm, 2, 0, 150,
                [&resetCalls](MockItem*) { ++resetCalls; },
                [](MockItem* p, int newSlot) { p->slot = newSlot; });

            check(ok && resetCalls == 1 &&
                  inv.size() == 1 &&
                  inv.count(0) == 1 && inv[0] == &itemA && itemA.slot == 0 &&
                  inv.count(1) == 0,
                  "ApplySortPermutation handles mid-sort item deletion without reviving dangling pointers");
        }

        // 11c. Unmapped live item in sorted partition fails cleanly without mutating inventory or UI
        {
            MockItem itemA = { 101, 2, 1 };
            MockItem itemUnexpected = { 303, 9, 1 };
            std::map<int, MockItem*> inv;
            inv[2] = &itemA;
            inv[9] = &itemUnexpected;

            MockSlotEntry perm[1] = { { 2, 0 } };
            int resetCalls = 0;
            int placeCalls = 0;
            bool ok = IrineInventorySort::ApplySortPermutation(
                inv, perm, 1, 0, 150,
                [&resetCalls](MockItem*) { ++resetCalls; },
                [&placeCalls](MockItem* p, int newSlot) { ++placeCalls; p->slot = newSlot; });

            check(!ok && resetCalls == 0 && placeCalls == 0 &&
                  inv.size() == 2 && inv[2] == &itemA && inv[9] == &itemUnexpected,
                  "ApplySortPermutation rejects unmapped live slots without mutating inventory");
        }

        // 11d. Partition isolation: sorting normal inventory [0, 150) preserves period inventory [150, 180)
        {
            MockItem normalItem = { 101, 3, 1 };
            MockItem periodItem = { 404, 155, 2 };
            std::map<int, MockItem*> inv;
            inv[3] = &normalItem;
            inv[155] = &periodItem;

            MockSlotEntry perm[1] = { { 3, 0 } };
            int resetCalls = 0;
            bool ok = IrineInventorySort::ApplySortPermutation(
                inv, perm, 1, 0, 150,
                [&resetCalls](MockItem*) { ++resetCalls; },
                [](MockItem* p, int newSlot) { p->slot = newSlot; });

            check(ok && resetCalls == 1 &&
                  inv.size() == 2 &&
                  inv[0] == &normalItem && normalItem.slot == 0 &&
                  inv[155] == &periodItem && periodItem.slot == 155,
                  "ApplySortPermutation preserves untouched slots outside the sorted partition");
        }
    }

    // 12. State effect 178 (Holy Shield, skill 3501) value parsing
    {
        const int blowEnd = 315;
        IrineAddStateOnHit::Info info;

        bool ok = IrineAddStateOnHit::Parse("[-1;-1;0;0;100;0;0;0][140/0.40]", blowEnd, info);
        check(ok && std::fabs(info.fRate - 1.0f) < 1e-6f && info.nBlowIndex == 140 &&
              info.nDurationTime == 0 && info.nMaxTriggerCount == 0 && info.strParam == "0.40",
              "AddStateOnHit parses the 8-field PvE Holy Shield value");

        ok = IrineAddStateOnHit::Parse("[-1;-1;0;0;100;0;10;0][140/0.60]", blowEnd, info);
        check(ok && info.nBlowIndex == 140 && info.nMaxTriggerCount == 10 && info.strParam == "0.60",
              "AddStateOnHit parses the 8-field PvP Holy Shield value with its trigger limit");

        ok = IrineAddStateOnHit::Parse("[0.5;58;3000][0.1]", blowEnd, info);
        check(ok && std::fabs(info.fRate - 0.5f) < 1e-6f && info.nBlowIndex == 58 &&
              info.nDurationTime == 3000 && info.nMaxTriggerCount == 0 && info.strParam == "0.1",
              "AddStateOnHit still parses the 3-field value");

        const char* invalidValues[] = {
            NULL, "", "0", "[0.5;58;3000]", "[1;2][3]", "[1;2;3;4][140/0.40]",
            "[-1;-1;0;0;100;0;0;0][0.40]", "[-1;-1;0;0;100;0;0;0][0/0.40]",
            "[-1;-1;0;0;100;0;0;0][315/0.40]", "[1;-5;0][1]", "[1;1702065440;0][1]"
        };
        bool allRejected = true;
        for (size_t i = 0; i < sizeof(invalidValues) / sizeof(invalidValues[0]); ++i)
        {
            info.fRate = 1.0f;
            info.nBlowIndex = 140;
            if (IrineAddStateOnHit::Parse(invalidValues[i], blowEnd, info) ||
                info.fRate != 0.0f || info.nBlowIndex != 0 || info.nDurationTime != 0 ||
                info.nMaxTriggerCount != 0 || !info.strParam.empty())
                allRejected = false;
        }
        check(allRejected, "AddStateOnHit rejects unreadable values and leaves no state effect set");
    }

    return failures;
}
