// NV Destruction: breakable open-air cover for Fallout: New Vegas (xNVSE plugin). The design: ../DESIGN.md, ../tech/*.md,
// the decisions D1-D13 (DESIGN.md 8), the audit ../audit/. Needs only xNVSE.
//
// Game facts are from FalloutNV.exe 1.4.0.525 and the FNV decomp. No code from xNVSE or other mods is used; only the
// plugin interface's layout.
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "game.h"
#include "game_damage.h"
#include "game_rays.h"
#ifdef NVD_TESTBUS
#include "harness/modlab.h"  // the shared lab harness (not in this repository), test builds only: never in what players get
#endif

struct PluginInfo
{
    UInt32 infoVersion;
    const char* name;
    UInt32 version;
};
struct NVSEInterface
{
    UInt32 nvseVersion;
    UInt32 runtimeVersion;
    UInt32 editorVersion;
    UInt32 isEditor;
    bool (*RegisterCommand)(void* info);
    void (*SetOpcodeBase)(UInt32 opcode);
    void* (*QueryInterface)(UInt32 id);
    UInt32 (*GetPluginHandle)();
    bool (*RegisterTypedCommand)(void* info, int retnType);
    const char* (*GetRuntimeDirectory)();
    UInt32 isNogore;
};
struct NVSEMessage
{
    const char* sender;
    UInt32 type;
    UInt32 dataLen;
    void* data;
};
struct NVSEMessagingInterface
{
    UInt32 version;
    bool (*RegisterListener)(UInt32 listener, const char* sender, void (*handler)(NVSEMessage*));
    bool (*Dispatch)(UInt32 sender, UInt32 type, void* data, UInt32 len, const char* receiver);
};
struct NVSEConsoleInterface
{
    UInt32 version;
    bool (*RunScriptLine)(const char* buf, void* object);
    bool (*RunScriptLine2)(const char* buf, void* callingRefr, bool suppressOutput);
};
enum
{
    kInterface_Console = 1,
    kInterface_Messaging = 2,
    kMessage_PostLoad = 0,
    kMessage_ExitToMainMenu = 2,
    kMessage_PreLoadGame = 6,
    kMessage_NewGame = 14,
    kMessage_DeferredInit = 18,
    kMessage_MainGameLoop = 20,
    kMessage_OnRefSet3D = 26,
};
const UInt32 kRuntime_1_4_0_525 = 0x040020D0;
const UInt32 kPluginVersion = 100;               // 1.0.0 (xNVSE shows "version 100")
const char* const kVersion = "1.0.0";

namespace {
std::string g_dir;
FILE* g_log = nullptr;
UInt32 g_handle = 0;
NVSEMessagingInterface* g_messaging = nullptr;
bool g_testRun = false, g_testBus = false;
unsigned long g_mainThread = 0;
std::string g_testFile;
std::string PluginDir() { return g_dir + "Data\\NVSE\\Plugins\\"; }
std::string Ini() { return PluginDir() + "NVDestruction.ini"; }
bool IniBool(const char* s, const char* k, bool d) { return GetPrivateProfileIntA(s, k, d ? 1 : 0, Ini().c_str()) != 0; }
float IniFloat(const char* s, const char* k, float d)
{
    char b[64] = {};
    GetPrivateProfileStringA(s, k, "", b, sizeof b, Ini().c_str());
    return b[0] ? (float)atof(b) : d;
}
}  // namespace

void dmg::Log(const char* fmt, ...)
{
    if (!g_log)
        return;
    va_list a;
    va_start(a, fmt);
    std::vfprintf(g_log, fmt, a);
    va_end(a);
    std::fputc('\n', g_log);
    static double s_slow = 0;
    if (s_slow > 0)
    {
        std::fprintf(g_log, "(the line before took %.0f ms to write to the disk)\n", s_slow);
        s_slow = 0;
    }
    double t0 = dmg::NowMs();
    std::fflush(g_log);
    double t = dmg::NowMs() - t0;
    if (t > 50)
        s_slow = t;
}
using dmg::Log;

// ---------------------------------------------------------------------------------------------------
// Hooks: each replaces an 8-byte `mov eax,[edx+0x144]; call eax` with a call to a stub that passes the caller's frame.

extern "C" void __fastcall NvdRoundFast(void* ref, uintptr_t frame, float damage, int flag)
{
    void** vt = *(void***)ref;
    ((void(__thiscall*)(void*, float, int))vt[0x144 / 4])(ref, damage, flag);  // vanilla first
    const dmg::Hit* h = *(const dmg::Hit**)(frame - 0x1C);
    void* proj = *(void**)(frame - 0x58);
    static int s_raw = 0;
    if (dmg::L.logHits && s_raw++ < 20)
        Log("H1 ref %p frame %08X hit %p proj %p damage %.1f thread %lu", ref, (unsigned)frame, (void*)h, proj, (double)damage,
            (unsigned long)GetCurrentThreadId());
    dmg::OnRound(ref, h, proj);
}
extern "C" void __fastcall NvdBlastFast(void* ref, uintptr_t frame, float damage, int flag)
{
    void** vt = *(void***)ref;
    ((void(__thiscall*)(void*, float, int))vt[0x144 / 4])(ref, damage, flag);
    void* explosion = *(void**)(frame - 0xE4);
    dmg::OnBlast(ref, explosion);
}
// Each explosion gathers the bodies near it once (0x009AE6E0 calls 0x009AFEF0 at 0x009AE764, the explosion in ecx):
// after it, our pieces get their push (game_pieces.h PushPieces).
UInt32 g_gatherNext = 0x009AFEF0;
void __fastcall NvdGather(void* explosion, void*)
{
    ((void(__thiscall*)(void*))g_gatherNext)(explosion);
    dmg::PushPieces(explosion);
}
// H7 (Q2, the creator 17 Dec): the player's melee swing at an object. 0x008AE660 (reached from the attack 0x00899200
// only for the player, when no actor was found) asks the hit ref's vtable +0x224 at 0x008AFAED (`mov eax,[edx+0x224];
// call eax`: 0x005725B0 for refs, true only for placed projectiles; then weapons lying around) before DamageObject.
// Vanilla first, its answer kept; then ours. Its frame: the ref [ebp-0x78], the actor [ebp-0x18], the equipped item
// [ebp-0x38] and its weapon [ebp-0x40] (fists when nothing is equipped), the attack's animation group type [ebp-0x98]
// (set when an item is equipped; power attacks are 92-101), the hit point [ebp-0x11C..-0x114], its material [ebp-0x148].
extern "C" bool __fastcall NvdMeleeFast(void* ref, uintptr_t frame)
{
    void** vt = *(void***)ref;
    bool vanilla = ((bool(__thiscall*)(void*))vt[0x224 / 4])(ref);
    void* actor = *(void**)(frame - 0x18);
    void* equipped = *(void**)(frame - 0x38);
    void* weap = *(void**)(frame - 0x40);
    int group = equipped ? *(int*)(frame - 0x98) : 0;
    float pos[3] = {*(float*)(frame - 0x11C), *(float*)(frame - 0x118), *(float*)(frame - 0x114)};
    dmg::OnSwing(ref, actor, weap, group >= 92 && group <= 101, pos, *(int*)(frame - 0x148));
    return vanilla;
}
extern "C" void NvdRoundStub();
extern "C" void NvdBlastStub();
extern "C" void NvdMeleeStub();
asm(".globl _NvdRoundStub\n_NvdRoundStub:\n  movl %ebp, %edx\n  jmp @NvdRoundFast@16\n"
    ".globl _NvdBlastStub\n_NvdBlastStub:\n  movl %ebp, %edx\n  jmp @NvdBlastFast@16\n"
    ".globl _NvdMeleeStub\n_NvdMeleeStub:\n  movl %ebp, %edx\n  jmp @NvdMeleeFast@8\n");

namespace {
const uint8_t kDamageCall[8] = {0x8B, 0x82, 0x44, 0x01, 0x00, 0x00, 0xFF, 0xD0};

const uint8_t kGateCall[8] = {0x8B, 0x82, 0x24, 0x02, 0x00, 0x00, 0xFF, 0xD0};  // mov eax,[edx+0x224]; call eax

bool Patch8(UInt32 site, void* stub, const uint8_t* want = kDamageCall)
{
    uint8_t* b = (uint8_t*)(uintptr_t)site;
    if (std::memcmp(b, want, 8) != 0)
    {
        Log("hook %08X: not the bytes we know (another plugin?): left alone", site);
        return false;
    }
    DWORD old;
    VirtualProtect(b, 8, PAGE_EXECUTE_READWRITE, &old);
    b[0] = 0xE8;
    *(int32_t*)(b + 1) = (int32_t)((UInt32)(uintptr_t)stub - (site + 5));
    b[5] = b[6] = b[7] = 0x90;
    VirtualProtect(b, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), b, 8);
    return true;
}

UInt32 WriteCall(UInt32 site, void* fn)
{
    uint8_t* b = (uint8_t*)(uintptr_t)site;
    if (b[0] != 0xE8)
        return 0;
    UInt32 before = site + 5 + *(int32_t*)(b + 1);
    DWORD old;
    VirtualProtect(b, 5, PAGE_EXECUTE_READWRITE, &old);
    *(int32_t*)(b + 1) = (int32_t)((UInt32)(uintptr_t)fn - (site + 5));
    VirtualProtect(b, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), b, 5);
    return before;
}

bool g_on = false;

void Start()
{
    if (!IniBool("General", "bEnabled", true))
    {
        Log("off in the INI");
        return;
    }
    dmg::L.rims = IniBool("Look", "bRims", true);
    dmg::L.ragged = IniBool("Look", "bRagged", true);
    dmg::L.collapseShake = IniBool("Look", "bCollapseShake", true);
    dmg::L.logHits = IniBool("Log", "bHits", false);
    dmg::L.newShape = IniBool("Look", "bNewShapeOnCut", dmg::L.newShape);
    dmg::L.cavitiesAfter = IniBool("Look", "bCavitiesAfter", dmg::L.cavitiesAfter);  // nv-visuals patch 19
    dmg::L.tiles = IniBool("Look", "bTiles", dmg::L.tiles);  // nv-visuals patch 16
    dmg::L.vehicleOpenings = IniBool("Rules", "bVehicleOpenings", dmg::L.vehicleOpenings);  // nv-visuals patch 17
    dmg::L.posts = IniBool("Rules", "bPosts", dmg::L.posts);                                // nv-visuals patch 17
    dmg::L.woodLumps = IniBool("Rules", "bWoodLumps", dmg::L.woodLumps);                    // D21
    dmg::L.sheetHoles = IniBool("Rules", "bSheetHoles", dmg::L.sheetHoles);                 // nv-visuals patch 20
    dmg::L.skipFarBlasts = IniBool("Rules", "bSkipFarBlasts", dmg::L.skipFarBlasts);        // nv-visuals patch 17
    nvd::WoodBlastReach() = IniFloat("Rules", "fWoodBlastReach", 1.5f);                     // nv-visuals patch 17
    nvd::WoodBlastRadius() = IniFloat("Rules", "fWoodBlastRadius", 0.33f);                   // nv-visuals patch 17
    dmg::L.backgroundCuts = IniBool("General", "bBackgroundCuts", dmg::L.backgroundCuts);
    dmg::L.wreck = IniFloat("Rules", "fWrecked", dmg::L.wreck);
    nvd::SupportSplinter() = IniFloat("Rules", "fSplinter", nvd::SupportSplinter());  // nv-visuals patch 10
    dmg::L.pieces = IniBool("Rules", "bPieces", dmg::L.pieces);
    dmg::L.blastPush = IniBool("Rules", "bBlastPush", dmg::L.blastPush);
    dmg::L.melee = IniBool("Rules", "bMelee", dmg::L.melee);
    dmg::L.continueRounds = IniBool("Rules", "bRoundsGoOn", true);
    dmg::L.lumpMax = IniFloat("Rules", "fLumpMax", dmg::L.lumpMax);
    dmg::L.rockMax = IniFloat("Rules", "fRockMax", dmg::L.rockMax);
    dmg::L.vehicleMax = IniFloat("Rules", "fVehicleMax", dmg::L.vehicleMax);
    dmg::L.sheetMax = IniFloat("Rules", "fSheetMax", dmg::L.sheetMax);
    dmg::L.sheetAcross = IniFloat("Rules", "fSheetAcross", dmg::L.sheetAcross);
    dmg::L.vehicles = IniBool("Rules", "bVehicles", dmg::L.vehicles);
    dmg::L.vehicleSheets = IniBool("Rules", "bVehicleSheets", dmg::L.vehicleSheets);  // nv-visuals patch 13
    dmg::L.vehicleSheetMax = IniFloat("Rules", "fVehicleSheetMax", dmg::L.vehicleSheetMax);
    dmg::L.crates = IniBool("Rules", "bCrates", dmg::L.crates);  // nv-visuals patch 14
    dmg::L.sheetShells = IniBool("Rules", "bSheetShells", dmg::L.sheetShells);  // nv-visuals patch 15
    dmg::L.crateBreak = IniFloat("Rules", "fCrateBreak", dmg::L.crateBreak);
    dmg::L.crateFaceBreak = IniFloat("Rules", "fCrateFaceBreak", dmg::L.crateFaceBreak);
    dmg::L.panelMax = IniFloat("Rules", "fPanelMax", dmg::L.panelMax);
    dmg::L.panelAcross = IniFloat("Rules", "fPanelAcross", dmg::L.panelAcross);
    dmg::g_ballistics = GetModuleHandleA("NVBallistics.dll") != nullptr;
    Log("NV Ballistics %s", dmg::g_ballistics ? "installed: it carries rounds through cover; we cut" : "not installed: we carry rounds through");
    dmg::LoadTables(PluginDir() + "NVDestruction\\");
    bool h1 = Patch8(0x009C1EC1, (void*)&NvdRoundStub);
    bool h2 = Patch8(0x009B08E9, (void*)&NvdBlastStub);
    dmg::g_nextSpawnCheck = (dmg::SpawnCheckFn)(uintptr_t)WriteCall(0x009BDDE9, (void*)&dmg::SpawnCheck);
    UInt32 was = WriteCall(0x009AE764, (void*)&NvdGather);
    if (was)
        g_gatherNext = was;  // another mod's hook there stays in the chain
    Log("blast push on pieces (0x009AE764): %s", was ? "on" : "FAILED");
    // game units to Havok's: the global 0x011C582C the pick's point setters multiply by (0x004A3E90)
    float toHavok = *(float*)0x011C582C;
    bool h5 = IniBool("Rules", "bRaysThroughHoles", true) && toHavok > 0.f && rays::Install(1.f / toHavok);
    Log("rays (H5, bhkWorld +0xC8): %s; Havok scale %.7f (1/%.5f)", h5 ? "on" : "off or FAILED", toHavok, 1.f / toHavok);
    bool h7 = dmg::L.melee && Patch8(0x008AFAED, (void*)&NvdMeleeStub, kGateCall);
    Log("melee (H7 0x008AFAED): %s", h7 ? "on" : dmg::L.melee ? "FAILED" : "off in the INI");
    g_on = h1 || h2;
    Log("hooks: rounds (H1 0x009C1EC1) %s, blasts (H2 0x009B08E9) %s, muzzle check (0x009BDDE9) %s", h1 ? "on" : "FAILED",
        h2 ? "on" : "FAILED", dmg::g_nextSpawnCheck ? "on" : "FAILED");
}

// ---------------------------------------------------------------------------------------------------
// Lab (test builds)
#ifdef NVD_TESTBUS
std::vector<UInt32> g_seen;  // statics whose 3D loaded, newest last

void Dump(void* av, int depth)
{
    if (!av || depth > 8)
        return;
    char pad[20] = {};
    for (int i = 0; i < depth && i < 9; ++i)
        pad[i * 2] = ' ', pad[i * 2 + 1] = ' ';
    void* coll = g::Collision(av);
    g::Xf w = g::World(av);
    if (g::IsKind(av, "NiGeometry"))
    {
        g::GeomInfo gi = g::Info(av);
        void* d = g::GeomData(av);
        modlab::Out("%s%s %p refs %u '%s' data %p (refs %u) verts %u flags %04X tris %u strips %d v %p n %p c %p t %p keep %02X world %.1f %.1f %.1f s %.2f",
                    pad, g::RttiName(av), av, *(UInt32*)((char*)av + 4), g::NodeName(av), d, d ? *(UInt32*)((char*)d + 4) : 0, gi.verts, gi.flags, gi.tris, gi.strips,
                    d ? *(void**)((char*)d + 0x20) : nullptr, d ? *(void**)((char*)d + 0x24) : nullptr,
                    d ? *(void**)((char*)d + 0x28) : nullptr, d ? *(void**)((char*)d + 0x2C) : nullptr,
                    d ? *(uint8_t*)((char*)d + 0x38) : 0, w.t[0], w.t[1], w.t[2], w.s);
        return;
    }
    modlab::Out("%s%s %p refs %u '%s' coll %s world %.1f %.1f %.1f s %.2f", pad, g::RttiName(av), av, *(UInt32*)((char*)av + 4), g::NodeName(av),
                coll ? g::RttiName(coll) : "-", w.t[0], w.t[1], w.t[2], w.s);
    if (g::IsKind(av, "NiNode"))
        g::ForChildren(av, [&](void* c) { Dump(c, depth + 1); });
}

void* RefArg(const std::string& s) { return modlab::Target(s); }
void OnBallistics(NVSEMessage* msg);

// A form by hex ID, or by "File.esm:localhex" among the ammo and weapons in our tables.
void* FormArg(const std::string& s)
{
    size_t c = s.find(':');
    if (c == std::string::npos)
        return g::Form(modlab::Hex(s));
    std::string file = dmg::Lower(s.substr(0, c));
    UInt32 local = (UInt32)strtoul(s.substr(c + 1).c_str(), nullptr, 16) & 0xFFFFFF;
    for (auto* m : {&dmg::g_ammo, &dmg::g_guns})
        for (auto& kv : *m)
        {
            const char* f = g::DefiningFile(kv.first);
            if (f && dmg::Lower(f) == file && (g::Id(kv.first) & 0xFFFFFF) == local)
                return kv.first;
        }
    // any other form by its file and id (the melee checks' DLC weapons): the game's whole form map
    void* found = nullptr;
    g::ForEachForm([&](void* f) {
        const char* df = found ? nullptr : g::DefiningFile(f);
        if (df && (g::Id(f) & 0xFFFFFF) == local && dmg::Lower(df) == file)
            found = f;
    });
    return found;
}

// The RTTI name of a Gamebryo object read from its GetRTTI stub (`mov eax, imm32; ret`) without calling anything: safe on
// Havok objects (no stub: null).
const char* SafeRtti(void* p)
{
    if (!p || IsBadReadPtr(p, 4))
        return nullptr;
    void** vt = *(void***)p;
    if ((UInt32)(uintptr_t)vt < 0x01000000 || (UInt32)(uintptr_t)vt > 0x01200000 || IsBadReadPtr(vt, 12))
        return nullptr;
    const uint8_t* f = (const uint8_t*)vt[2];
    if ((UInt32)(uintptr_t)f < 0x00401000 || (UInt32)(uintptr_t)f > 0x00FE0000 || f[0] != 0xB8 || f[5] != 0xC3)
        return nullptr;
    void* rtti = *(void**)(f + 1);
    if (IsBadReadPtr(rtti, 4))
        return nullptr;
    const char* n = *(const char**)rtti;
    return n && !IsBadReadPtr(n, 4) ? n : nullptr;
}

// Dumps an object's first dwords: pointers to Gamebryo objects by RTTI name, other heap objects by vtable.
void DumpObj(void* p, int depth, int maxDepth, int words)
{
    if (!p || depth > maxDepth || IsBadReadPtr(p, words * 4))
        return;
    char pad[24] = {};
    for (int i = 0; i < depth && i < 10; ++i)
        pad[i * 2] = ' ', pad[i * 2 + 1] = ' ';
    const char* n = SafeRtti(p);
    modlab::Out("%s%p %s vt %08X", pad, p, n ? n : "(no rtti)", *(UInt32*)p);
    for (int i = 1; i < words; ++i)
    {
        UInt32 v = ((UInt32*)p)[i];
        if (v < 0x01300000 || IsBadReadPtr((void*)(uintptr_t)v, 8))
            continue;
        UInt32 vt = *(UInt32*)(uintptr_t)v;
        if (vt < 0x01000000 || vt > 0x01200000)
            continue;
        const char* cn = SafeRtti((void*)(uintptr_t)v);
        modlab::Out("%s  +%02X -> %08X %s vt %08X", pad, i * 4, v, cn ? cn : "", vt);
        if (depth < maxDepth)
            DumpObj((void*)(uintptr_t)v, depth + 2, maxDepth, words);
    }
}

int Verb(const std::vector<std::string>& t, const std::string&, void*, DWORD)
{
    if (t.empty() || t[0] != "nvd" || t.size() < 2)
        return 0;
    const std::string& c = t[1];
    if (c == "clearpieces")
    {
        // the lab: every live piece out (as the cap removes the oldest), so one check's pieces don't lie in the next's way
        unsigned n = (unsigned)dmg::g_live.size();
        dmg::ClearPieces();
        modlab::Out("nvd: %u pieces removed", n);
        return 1;
    }
    if (c == "pieces")
    {
        // the live fallen pieces: each body node's world place (lab: did it fall, does it stay)
        int k = 0;
        for (const dmg::LivePiece& lp : dmg::g_live)
        {
            g::Xf w = g::World(lp.node);
            float hp[3];
            dmg::hk::BodyPos(lp.body, hp);
            modlab::Out("piece %d of %08X: node at %.1f %.1f %.1f, body at %.2f %.2f %.2f (Havok), in world %d", k, lp.id,
                        w.t[0], w.t[1], w.t[2], hp[0], hp[1], hp[2],
                        dmg::hk::HavokOf(lp.body) && *(void**)((char*)dmg::hk::HavokOf(lp.body) + 0x08) ? 1 : 0);
            if (k + 1 == (int)dmg::g_live.size())  // the newest
                modlab::Value("hz", hp[2]);
            if (k + 1 == (int)dmg::g_live.size())
                modlab::Value("px", w.t[0]), modlab::Value("py", w.t[1]), modlab::Value("pz", w.t[2]),
                    modlab::Value("pup", w.r[8]);
            ++k;
        }
        modlab::Value("live", (float)k);
        return 1;
    }
    if (c == "stats")
    {
        auto& C = dmg::C;
        modlab::Out("nvd: %u round hits, %u on objects we break (%u skipped), %u through, %u stopped, %u holes, %u squares opened, "
                    "%u bites, %u chips, %u into openings, %u rounds went on, %u unknown rounds; %u blasts opened %u squares; %u squares "
                    "fell; %u rebuilds (%u failed, %u strips), %.1f ms each; %u objects",
                    C.hits, C.objHits, C.skipped, C.through, C.stopped, C.holes, C.opened, C.bites, C.chips, C.inHole, C.continued,
                    C.noRound, C.blasts, C.blastOpened, C.fallen, C.rebuilds, C.rebuildFails, C.strips,
                    C.rebuilds ? C.rebuildMs / C.rebuilds : 0.0, (unsigned)dmg::g_objs.size());
        modlab::Value("hits", (float)C.hits);
        modlab::Value("objhits", (float)C.objHits);
        modlab::Out("lasthit %08X material %d", (unsigned)dmg::g_lastHitId, dmg::g_lastHitMat);
        modlab::Value("lastmat", (float)dmg::g_lastHitMat);
        modlab::Value("through", (float)C.through);
        modlab::Value("stopped", (float)C.stopped);
        modlab::Value("holes", (float)C.holes);
        modlab::Value("opened", (float)C.opened);
        modlab::Value("bites", (float)C.bites);
        modlab::Value("chips", (float)C.chips);
        modlab::Value("noround", (float)C.noRound);
        modlab::Value("inhole", (float)C.inHole);
        modlab::Value("continued", (float)C.continued);
        modlab::Value("carried", (float)C.carried);
        modlab::Value("blasts", (float)C.blasts);
        modlab::Value("blastopened", (float)C.blastOpened);
        modlab::Value("fallen", (float)C.fallen);
        modlab::Value("rebuilds", (float)C.rebuilds);
        modlab::Value("rebuildfails", (float)C.rebuildFails);
        modlab::Value("rebuildms", C.rebuilds ? (float)(C.rebuildMs / C.rebuilds) : 0.f);
        modlab::Value("cutms", C.rebuilds ? (float)(C.cutMs / C.rebuilds) : 0.f);
        modlab::Value("writems", C.rebuilds ? (float)(C.writeMs / C.rebuilds) : 0.f);
        modlab::Value("objects", (float)dmg::g_objs.size());
        modlab::Value("restored", (float)dmg::g_restored);
        modlab::Value("wrecked", (float)C.wrecked);
        modlab::Value("pieces", (float)C.pieces);
        modlab::Value("live", (float)dmg::g_live.size());
        modlab::Value("capped", (float)C.piecesCapped);
        modlab::Value("piecefails", (float)C.pieceFails);
        modlab::Value("standboxes", (float)C.standingBoxes);
        modlab::Value("blastpush", (float)dmg::g_blastPushes);
        modlab::Value("gathers", (float)dmg::g_push.gathers), modlab::Value("pushunknown", (float)dmg::g_push.unknown),
            modlab::Value("pushunhung", (float)dmg::g_push.unhung), modlab::Value("pushfar", (float)dmg::g_push.outOfReach),
            modlab::Value("pushlastm", dmg::g_push.lastM);
        modlab::Value("repeats", (float)C.repeats);
        modlab::Value("npchits", (float)C.npcHits);
        modlab::Value("roundblasts", (float)C.roundBlasts);
        modlab::Value("cellresets", (float)C.cellResets);
        modlab::Value("bridged", (float)C.bridged);
        modlab::Value("emptied", (float)C.emptied);
        modlab::Value("coverasks", (float)C.coverAsks);
        modlab::Value("swings", (float)C.swings), modlab::Value("swingbreaks", (float)C.swingBreaks);
        modlab::Value("swingopened", (float)C.swingOpened), modlab::Value("swingchips", (float)C.swingChips);
        modlab::Value("swingpower", (float)C.swingPower);
        modlab::Value("shakesasked", (float)C.shakesAsked), modlab::Value("shakes", (float)C.shakes);
        modlab::Value("lastshake", C.lastShake), modlab::Value("lastshakesecs", C.lastShakeSecs);
        modlab::Value("shakenow", *(float*)0x011DFED4), modlab::Value("shakeleft", *(float*)0x011DFED8);
        modlab::Value("gamehours", dmg::GameHours());
        modlab::Value("resethours", dmg::ResetHours());
        return 1;
    }
    if (c == "probe" && t.size() >= 3)
    {
        void* ref = RefArg(t[2]);
        if (!ref)
        {
            modlab::Out("probe: no %s", t[2].c_str());
            return 1;
        }
        void* base = g::Base(ref);
        float* p = g::Pos(ref);
        modlab::Out("probe %08X base %08X type %02X model '%s' pos %.1f %.1f %.1f interior %d flags %08X", g::Id(ref),
                    base ? g::Id(base) : 0, base ? g::Type(base) : 0, g::Model(base), p[0], p[1], p[2],
                    g::Interior(g::Cell(ref)), base ? g::Flags(base) : 0);
        Dump(g::Node(ref), 0);
        return 1;
    }
    if (c == "grid" && t.size() >= 3)
    {
        // the panel's grid, top row first: '.' no material, '#' solid with material (digits: 1-9 samples of 16), 'o'
        // open, 'x' fallen; one line per row
        void* ref = RefArg(t[2]);
        auto it = ref ? dmg::g_objs.find(g::Id(ref)) : dmg::g_objs.end();
        if (it == dmg::g_objs.end() || it->second.rec.shape != nvd::Shape::Panel)
        {
            modlab::Out("grid %s: no panel", t[2].c_str());
            return 1;
        }
        const nvd::Record& r = it->second.rec;
        modlab::Out("grid %08X: %d x %d, up %.2f %.2f, wood map %s", it->second.id, r.nu, r.nv, r.upU, r.upV, r.wood.empty() ? "none" : "yes");
        // with "held": what holds now: 'H' held wood, 'F' wood left that nothing holds (it would float), '-' solid with
        // no wood left
        const bool showHeld = t.size() >= 4 && t[3] == "held";
        std::vector<uint16_t> left, link, held;
        std::vector<float> hgt;
        int woodN = 0, heldN = 0, floatN = 0;
        if (showHeld)
        {
            nvd::WoodLeft(r, nvd::PanelOutlines(r, dmg::L.ragged), left, link);
            float lowest = nvd::SquareHeights(r, hgt);
            held = nvd::HeldWood(r, left, link, hgt, lowest);
            for (size_t c = 0; c < left.size(); ++c)
                woodN += nvd::Bits(left[c]), heldN += nvd::Bits(held[c]), floatN += left[c] && !held[c];
            modlab::Out("held: %d of %d wood samples left are held; %d squares with wood and nothing holding it", heldN, woodN, floatN);
            modlab::Value("woodleft", (float)woodN);
            modlab::Value("held", (float)heldN);
            modlab::Value("floating", (float)floatN);
            // per row (one square apart along up, bottom first): held wood as a share of its material, as Collapse's
            // row rule (D18) sees it
            std::vector<int> mat, hold;
            for (size_t c = 0; c < r.state.size(); ++c)
            {
                if (r.state[c] == nvd::kFallen)
                    continue;
                size_t b = (size_t)std::max(0, (int)std::floor((hgt[c] - lowest) / nvd::kCell + 0.25f));
                if (b >= mat.size())
                    mat.resize(b + 1, 0), hold.resize(b + 1, 0);
                mat[b] += nvd::Bits(nvd::WoodBits(r, (int)c)), hold[b] += nvd::Bits(held[c]);
            }
            std::string rl = "rowheld";
            for (size_t b = 0; b < mat.size(); ++b)
            {
                char buf[16];
                snprintf(buf, sizeof buf, " %d", mat[b] ? (int)(100.0f * hold[b] / mat[b] + 0.5f) : -1);
                rl += buf;
            }
            modlab::Out("%s", rl.c_str());
        }
        for (int j = r.nv - 1; j >= 0; --j)
        {
            std::string line = "row ";
            for (int i = 0; i < r.nu; ++i)
            {
                int c = r.Index(i, j), n = nvd::Bits(nvd::WoodBits(r, c));
                char ch = r.state[c] == nvd::kOpen ? 'o' : r.state[c] == nvd::kFallen ? 'x' : n == 0 ? '.' : n >= 16 ? '#' : n >= 10 ? '+' : (char)('0' + std::min(9, n));
                if (showHeld && r.state[c] == nvd::kSolid && n)
                    ch = held[c] ? 'H' : left[c] ? 'F' : '-';
                line += ch;
            }
            modlab::Out("%s", line.c_str());
        }
        return 1;
    }
    if (c == "obj" && t.size() >= 3)
    {
        void* ref = RefArg(t[2]);
        auto it = ref ? dmg::g_objs.find(g::Id(ref)) : dmg::g_objs.end();
        if (it == dmg::g_objs.end())
        {
            auto sk = ref ? dmg::g_skipped.find(g::Id(ref)) : dmg::g_skipped.end();
            modlab::Out("obj %s: no record%s%s", t[2].c_str(), sk != dmg::g_skipped.end() ? ", skipped: " : "",
                        sk != dmg::g_skipped.end() ? sk->second.c_str() : "");
            modlab::Value("obj", 0);
            return 1;
        }
        dmg::Obj& o = it->second;
        const nvd::Record& r = o.rec;
        modlab::Out("obj %08X %s %s: %d of %d squares open, %u holes, %u bites, %d chips, version %d applied %d, %u tris %u verts in %u shapes; "
                    "frame k %d lo %.1f %.1f %.1f hi %.1f %.1f %.1f; up %.2f %.2f; largest opening %d squares",
                    o.id, r.shape == nvd::Shape::Panel ? "panel" : "lump", r.mat ? r.mat->name : "?", r.OpenCells(),
                    r.nu * r.nv, (unsigned)r.holes.size(), (unsigned)(r.bites.size() - r.chips), r.chips, r.version, o.applied, o.tris, o.verts,
                    (unsigned)o.pieces.size(), r.f.k, r.f.lo[0], r.f.lo[1], r.f.lo[2], r.f.hi[0], r.f.hi[1], r.f.hi[2], r.upU,
                    r.upV, nvd::LargestOpening(r));
        modlab::Value("obj", 1);
        modlab::Value("open", (float)r.OpenCells());
        modlab::Value("cells", (float)(r.nu * r.nv));
        modlab::Value("holes", (float)r.holes.size());
        modlab::Value("bites", (float)(r.bites.size() - r.chips));
        modlab::Value("chips", (float)r.chips);
        modlab::Value("version", (float)r.version);
        modlab::Value("applied", (float)o.applied);
        modlab::Value("tris", (float)o.tris);
        modlab::Value("panel", r.shape == nvd::Shape::Panel ? 1.f : 0.f);
        modlab::Value("largest", (float)nvd::LargestOpening(r));
        modlab::Value("objblasts", (float)o.blasts);
        modlab::Value("collout", o.collisionOut ? 1.f : 0.f);
        int fallen = 0;
        for (uint8_t s : r.state)
            fallen += s == nvd::kFallen;
        modlab::Value("fallen", (float)fallen);
        // the bites in the world (lab: framing a close-up on them); values bx by bz br: the newest bite's
        g::Xf w = g::World(g::Node(ref));
        for (const nvd::BiteRec& b : r.bites)
        {
            if (b.chip)
                continue;
            float bw[3];
            w.Apply(b.c, bw);
            modlab::Out("bite at %.1f %.1f %.1f radius %.1f", bw[0], bw[1], bw[2], b.r * w.s);
            modlab::Value("bx", bw[0]), modlab::Value("by", bw[1]), modlab::Value("bz", bw[2]), modlab::Value("br", b.r * w.s);
        }
        return 1;
    }
    if (c == "swingat" && t.size() >= 7)
    {
        // nvd swingat <ref> <weapon> X Y Z [1: power]: the player's swing reaching a world point, through OnSwing itself
        // (faces, sides, lumps as in play; VR testing, 19 Dec: face-broken objects took nothing from melee)
        void* ref = RefArg(t[2]);
        void* weap = FormArg(t[3]);
        if (!ref || !weap)
        {
            modlab::Out("swingat: no ref or weapon");
            return 1;
        }
        float w[3] = {(float)atof(t[4].c_str()), (float)atof(t[5].c_str()), (float)atof(t[6].c_str())};
        const bool power = t.size() >= 8 && t[7] == "1";
        const int o0 = dmg::C.swingOpened, b0 = dmg::C.swingBreaks;
        dmg::OnSwing(ref, g::Player(), weap, power, w, -1);
        dmg::Obj* o = dmg::Find(ref, -1, false);
        modlab::Out("swingat %08X: %d squares opened, %d breaks, %u faces", g::Id(ref), dmg::C.swingOpened - o0,
                    dmg::C.swingBreaks - b0, o ? (unsigned)o->sides.size() : 0u);
        modlab::Value("swopened", (float)(dmg::C.swingOpened - o0)), modlab::Value("swbreaks", (float)(dmg::C.swingBreaks - b0));
        modlab::Value("faces", o ? (float)o->sides.size() : -1.f);
        return 1;
    }
    if (c == "swing" && t.size() >= 6)
    {
        // nvd swing <ref> <weapon> FU FV [1: power]: a melee swing at fractions of the frame, as H7 would apply it
        void* ref = RefArg(t[2]);
        void* weap = FormArg(t[3]);
        dmg::Obj* o = ref ? dmg::Find(ref, -1, true) : nullptr;
        if (!o || !weap)
        {
            modlab::Out("swing: no record or weapon");
            return 1;
        }
        bool power = t.size() >= 7 && t[6] == "1";
        nvd::Swing sw = nvd::MeleeSwing(dmg::WeaponType(weap), dmg::WeaponDamage(weap), power, dmg::WeaponBlade(weap));
        const nvd::Frame& f = o->rec.f;
        float p[3], n[3] = {0, 0, 0};
        p[f.u] = f.lo[f.u] + (float)atof(t[4].c_str()) * (f.hi[f.u] - f.lo[f.u]);
        p[f.v] = f.lo[f.v] + (float)atof(t[5].c_str()) * (f.hi[f.v] - f.lo[f.v]);
        p[f.k] = f.hi[f.k];
        n[f.k] = 1;
        int opened = 0;
        float chip = 0;
        if (o->rec.shape == nvd::Shape::Panel)
            opened = nvd::SwingPanel(o->rec, p[f.u], p[f.v], sw);
        else
            chip = nvd::SwingLump(o->rec, p, n, sw, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u + 77u).r;
        modlab::Out("swing: weapon %08X type %d damage %.0f%s: scale %.2f, wood %.0f cm, metal %.0f cm; %d squares opened, chip %.1f",
                    g::Id(weap), dmg::WeaponType(weap), dmg::WeaponDamage(weap), power ? " power" : "", sw.t, sw.woodCm,
                    sw.metalCm, opened, chip);
        modlab::Value("scale", sw.t), modlab::Value("woodcm", sw.woodCm), modlab::Value("metalcm", sw.metalCm);
        modlab::Value("swopened", (float)opened), modlab::Value("swchip", chip);
        modlab::Value("wdamage", dmg::WeaponDamage(weap)), modlab::Value("wtype", (float)dmg::WeaponType(weap));
        modlab::Value("wblade", dmg::WeaponBlade(weap) ? 1.f : 0.f);
        return 1;
    }
    if (c == "melee")
    {
        // nvd melee: the player's own swing at what they face, through the game's 0x008AE660 (the attack 0x00899200
        // calls it for the player when no actor is found), so H7 and its frame run as in play (the lab takes no mouse)
        bool hit = ((bool(__thiscall*)(void*, bool))0x008AE660)(g::Player(), false);
        modlab::Out("melee: %s", hit ? "hit something" : "nothing hit");
        modlab::Value("meleehit", hit ? 1.f : 0.f);
        return 1;
    }
    if (c == "blastmul")
    {
        // nvd blastmul [X]: panels' blast threshold times X from now on (1: as shipped); the value blastmul
        if (t.size() >= 3)
            nvd::PanelBlastMul() = std::max(0.01f, (float)atof(t[2].c_str()));
        modlab::Out("blastmul %.2f", nvd::PanelBlastMul());
        modlab::Value("blastmul", nvd::PanelBlastMul());
        return 1;
    }
    if (c == "ray" && t.size() >= 8)
    {
        // nvd ray X1 Y1 Z1 X2 Y2 Z2: the game's own pick along the line (layer 6, as projectiles see). Values ray (1 hit),
        // rayd (distance to the hit, units)
        float a[3], b[3];
        for (int k = 0; k < 3; ++k)
            a[k] = (float)atof(t[2 + k].c_str()), b[k] = (float)atof(t[5 + k].c_str());
        float f = g::Ray(a, b, 6);
        float len = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
        modlab::Out("ray: %s at %.1f of %.1f units", f < 1.f ? "hit" : "clear", f * len, len);
        modlab::Value("ray", f < 1.f ? 1.f : 0.f);
        modlab::Value("rayd", f * len);
        return 1;
    }
    if (c == "near" && t.size() >= 3)
    {
        // nvd near <base form>: the nearest static of that base whose 3D loaded (placed ones too): "near <ref id>"
        UInt32 want = modlab::Hex(t[2]);
        void* pl = g::Player();
        float at[3];
        std::memcpy(at, g::Pos(pl), sizeof at);
        if (t.size() >= 5)  // nvd near <base> X Y: nearest to that point
            at[0] = (float)atof(t[3].c_str()), at[1] = (float)atof(t[4].c_str());
        float best = 1e30f;
        UInt32 bestId = 0;
        for (UInt32 id : g_seen)
        {
            void* r = g::Form(id);
            if (!r || !g::Base(r) || g::Id(g::Base(r)) != want || !g::Node(r))
                continue;
            float* p = g::Pos(r);
            float d = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (t.size() >= 5 ? 0.f : (p[2] - at[2]) * (p[2] - at[2]));
            if (d < best)
                best = d, bestId = id;
        }
        modlab::Out("near %08X", bestId);
        return 1;
    }
    if (c == "nearmodel" && t.size() >= 3)
    {
        // nvd nearmodel <text>: the nearest loaded static whose model path contains the text: "near <ref id>"
        std::string want = dmg::Lower(t[2]);
        float* q = g::Pos(g::Player());
        float best = 1e30f;
        UInt32 bestId = 0;
        for (UInt32 id : g_seen)
        {
            void* r = g::Form(id);
            if (!r || !g::Base(r) || !g::Node(r) || dmg::Lower(g::Model(g::Base(r))).find(want) == std::string::npos)
                continue;
            float* p = g::Pos(r);
            float d = (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]);
            if (d < best)
                best = d, bestId = id;
        }
        modlab::Out("near %08X", bestId);
        return 1;
    }
    if (c == "shoot" && t.size() >= 6)
    {
        // nvd shoot <ref> <ammo form> X Y Z [DX DY DZ]: a round's hit on the object at a world point, as H1 sees it, without
        // a projectile (the record and rebuild only; no round goes on). The material is the model's.
        void* ref = RefArg(t[2]);
        void* ammo = g::Form(modlab::Hex(t[3]));
        if (!ref || !ammo)
        {
            modlab::Out("shoot: no ref or ammo");
            return 1;
        }
        auto it = dmg::g_ammo.find(ammo);
        auto gi = dmg::g_guns.find(ammo);
        nvd::Round rd = it != dmg::g_ammo.end() ? it->second : gi != dmg::g_guns.end() ? gi->second : nvd::Round();
        dmg::Obj* o = dmg::Find(ref, -1, true);
        if (!o)
        {
            modlab::Out("shoot: not breakable");
            return 1;
        }
        float w[3] = {(float)atof(t[4].c_str()), (float)atof(t[5].c_str()), (float)atof(t[6].c_str())}, p[3];
        dmg::ToRoot(ref, w, p);
        if (o->rec.shape == nvd::Shape::Panel)
        {
            nvd::PanelHit ph = nvd::HitPanel(o->rec, p[o->rec.f.u], p[o->rec.f.v], rd);
            modlab::Out("shoot: %s, %.0f J taken, hole %.2f, %d squares opened (u %.1f v %.1f)", ph.through ? "through" : "stopped",
                        ph.taken, ph.holeR, ph.opened, p[o->rec.f.u], p[o->rec.f.v]);
        }
        else
        {
            float n[3] = {0, 0, 1};
            if (t.size() >= 10)
            {
                float nw[3] = {(float)atof(t[7].c_str()), (float)atof(t[8].c_str()), (float)atof(t[9].c_str())};
                g::World(g::Node(ref)).Inverse().Rotate(nw, n);
                nvd::Normalize(n);
            }
            nvd::LumpHit lh = nvd::HitLump(o->rec, p, n, rd, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u);
            modlab::Out("shoot: lump, bite %d chip %d radius %.1f core %d", lh.bite, lh.chip, lh.r, lh.core);
        }
        return 1;
    }
    if (c == "face" && t.size() >= 5)
    {
        // nvd face <ref> FU FV [OUT]: the world point at fractions (FU, FV) of the object's frame, mid-thickness (values
        // fx fy fz), and the point OUT units off its face along the thin axis (values ox oy oz; negative: the other side)
        void* ref = RefArg(t[2]);
        dmg::Obj* o = ref ? dmg::Find(ref, -1, true) : nullptr;
        if (!o)
        {
            modlab::Out("face: no record");
            return 1;
        }
        const nvd::Frame& f = o->rec.f;
        float fu = (float)atof(t[3].c_str()), fv = (float)atof(t[4].c_str()), out = t.size() >= 6 ? (float)atof(t[5].c_str()) : 0;
        float p[3], q[3];
        p[f.u] = f.lo[f.u] + fu * (f.hi[f.u] - f.lo[f.u]);
        p[f.v] = f.lo[f.v] + fv * (f.hi[f.v] - f.lo[f.v]);
        p[f.k] = 0.5f * (f.lo[f.k] + f.hi[f.k]);
        std::memcpy(q, p, sizeof q);
        g::Xf w = g::World(g::Node(ref));
        float sc = std::max(0.01f, w.s);
        q[f.k] += out / sc;
        float pw[3], qw[3];
        w.Apply(p, pw);
        w.Apply(q, qw);
        modlab::Out("face %.1f %.1f %.1f out %.1f %.1f %.1f", pw[0], pw[1], pw[2], qw[0], qw[1], qw[2]);
        modlab::Value("fx", pw[0]), modlab::Value("fy", pw[1]), modlab::Value("fz", pw[2]);
        modlab::Value("ox", qw[0]), modlab::Value("oy", qw[1]), modlab::Value("oz", qw[2]);
        return 1;
    }
    if (c == "hitp" && t.size() >= 6)
    {
        // nvd hitp <ref> <ammo> FU FV [N]: N rounds (default 1) at fractions of the frame, as H1 would record them
        void* ref = RefArg(t[2]);
        void* ammo = FormArg(t[3]);
        dmg::Obj* o = ref ? dmg::Find(ref, -1, true) : nullptr;
        if (!o || !ammo)
        {
            modlab::Out("hitp: no record or ammo");
            return 1;
        }
        auto it = dmg::g_ammo.find(ammo);
        auto gi = dmg::g_guns.find(ammo);
        nvd::Round rd = it != dmg::g_ammo.end() ? it->second : gi != dmg::g_guns.end() ? gi->second : nvd::Round();
        const nvd::Frame& f = o->rec.f;
        float fu = (float)atof(t[4].c_str()), fv = (float)atof(t[5].c_str());
        int n = t.size() >= 7 ? atoi(t[6].c_str()) : 1;
        float u = f.lo[f.u] + fu * (f.hi[f.u] - f.lo[f.u]), v = f.lo[f.v] + fv * (f.hi[f.v] - f.lo[f.v]);
        int through = 0, opened = 0;
        for (int i = 0; i < n; ++i)
        {
            if (o->rec.shape == nvd::Shape::Panel)
            {
                nvd::PanelHit ph = nvd::HitPanel(o->rec, u, v, rd);
                through += ph.through, opened += ph.opened;
            }
            else
            {
                float p[3], nn[3] = {0, 0, 0};
                p[f.u] = u, p[f.v] = v, p[f.k] = f.hi[f.k];
                nn[f.k] = 1;
                {
                    nvd::LumpHit lh = nvd::HitLump(o->rec, p, nn, rd, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u);
                    opened += lh.bite + lh.chip;
                }
            }
            auto eb = dmg::g_ammoBlast.find(ammo);
            if (eb != dmg::g_ammoBlast.end())
            {
                float p[3];
                p[f.u] = u, p[f.v] = v, p[f.k] = o->rec.shape == nvd::Shape::Panel ? 0.5f * (f.lo[f.k] + f.hi[f.k]) : f.hi[f.k];
                dmg::RoundBlast(*o, ref, p, eb->second);
            }
        }
        modlab::Out("hitp: %d rounds, %d through, %d opened/bitten; %d squares open", n, through, opened, o->rec.OpenCells());
        modlab::Value("through", (float)through), modlab::Value("opened", (float)opened);
        return 1;
    }
    if (c == "coll" && t.size() >= 3)
    {
        // nvd coll <ref> [depth]: the 3D root's collision object and what it points to
        void* ref = RefArg(t[2]);
        void* root = ref ? g::Node(ref) : nullptr;
        void* coll = root ? g::Collision(root) : nullptr;
        if (!coll)
        {
            modlab::Out("coll: none");
            return 1;
        }
        DumpObj(coll, 0, t.size() >= 4 ? atoi(t[3].c_str()) : 6, 16);
        return 1;
    }
    if (c == "list" && t.size() >= 3)
    {
        // nvd list <radius> [text]: every loaded static within radius of the player (model path containing text): ref,
        // position, model, and what the mod has decided for it so far (record, skip reason, or not yet asked)
        float rad = (float)atof(t[2].c_str());
        std::string want = t.size() >= 4 ? dmg::Lower(t[3]) : "";
        float* q = g::Pos(g::Player());
        std::vector<UInt32> ids(g_seen.begin(), g_seen.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        int n = 0;
        for (UInt32 id : ids)
        {
            void* r = g::Form(id);
            if (!r || !g::Node(r) || !g::Base(r) || g::Type(g::Base(r)) != g::kStatic)
                continue;
            float* p = g::Pos(r);
            if ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) > rad * rad)
                continue;
            std::string model = g::Model(g::Base(r));
            if (!want.empty() && dmg::Lower(model).find(want) == std::string::npos)
                continue;
            auto it = dmg::g_objs.find(id);
            auto sk = dmg::g_skipped.find(id);
            std::string what = it != dmg::g_objs.end() ? std::string(it->second.rec.shape == nvd::Shape::Panel ? "panel " : "lump ") +
                                                             (it->second.rec.mat ? it->second.rec.mat->name : "?")
                               : sk != dmg::g_skipped.end() ? "skip: " + sk->second
                                                            : "not asked";
            // the model's bounds (its shapes, as Make reads them): centre in the world and size in units
            float c[3] = {p[0], p[1], p[2]}, e[3] = {0, 0, 0};
            const dmg::ModelShapes& ms = dmg::ModelOf(model);
            if (ms.ok && !ms.pieces.empty())
            {
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                for (const dmg::Piece& pc : ms.pieces)
                {
                    float a[3], b[3];
                    nvd::Bounds(pc.orig, a, b);
                    for (int k = 0; k < 3; ++k)
                        lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], b[k]);
                }
                float mid[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
                g::Xf w = g::World(g::Node(r));
                w.Apply(mid, c);
                for (int k = 0; k < 3; ++k)
                    e[k] = (hi[k] - lo[k]) * w.s;
            }
            if (++n <= 400)
                modlab::Out("ref %08X at %.0f %.0f %.0f size %.0f %.0f %.0f shapes %u | %s | %s", id, c[0], c[1], c[2], e[0], e[1], e[2],
                            ms.ok ? (unsigned)ms.pieces.size() : 0u, model.c_str(), what.c_str());
        }
        modlab::Value("listed", (float)n);
        return 1;
    }
    if (c == "scan" && t.size() >= 3)
    {
        // nvd scan <radius>: every loaded static within radius of the player: would it break (records made), and why
        // not. One line per model, most common first.
        float rad = (float)atof(t[2].c_str());
        float* q = g::Pos(g::Player());
        struct Row
        {
            int n = 0;
            std::string what;
        };
        std::map<std::string, Row> rows;
        int made = 0, skipped = 0;
        std::vector<UInt32> ids(g_seen.begin(), g_seen.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (UInt32 id : ids)
        {
            void* r = g::Form(id);
            if (!r || !g::Node(r) || !g::Base(r))
                continue;
            float* p = g::Pos(r);
            if ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) > rad * rad)
                continue;
            dmg::Obj* o = dmg::Find(r, -1, true);
            std::string model = g::Model(g::Base(r));
            Row& row = rows[model];
            ++row.n;
            if (o)
            {
                ++made;
                char b[96];
                std::snprintf(b, sizeof b, "%s %s", o->rec.shape == nvd::Shape::Panel ? "panel" : "lump", o->rec.mat ? o->rec.mat->name : "?");
                row.what = b;
            }
            else
            {
                ++skipped;
                auto sk = dmg::g_skipped.find(id);
                row.what = sk != dmg::g_skipped.end() ? sk->second : "?";
            }
        }
        std::vector<std::pair<std::string, Row>> list(rows.begin(), rows.end());
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.second.n > b.second.n; });
        modlab::Out("scan %.0f: %d break, %d skipped, %u models", rad, made, skipped, (unsigned)list.size());
        for (size_t i = 0; i < list.size() && i < 80; ++i)
            modlab::Out("  %3d  %-60s %s", list[i].second.n, list[i].first.c_str(), list[i].second.what.c_str());
        modlab::Value("breaks", (float)made), modlab::Value("skipped", (float)skipped);
        return 1;
    }
    if (c == "bridge" && t.size() >= 6)
    {
        // nvd bridge cover <ref> FU FV | nvd bridge impact <ref> FU FV <ammo> <passed>: the messages NV Ballistics
        // sends, built here and handed to the same handler (the frame point, the line into the panel)
        void* ref = RefArg(t[3]);
        dmg::Obj* o = ref ? dmg::Find(ref, -1, true) : nullptr;
        if (!o)
        {
            modlab::Out("bridge: no record");
            return 1;
        }
        const nvd::Frame& f = o->rec.f;
        float fu = (float)atof(t[4].c_str()), fv = (float)atof(t[5].c_str());
        float lp[3], ld[3] = {0, 0, 0}, wp[3], wd[3];
        lp[f.u] = f.lo[f.u] + fu * (f.hi[f.u] - f.lo[f.u]);
        lp[f.v] = f.lo[f.v] + fv * (f.hi[f.v] - f.lo[f.v]);
        lp[f.k] = f.hi[f.k];
        ld[f.k] = -1;
        g::Xf w = g::World(g::Node(ref));
        w.Apply(lp, wp);
        w.Rotate(ld, wd);
        static int s_fake = 0;
        NVSEMessage m{"NVBallistics", 0, 0, nullptr};
        if (t[2] == "cover")
        {
            dmg::CoverAtMsg q{sizeof q, ref, {wp[0], wp[1], wp[2]}, {wd[0], wd[1], wd[2]}, 0, 0, 0};
            m.type = dmg::kMsgCoverAt, m.dataLen = sizeof q, m.data = &q;
            OnBallistics(&m);
            modlab::Out("bridge cover: breaks %u open %u left %.2f", q.breaks, q.open, q.left);
            modlab::Value("breaks", (float)q.breaks), modlab::Value("open", (float)q.open), modlab::Value("left", q.left);
        }
        else if (t[2] == "impact" && t.size() >= 8)
        {
            void* ammo = FormArg(t[6]);
            auto it = ammo ? dmg::g_ammo.find(ammo) : dmg::g_ammo.end();
            if (it == dmg::g_ammo.end())
            {
                modlab::Out("bridge: ammo not in the table");
                return 1;
            }
            const nvd::Round& r = it->second;
            dmg::ImpactMsg q{};
            q.size = sizeof q, q.ref = ref, q.proj = (void*)(uintptr_t)(0x7F000000 + ++s_fake);  // never dereferenced
            for (int k = 0; k < 3; ++k)
                q.point[k] = wp[k], q.normal[k] = -wd[k];
            q.material = 9, q.cls = r.cls, q.energy = r.energy, q.pellets = r.pellets, q.heat = r.heat;
            q.diameterMm = r.diameterMm, q.passed = (UInt32)atoi(t[7].c_str());
            q.dir[0] = wd[0], q.dir[1] = wd[1], q.dir[2] = wd[2], q.shooter = g::Player(), q.ammo = ammo;
            UInt32 b0 = dmg::C.bridged;
            m.type = dmg::kMsgImpact, m.dataLen = sizeof q, m.data = &q;
            OnBallistics(&m);
            modlab::Out("bridge impact: applied %u", dmg::C.bridged - b0);
            modlab::Value("applied", (float)(dmg::C.bridged - b0));
        }
        return 1;
    }
    if (c == "rays")
    {
        auto& R = rays::C;
        modlab::Out("rays: %u picks, %u hits, %u near damaged objects, %u passed openings (%u hit beyond), %u all-hits lists",
                    R.picks, R.hits, R.nearDamaged, R.passed, R.recastHit, R.listMode);
        modlab::Value("picks", (float)R.picks), modlab::Value("rayhits", (float)R.hits);
        modlab::Value("passed", (float)R.passed), modlab::Value("listmode", (float)R.listMode);
        return 1;
    }
    if (c == "rebuild")
    {
        dmg::Frame();
        dmg::FlushCuts();  // nv-visuals patch 12: the tests read the 3D right after
        modlab::Out("rebuilt");
        return 1;
    }
    return 0;
}

void TestInit(NVSEConsoleInterface* console)
{
    if (!console || !console->RunScriptLine2)
    {
        g_testRun = false;
        return;
    }
    modlab::Hooks h;
    h.testLog = "NVDestructionTest.log";
    h.log = [](const char* line) { Log("%s", line); };
    h.verb = Verb;
    modlab::Init(g_dir, (modlab::RunLineFn)console->RunScriptLine2, h);
    Log("test build: lab harness %s (bus %d)", g_testRun ? "on" : "off", g_testBus);
}

int g_faults = 0;
LONG CALLBACK FaultLog(EXCEPTION_POINTERS* e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || g_faults >= 40)
        return EXCEPTION_CONTINUE_SEARCH;
    // the harness's own ray (0x004A3C20 family, 0x00458A36) faults and recovers at boot: count those apart
    UInt32 eip = (UInt32)e->ContextRecord->Eip;
    if (eip == 0x004A3CAC || eip == 0x004A3F2C || eip == 0x00458A36)
        return EXCEPTION_CONTINUE_SEARCH;
    ++g_faults;
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&FaultLog, &self);
    const CONTEXT* c = e->ContextRecord;
    Log("FAULT at %08X (ours +%X) reading %08X; eax %08X ecx %08X edx %08X esp %08X ebp %08X", (UInt32)c->Eip,
        (UInt32)(c->Eip - (DWORD)(uintptr_t)self), (UInt32)e->ExceptionRecord->ExceptionInformation[1], (UInt32)c->Eax,
        (UInt32)c->Ecx, (UInt32)c->Edx, (UInt32)c->Esp, (UInt32)c->Ebp);
    char b[1400] = {};
    int n = 0;
    const UInt32* sp = (const UInt32*)(uintptr_t)c->Esp;
    for (int i = 0; i < 2048 && n < 1300; ++i)
    {
        if (IsBadReadPtr(sp + i, 4))
            break;
        UInt32 v = sp[i];
        bool game = v >= 0x00401000 && v < 0x00FE0000;
        HMODULE m = nullptr;
        if (!game && v > 0x01000000 &&
            GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)v, &m) && m)
        {
            char path[MAX_PATH] = {};
            GetModuleFileNameA(m, path, sizeof path);
            const char* base = std::strrchr(path, '\\');
            base = base ? base + 1 : path;
            if (_strnicmp(base, "ntdll", 5) && _strnicmp(base, "kernel", 6))  // modules other than the system's
                n += std::snprintf(b + n, sizeof b - n, " %.10s+%X", base, (UInt32)(v - (UInt32)(uintptr_t)m));
        }
        else if (game)
            n += std::snprintf(b + n, sizeof b - n, " %08X", v);
    }
    Log("FAULT thread %lu (main %lu) stack:%s", (unsigned long)GetCurrentThreadId(), g_mainThread, b);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

// The bridge (tech/integration.md 2): NV Ballistics asks before it decides and reports after.
void OnBallistics(NVSEMessage* msg)
{
    if (!g_on || !msg || !msg->data)
        return;
    if (msg->type == dmg::kMsgCoverAt && msg->dataLen >= sizeof(dmg::CoverAtMsg))
        dmg::CoverAt(*(dmg::CoverAtMsg*)msg->data);
    else if (msg->type == dmg::kMsgImpact && msg->dataLen >= sizeof(dmg::ImpactMsg))
        dmg::Impact(*(const dmg::ImpactMsg*)msg->data);
}

void OnMessage(NVSEMessage* msg)
{
    switch (msg->type)
    {
    case kMessage_PostLoad:  // every plugin is loaded: listen to NV Ballistics if it is one of them
        if (HMODULE m = GetModuleHandleA("NVProjectiles.dll"))
            if (auto api = (NVProjectilesApiFn)(void*)GetProcAddress(m, "NVProjectiles_Api"))
                if (const nvp::Api* a = api(); a && a->size >= sizeof(nvp::Api) && a->version >= 1)
                {
                    dmg::g_projectiles = a;
                    Log("projectiles: NV Projectiles' interface %u (rounds that go on stay its same shot)", a->version);
                }
        if (g_messaging->RegisterListener(g_handle, "NVBallistics", OnBallistics))
            Log("bridge: listening to NVBallistics (CoverAt %08X, Impact %08X)", dmg::kMsgCoverAt, dmg::kMsgImpact);
        break;
    case kMessage_DeferredInit:
        Start();
#ifdef NVD_TESTBUS
        if (g_testRun)
            modlab::Start(g_testFile, g_testBus);
#endif
        break;
    case kMessage_PreLoadGame:
    case kMessage_NewGame:
    case kMessage_ExitToMainMenu:
        dmg::Reset();
        break;
    case kMessage_MainGameLoop:
        if (g_on)
            dmg::Frame();
#ifdef NVD_TESTBUS
        if (g_testRun)
        {
            void* p = g::Player();
            modlab::Frame(p && g::Cell(p));
        }
#endif
        break;
    case kMessage_OnRefSet3D:
        if (g_on && msg->data && msg->dataLen >= 4)
            dmg::OnSet3D(((void**)msg->data)[0]);
#ifdef NVD_TESTBUS
        if (msg->data && msg->dataLen >= 4)
        {
            void* ref = ((void**)msg->data)[0];
            if (ref)
            {
                uint8_t t = g::Type(ref);
                if (g_testRun && (t == g::kCharacter || t == g::kCreature))
                    modlab::SeeActor(g::Id(ref));
                void* base = g::Base(ref);
                if (base && g::Type(base) == g::kStatic)
                {
                    g_seen.push_back(g::Id(ref));
                    if (g_seen.size() > 20000)
                        g_seen.erase(g_seen.begin(), g_seen.begin() + 5000);
                }
            }
        }
#endif
        break;
    }
}
}  // namespace

extern "C" {

__declspec(dllexport) bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info)
{
    info->infoVersion = 1;
    info->name = "NVDestruction";
    info->version = kPluginVersion;
    if (nvse->isEditor)
        return false;
    return nvse->runtimeVersion == kRuntime_1_4_0_525;
}

__declspec(dllexport) bool NVSEPlugin_Load(const NVSEInterface* nvse)
{
#ifdef NVD_TESTBUS
    AddVectoredExceptionHandler(1, FaultLog);
#endif
    const char* dir = nvse->GetRuntimeDirectory ? nvse->GetRuntimeDirectory() : nullptr;
    g_dir = dir ? dir : "";
    if (!g_dir.empty() && g_dir.back() != '\\')
        g_dir += '\\';
    g_log = std::fopen((PluginDir() + "NVDestruction.log").c_str(), "w");
    g_mainThread = (unsigned long)GetCurrentThreadId();
    Log("main thread %lu", g_mainThread);
    Log("NV Destruction %s (xNVSE plugin version %u). Runtime %08X.", kVersion, kPluginVersion, nvse->runtimeVersion);
    g_testRun = IniBool("Test", "bRun", false);
    g_testBus = IniBool("Test", "bBus", false);
    char buf[260] = {};
    GetPrivateProfileStringA("Test", "sFile", "", buf, sizeof buf, Ini().c_str());
    g_testFile = buf;
    g_handle = nvse->GetPluginHandle();
    g_messaging = (NVSEMessagingInterface*)nvse->QueryInterface(kInterface_Messaging);
    if (!g_messaging || !g_messaging->RegisterListener(g_handle, "NVSE", OnMessage))
    {
        Log("no xNVSE messaging: nothing to do");
        return true;
    }
#ifdef NVD_TESTBUS
    TestInit((NVSEConsoleInterface*)nvse->QueryInterface(kInterface_Console));
#endif
    return true;
}

}  // extern "C"
