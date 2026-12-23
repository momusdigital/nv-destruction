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
#include <set>
#include <string>
#include <vector>
#include "game.h"
#include "game_damage.h"
#include "game_rays.h"
#include "game_claws.h"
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
    kMessage_SaveGame = 4,
    kMessage_PreLoadGame = 6,
    kMessage_NewGame = 14,
    kMessage_DeferredInit = 18,
    kMessage_MainGameLoop = 20,
    kMessage_OnRefSet3D = 26,
};
const UInt32 kRuntime_1_4_0_525 = 0x040020D0;
const UInt32 kPluginVersion = 210;               // 2.1.0 (xNVSE shows "version 210")
const char* const kVersion = "2.1.0";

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
    for (char& ch : b)
        if (ch == ',')
            ch = '.';  // 0,5 as much of Europe writes it: atof stops at the comma, and 0,5 was 0
    return b[0] ? (float)atof(b) : d;
}

// The same, and whether a number was there at all.
bool IniNumber(const char* s, const char* k, float& x)
{
    char b[64] = {};
    GetPrivateProfileStringA(s, k, "", b, sizeof b, Ini().c_str());
    for (char& ch : b)
        if (ch == ',')
            ch = '.';
    char* end = b;
    x = std::strtof(b, &end);
    return end != b && x == x;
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

using dmg::Guarded;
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
    NVD_PERF("round");
    Guarded("a round", [&] { dmg::OnRound(ref, h, proj); });
}
extern "C" void __fastcall NvdBlastFast(void* ref, uintptr_t frame, float damage, int flag)
{
    void** vt = *(void***)ref;
    ((void(__thiscall*)(void*, float, int))vt[0x144 / 4])(ref, damage, flag);
    void* explosion = *(void**)(frame - 0xE4);
    NVD_PERF("blast");
    Guarded("a blast", [&] { dmg::OnBlast(ref, explosion); });
}
// Each explosion gathers the bodies near it once (0x009AE6E0 calls 0x009AFEF0 at 0x009AE764, the explosion in ecx):
// after it, our pieces get their push (game_pieces.h PushPieces).
UInt32 g_gatherNext = 0x009AFEF0;
void __fastcall NvdGather(void* explosion, void*)
{
    ((void(__thiscall*)(void*))g_gatherNext)(explosion);
    Guarded("a blast's push", [&] {
        dmg::PushPieces(explosion);
        dmg::BlastFences(explosion);  // Q36
    });
}
// H12 (22 Dec): TESObjectREFR's own Set3D (its table 0x0102F55C, +0x1CC: 0x005702E0): with none, our bodies that name it go first.
UInt32 g_set3dNext = 0x005702E0;
void __fastcall NvdSet3D(void* ref, void*, void* node, bool warn)
{
    if (!node)
        Guarded("3D going away", [&] { dmg::OnUnload3D(ref); });
    ((void(__thiscall*)(void*, void*, bool))g_set3dNext)(ref, node, warn);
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
    NVD_PERF("swing");
    float pos[3] = {*(float*)(frame - 0x11C), *(float*)(frame - 0x118), *(float*)(frame - 0x114)};
    Guarded("a swing", [&] { dmg::OnSwing(ref, actor, weap, group >= 92 && group <= 101, pos, *(int*)(frame - 0x148)); });
    return vanilla;
}
// H8 (the creator 21 Dec: deathclaws swing as super sledges): a melee attack's hit that found no actor in reach asks
// the attacker's vtable +0x360 (true for the player) at 0x008997E4 (`mov eax,[edx+0x360]; call eax`, the attacker in
// ecx) before the player's swing at objects (0x008AE660). Vanilla's answer is kept; for a creature, ours (game_claws.h).
extern "C" bool __fastcall NvdClawFast(void* actor, uintptr_t)
{
    void** vt = *(void***)actor;
    const bool player = ((bool(__thiscall*)(void*))vt[0x360 / 4])(actor);
    NVD_PERF("claw swing");
    Guarded("a creature's swing", [&] {
        if (!player)
            claws::OnSwing(actor);
        else if (dmg::L.melee && dmg::L.small)
            claws::SwingFences(actor, claws::WeaponOf(actor), false);  // Q36
    });
    return player;
}
extern "C" void NvdClawStub();
asm(".globl _NvdClawStub\n_NvdClawStub:\n  movl %ebp, %edx\n  jmp @NvdClawFast@8\n");
extern "C" void NvdRoundStub();
extern "C" void NvdBlastStub();
extern "C" void NvdMeleeStub();
asm(".globl _NvdRoundStub\n_NvdRoundStub:\n  movl %ebp, %edx\n  jmp @NvdRoundFast@16\n"
    ".globl _NvdBlastStub\n_NvdBlastStub:\n  movl %ebp, %edx\n  jmp @NvdBlastFast@16\n"
    ".globl _NvdMeleeStub\n_NvdMeleeStub:\n  movl %ebp, %edx\n  jmp @NvdMeleeFast@8\n");

namespace {
const uint8_t kDamageCall[8] = {0x8B, 0x82, 0x44, 0x01, 0x00, 0x00, 0xFF, 0xD0};

const uint8_t kGateCall[8] = {0x8B, 0x82, 0x24, 0x02, 0x00, 0x00, 0xFF, 0xD0};  // mov eax,[edx+0x224]; call eax
const uint8_t kPlayerCall[8] = {0x8B, 0x82, 0x60, 0x03, 0x00, 0x00, 0xFF, 0xD0};  // mov eax,[edx+0x360]; call eax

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
    dmg::L.vehicleWipe = IniBool("Rules", "bVehicleWipe", dmg::L.vehicleWipe);
    dmg::L.wipePressure = IniFloat("Rules", "fWipePressure", dmg::L.wipePressure);
    dmg::L.wipeShare = IniFloat("Rules", "fWipeShare", dmg::L.wipeShare);
    dmg::L.wipeOpen = IniFloat("Rules", "fWipeOpen", dmg::L.wipeOpen);
    dmg::L.wipeSkinGone = IniFloat("Rules", "fWipeSkinGone", dmg::L.wipeSkinGone);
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
    claws::S.claws = IniBool("Creatures", "bClaws", claws::S.claws);
    claws::S.people = IniBool("Creatures", "bPeople", claws::S.people);  // Q34
    claws::S.on = claws::S.claws || claws::S.people;
    claws::S.peopleReach = IniFloat("Creatures", "fPeopleReach", claws::S.peopleReach);
    dmg::L.piecesSpare = IniBool("Rules", "bPiecesSparePlayer", dmg::L.piecesSpare);
    dmg::L.paint = IniBool("Rules", "bPaintFollows", dmg::L.paint);  // Q35
    claws::S.breakThrough = IniBool("Creatures", "bBreakThrough", claws::S.breakThrough);
    claws::S.reach = IniFloat("Creatures", "fReach", claws::S.reach);
    claws::S.stallS = IniFloat("Creatures", "fStallSecs", claws::S.stallS);
    claws::S.swingS = IniFloat("Creatures", "fSwingSecs", claws::S.swingS);
    claws::S.look = IniFloat("Creatures", "fLook", claws::S.look);
    claws::S.bodyHalf = IniFloat("Creatures", "fBodyHalf", claws::S.bodyHalf);
    claws::S.bodyTall = IniFloat("Creatures", "fBodyTall", claws::S.bodyTall);
    {
        char b[256] = {};
        GetPrivateProfileStringA("Creatures", "sModels", claws::S.models.c_str(), b, sizeof b, Ini().c_str());
        claws::S.models = b;
        GetPrivateProfileStringA("Creatures", "sAttackGroups", claws::S.groups.c_str(), b, sizeof b, Ini().c_str());
        claws::S.groups = b;
        GetPrivateProfileStringA("Creatures", "sPeopleAttackGroups", claws::S.peopleGroups.c_str(), b, sizeof b, Ini().c_str());
        claws::S.peopleGroups = b;
        GetPrivateProfileStringA("Creatures", "iWeapon", "", b, sizeof b, Ini().c_str());
        if (b[0])
            claws::S.weapon = (UInt32)std::strtoul(b, nullptr, 16);
    }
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
    dmg::L.planks = IniBool("Planks", "bPlanks", dmg::L.planks);  // v2 proof of concept (core/planks.h)
    {
        char pm[512] = {0};
        GetPrivateProfileStringA("Planks", "sModels", dmg::L.plankModels.c_str(), pm, sizeof pm, Ini().c_str());
        dmg::L.plankModels = pm;
    }
    dmg::L.plankGroundCm = IniFloat("Planks", "fGroundCm", dmg::L.plankGroundCm);
    dmg::L.plankRules.health = IniFloat("Planks", "fBoardHealth", dmg::L.plankRules.health);  // Q18's numbers (core/planks.h)
    dmg::L.plankRules.roundDamage = IniFloat("Planks", "fRoundDamage", dmg::L.plankRules.roundDamage);
    dmg::L.plankRules.meleeMul = IniFloat("Planks", "fMeleeDamage", dmg::L.plankRules.meleeMul);
    dmg::L.plankRules.blastPerKg = IniFloat("Planks", "fBlastDamage", dmg::L.plankRules.blastPerKg);
    dmg::L.plankRules.followBoards = (int)IniFloat("Planks", "iFollowBoards", (float)dmg::L.plankRules.followBoards);
    dmg::L.plankRules.followDamage = IniFloat("Planks", "fFollowDamage", dmg::L.plankRules.followDamage);
    dmg::L.plankRules.followCm = IniFloat("Planks", "fFollowCm", dmg::L.plankRules.followCm);
    dmg::L.plankBlowSpeed = IniFloat("Planks", "fBlowSpeed", dmg::L.plankBlowSpeed);
    dmg::L.loose = IniBool("Planks", "bLoose", dmg::L.loose);  // Q24 (core/loose.h)
    dmg::L.groundLiftMax = IniFloat("Planks", "fGroundLiftMax", dmg::L.groundLiftMax);
    dmg::L.restFalls = IniBool("Shacks", "bRestFalls", dmg::L.restFalls);  // Q25
    dmg::L.boardQuality = GetPrivateProfileIntA("Planks", "iBodyQuality", dmg::L.boardQuality, Ini().c_str());
    dmg::L.boardDamping = IniFloat("Planks", "fBodyDamping", dmg::L.boardDamping);
    dmg::L.boardMinHalf = IniFloat("Planks", "fBodyMinHalf", dmg::L.boardMinHalf);
    dmg::L.plankRules.collapse = IniBool("Planks", "bCollapse", false);  // Q19: off (boards don't pull each other down)
    dmg::L.fakeDoors = IniBool("Rules", "bFakeDoors", true);             // Q20
    dmg::L.shacks = IniBool("Shacks", "bShacks", dmg::L.shacks);  // Q23 (core/shack.h)
    {
        char sm[512] = {0};
        GetPrivateProfileStringA("Shacks", "sModels", dmg::L.shackModels.c_str(), sm, sizeof sm, Ini().c_str());
        dmg::L.shackModels = sm;
        for (auto kv : {std::make_pair("sRamps", &dmg::L.rampModels), std::make_pair("sShelves", &dmg::L.shelfModels), std::make_pair("sWoodShelves", &dmg::L.woodShelfModels)})
        {
            GetPrivateProfileStringA("Shacks", kv.first, kv.second->c_str(), sm, sizeof sm, Ini().c_str());
            *kv.second = sm;
        }
    }
    dmg::L.shackHealth.sheetHealth = IniFloat("Shacks", "fSheetHealth", dmg::L.shackHealth.sheetHealth);
    dmg::L.shackHealth.boardHealth = IniFloat("Shacks", "fBoardHealth", dmg::L.shackHealth.boardHealth);
    dmg::L.shackRules.health = dmg::L.shackHealth.boardHealth;
    dmg::L.shackRules.sheetRoundMul = IniFloat("Shacks", "fSheetRoundMul", dmg::L.shackRules.sheetRoundMul);
    dmg::L.shackRules.roundDamage = dmg::L.plankRules.roundDamage;
    dmg::L.shackRules.meleeMul = dmg::L.plankRules.meleeMul;
    dmg::L.shackRules.followBoards = dmg::L.plankRules.followBoards;
    dmg::L.shackRules.followDamage = dmg::L.plankRules.followDamage;
    dmg::L.shackRules.followCm = dmg::L.plankRules.followCm;
    dmg::L.shackRules.blastPerKg = IniFloat("Shacks", "fBlastDamage", dmg::L.shackRules.blastPerKg);
    dmg::L.piecesMeet = IniBool("RVs", "bPiecesMeet", dmg::L.piecesMeet);
    dmg::L.rvRules.rvCollapse = IniFloat("RVs", "fCollapseShare", dmg::L.rvRules.rvCollapse);
    dmg::L.shackRules.collapseShare = IniFloat("Shacks", "fCollapseShare", dmg::L.shackRules.collapseShare);
    dmg::L.shackGroundCm = IniFloat("Shacks", "fGroundCm", dmg::L.shackGroundCm);
    dmg::L.shackReachCm = IniFloat("Shacks", "fReachCm", dmg::L.shackReachCm);
    dmg::L.shackMaxPieces = (int)IniFloat("Shacks", "iMaxPieces", (float)dmg::L.shackMaxPieces);
    dmg::L.small = IniBool("Small", "bSmall", dmg::L.small);  // Q36 (core/small.h)
    for (auto kv : {std::make_pair("sWoodBoxes", &dmg::L.woodBoxes), std::make_pair("sMetalBoxes", &dmg::L.metalBoxes),
                    std::make_pair("sWoodBarrels", &dmg::L.woodBarrels), std::make_pair("sMetalBarrels", &dmg::L.metalBarrels),
                    std::make_pair("sChainLink", &dmg::L.chainLink)})
    {
        char sm[512] = {0};
        GetPrivateProfileStringA("Small", kv.first, kv.second->c_str(), sm, sizeof sm, Ini().c_str());
        *kv.second = sm;
    }
    dmg::L.smallHealth.slatHealth = IniFloat("Small", "fSlatHealth", dmg::L.smallHealth.slatHealth);
    dmg::L.smallHealth.staveHealth = IniFloat("Small", "fStaveHealth", dmg::L.smallHealth.staveHealth);
    dmg::L.smallHealth.drumHealth = IniFloat("Small", "fDrumHealth", dmg::L.smallHealth.drumHealth);
    dmg::L.smallHealth.woodShare = IniFloat("Small", "fWoodShare", dmg::L.smallHealth.woodShare);
    dmg::L.smallHealth.metalShare = IniFloat("Small", "fMetalShare", dmg::L.smallHealth.metalShare);
    dmg::L.smallWoodBlast = IniFloat("Small", "fWoodBlast", dmg::L.smallWoodBlast);
    dmg::L.smallMetalBlast = IniFloat("Small", "fMetalBlast", dmg::L.smallMetalBlast);
    dmg::L.smallMetalRound = IniFloat("Small", "fMetalRoundMul", dmg::L.smallMetalRound);
    dmg::L.rvPanels = IniBool("RVs", "bPanels", dmg::L.rvPanels);  // Q26 (core/rv.h)
    dmg::L.rvGroups = IniBool("RVs", "bOwnGroup", dmg::L.rvGroups);
    dmg::L.rvLipCm = IniFloat("RVs", "fEdgeCm", dmg::L.rvLipCm);  // Q34 (core/lips.h)
    dmg::L.sheetLipCm = IniFloat("Shacks", "fEdgeCm", dmg::L.sheetLipCm);
    {
        char sm[512] = {0};
        GetPrivateProfileStringA("RVs", "sModels", dmg::L.rvModels.c_str(), sm, sizeof sm, Ini().c_str());
        dmg::L.rvModels = sm;
    }
    dmg::L.rvHealth.frames = IniBool("RVs", "bFrames", dmg::L.rvHealth.frames);  // Q32
    dmg::L.rvHealth.panelHealth = IniFloat("RVs", "fPanelHealth", dmg::L.rvHealth.panelHealth);
    dmg::L.rvRules.health = dmg::L.rvHealth.panelHealth;
    dmg::L.rvRules.sheetRoundMul = IniFloat("RVs", "fRoundMul", dmg::L.rvRules.sheetRoundMul);
    dmg::L.rvRules.blastPerKg = IniFloat("RVs", "fBlastDamage", dmg::L.rvRules.blastPerKg);
    dmg::L.rvRules.obliterateKPa = IniFloat("RVs", "fObliterateKPa", dmg::L.rvRules.obliterateKPa);
    dmg::L.rvRules.roundDamage = dmg::L.plankRules.roundDamage;
    dmg::L.rvRules.meleeMul = dmg::L.plankRules.meleeMul;
    dmg::L.rvRules.followBoards = dmg::L.plankRules.followBoards;
    dmg::L.rvRules.followDamage = dmg::L.plankRules.followDamage;
    dmg::L.rvRules.followCm = dmg::L.plankRules.followCm;
    dmg::L.rvReachCm = IniFloat("RVs", "fReachCm", dmg::L.rvReachCm);
    {
        // [Toughness]: an old INI has none of it: all 1
        std::string set;
        for (int k = 0; k < dmg::kTCount; ++k)
        {
            dmg::ToughKind& t = dmg::g_tough[k];
            float x = 1.f;
            char raw[32] = {};
            GetPrivateProfileStringA("Toughness", t.key, "", raw, sizeof raw, Ini().c_str());
            t.x = IniNumber("Toughness", t.key, x) ? std::min(dmg::kToughMax, std::max(dmg::kToughMin, x)) : 1.f;
            if (raw[0] && t.x != x)
                Log("[Toughness] %s=%s: taken as %g (from %g to %g)", t.key, raw, (double)t.x, (double)dmg::kToughMin, (double)dmg::kToughMax);
            char b[48];
            if (t.x != 1.f)
                snprintf(b, sizeof b, " %s=%g", t.key, (double)t.x), set += b;
        }
        dmg::ToughApply();
        if (!set.empty())
            Log("toughness:%s", set.c_str());
    }
    // Q26 stretch (core/dents.h): swings dent the sheets of shacks and RVs
    dmg::L.rvRules.dents = dmg::L.shackRules.dents = IniBool("Rules", "bMetalDents", true);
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
    {
        // Q24: the island listener and the moved-body callback find no reference for our pieces (game_pieces.h IslandRefFor)
        int n = 0;
        for (UInt32 site : {0x006243AAu, 0x006244DDu, 0x00624612u, 0x006247C9u, 0x00577469u, 0x0062B50Cu})
        {
            uint8_t* b = (uint8_t*)(uintptr_t)site;
            if (b[0] == 0xE8 && site + 5 + *(int32_t*)(b + 1) == 0x0056F930)
                n += WriteCall(site, (void*)&dmg::IslandRefFor) ? 1 : 0;
        }
        Log("island listener and moved-body callback skip our pieces: %d of 6 calls", n);
        // Q34: our loose pieces never hurt the player (game_pieces.h MetRefFor, HitEntries)
        auto is = [](UInt32 site, UInt32 to) {
            const uint8_t* b = (const uint8_t*)(uintptr_t)site;
            return b[0] == 0xE8 && site + 5 + *(const int32_t*)(b + 1) == to;
        };
        const bool a = is(0x008B9064u, 0x0056F930u) && WriteCall(0x008B9064u, (void*)&dmg::MetRefFor);
        const bool c = is(0x00623FF1u, 0x006238B0u) && WriteCall(0x00623FF1u, (void*)&dmg::HitEntries);
        Log("loose pieces spare the player (H13 0x008B9064, H14 0x00623FF1): %s, %s", a ? "on" : "FAILED", c ? "on" : "FAILED");
    }
    {
        UInt32* slot = (UInt32*)(uintptr_t)(0x0102F55C + 0x1CC);
        DWORD old;
        bool h12 = false;
        if (*slot && VirtualProtect(slot, 4, PAGE_READWRITE, &old))
        {
            g_set3dNext = *slot;  // another mod's there stays in the chain
            *slot = (UInt32)(uintptr_t)&NvdSet3D;
            VirtualProtect(slot, 4, old, &old);
            h12 = true;
        }
        Log("pieces leave before their object's 3D (H12, Set3D %08X): %s", (unsigned)g_set3dNext, h12 ? "on" : "FAILED");
    }
    // game units to Havok's: the global 0x011C582C the pick's point setters multiply by (0x004A3E90)
    float toHavok = *(float*)0x011C582C;
    bool h5 = IniBool("Rules", "bRaysThroughHoles", true) && toHavok > 0.f && rays::Install(1.f / toHavok);
    Log("rays (H5, bhkWorld +0xC8): %s; Havok scale %.7f (1/%.5f)", h5 ? "on" : "off or FAILED", toHavok, 1.f / toHavok);
    bool h7 = dmg::L.melee && Patch8(0x008AFAED, (void*)&NvdMeleeStub, kGateCall);
    Log("melee (H7 0x008AFAED): %s", h7 ? "on" : dmg::L.melee ? "FAILED" : "off in the INI");
    bool h8 = (claws::S.on || (dmg::L.melee && dmg::L.small)) && Patch8(0x008997E4, (void*)&NvdClawStub, kPlayerCall);
    Log("creature swings (H8 0x008997E4): %s; [Creatures] sModels %s as %08X, reach %.0f, break through %s", h8 ? "on" :
        claws::S.on ? "FAILED" : "off in the INI", claws::S.models.c_str(), (unsigned)claws::S.weapon, (double)claws::S.reach,
        claws::S.breakThrough ? "on" : "off");
    // H9: the melee procedure's give-up timer; only the call we know
    bool h9 = false;
    if (claws::S.on && claws::S.breakThrough)
    {
        const uint8_t* b = (const uint8_t*)(uintptr_t)0x009CC307;
        if (b[0] == 0xE8 && 0x009CC307u + 5 + *(const int32_t*)(b + 1) == 0x008D7F80u)
            h9 = WriteCall(0x009CC307, (void*)&claws::GiveUpTimer) != 0;
    }
    bool h10 = false;
    if (claws::S.on)
    {
        const uint8_t* b = (const uint8_t*)(uintptr_t)0x008997BCu;
        if (b[0] == 0xE8 && 0x008997BCu + 5 + *(const int32_t*)(b + 1) == 0x008990F0u)
            h10 = WriteCall(0x008997BCu, (void*)&claws::FoundTarget) != 0;
    }
    Log("creature swings stopped by what stands between (H10): %s", h10 ? "on" : claws::S.on ? "FAILED" : "off in the INI");
    // H11: the mover's step; only the call we know
    bool h11 = false;
    if (h9)
    {
        const uint8_t* b = (const uint8_t*)(uintptr_t)0x009DC509u;
        if (b[0] == 0xE8 && 0x009DC509u + 5 + *(const int32_t*)(b + 1) == 0x009DDC00u)
            h11 = WriteCall(0x009DC509u, (void*)&claws::MoverStep) != 0;
    }
    Log("their walk kept while the path fails (H11 0x009DC509): %s", h11 ? "on" : h9 ? "FAILED" : "off");
    Log("creatures coming in (H9 0x009CC307): %s", h9 ? "on" : claws::S.on && claws::S.breakThrough ? "FAILED" : "off in the INI");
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
    if (c == "spare" && t.size() >= 3)
    {
        dmg::L.piecesSpare = t[2] != "0";  // Q34, for the lab: with 0 a loose piece hurts the player as before
        modlab::Out("loose pieces spare the player: %d", dmg::L.piecesSpare);
        return 1;
    }
    if (c == "lip" && t.size() >= 3)
    {
        dmg::L.rvLipCm = dmg::L.sheetLipCm = (float)atof(t[2].c_str());  // Q34, for the lab: for things first hit after this
        modlab::Out("open edges folded %.1f cm", dmg::L.rvLipCm);
        return 1;
    }
    if (c == "throw" && t.size() >= 3)
    {
        // nvd throw <m/s> [within]: every loose piece near the player thrown at their middle (Q34: does it hurt them)
        const float v = (float)atof(t[2].c_str()), within = t.size() >= 4 ? (float)atof(t[3].c_str()) : 500.f;
        const float* a = g::Pos(g::Player());
        const float perHk = 1.f / dmg::hk::ToHk(1.f);
        int n = 0;
        for (dmg::LivePiece& lp : dmg::g_live)
        {
            if (!dmg::hk::HavokOf(lp.body))
                continue;
            float q[3];
            dmg::hk::BodyPos(lp.body, q);
            float d[3] = {a[0] - q[0] * perHk, a[1] - q[1] * perHk, a[2] + 60.f - q[2] * perHk};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (l < 1.f || l > within)
                continue;
            const float k = v * lp.kg / nvd::kMetresPerUnit / l;
            const float imp[3] = {d[0] * k, d[1] * k, d[2] * k};
            dmg::hk::Activate(lp.body);
            ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp.body, imp);
            ++n;
        }
        modlab::Out("throw: %d pieces", n);
        modlab::Value("thrown", (float)n);
        return 1;
    }
    if (c == "matat" && t.size() >= 8)
    {
        // nvd matat X Y Z X Y Z: the Havok material of what the line meets first (collidable: shape +0, its user data +8 the
        // bhkShape, its material +0x10)
        float a[3], b[3];
        for (int k = 0; k < 3; ++k)
            a[k] = (float)atof(t[2 + k].c_str()), b[k] = (float)atof(t[5 + k].c_str());
        void* coll = nullptr;
        const float f = g::Ray(a, b, 6, &coll);
        void* sh = f < 1.f && coll ? *(void**)coll : nullptr;
        void* wrap = sh && !IsBadReadPtr(sh, 0xC) ? *(void**)((char*)sh + 8) : nullptr;
        const int m = wrap && !IsBadReadPtr(wrap, 0x14) ? (int)(*(UInt32*)((char*)wrap + 0x10) & 0x1F) : -1;
        void* r = claws::RefOfCollidable(f < 1.f ? coll : nullptr);
        modlab::Out("matat: material %d of %08X", m, r ? (unsigned)g::Id(r) : 0u);
        modlab::Value("mat", (float)m);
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
            modlab::Out("piece %d of %08X: node at %.1f %.1f %.1f, body at %.2f %.2f %.2f (Havok), in world %d, hangs %d %d, parent %p "
                        "hang %p node's %p",
                        k, lp.id, w.t[0], w.t[1], w.t[2], hp[0], hp[1], hp[2],
                        dmg::hk::HavokOf(lp.body) && *(void**)((char*)dmg::hk::HavokOf(lp.body) + 0x08) ? 1 : 0,
                        dmg::HangOn(lp.id) == lp.parent, g::Parent(lp.node) == lp.parent, lp.parent, dmg::HangOn(lp.id),
                        g::Parent(lp.node));
            if (lp.loose)  // Q24: a fallen board or sheet: its health, holes, box (half sizes, units) and how it lies
                modlab::Out("  loose %d: board %d %s, health %.1f of %.1f, holes %zu, squares open %d, half %.1f %.1f %.1f, up %.2f, along %.2f",
                            k, lp.loose->board, lp.loose->B.sheet ? "sheet" : "wood", lp.loose->P.hp, lp.loose->P.hpMax,
                            lp.loose->B.rec.holes.size(), lp.loose->B.rec.OpenCells(), lp.h[0], lp.h[1], lp.h[2], w.r[8], w.r[6]);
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
        modlab::Value("lastx", dmg::g_lastHitLocal[0]), modlab::Value("lasty", dmg::g_lastHitLocal[1]),
            modlab::Value("lastz", dmg::g_lastHitLocal[2]);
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
        modlab::Value("loosehits", (float)C.looseHits), modlab::Value("loosegaps", (float)C.looseGaps),
            modlab::Value("loosebroken", (float)C.looseBroken), modlab::Value("looserecuts", (float)C.looseRecuts),
            modlab::Value("looseblasts", (float)C.looseBlasts), modlab::Value("looseswings", (float)C.looseSwings),
            modlab::Value("loosesplinters", (float)C.looseSplinters),
            modlab::Value("looseobliterated", (float)C.looseObliterated);
        modlab::Value("crswings", (float)claws::N.swings), modlab::Value("clawswings", (float)claws::N.clawSwings),
            modlab::Value("clawhits", (float)claws::N.hits), modlab::Value("clawmisses", (float)claws::N.misses),
            modlab::Value("clawforced", (float)claws::N.forced), modlab::Value("clawfar", (float)claws::N.notOurs),
            modlab::Value("clawrefused", (float)claws::N.refused), modlab::Value("clawholds", (float)claws::N.holds),
            modlab::Value("clawheldoff", (float)claws::N.heldOff), modlab::Value("clawreached", (float)claws::N.reached),
            modlab::Value("clawstuck", (float)claws::N.stuck), modlab::Value("clawwalled", (float)claws::N.walled), modlab::Value("clawraked", (float)claws::N.raked), modlab::Value("clawroofs", (float)claws::N.roofs), modlab::Value("clawflung", (float)dmg::C.piecesFlung), modlab::Value("clawboth", (float)claws::N.both), modlab::Value("clawpeople", (float)claws::N.people), modlab::Value("clawclimbs", (float)claws::N.climbs), modlab::Value("clawchased", (float)claws::N.chased), modlab::Value("clawrenewed", (float)claws::N.renewed);
        modlab::Value("vehiclewipes", (float)C.vehicleWipes), modlab::Value("rvmodels", (float)C.rvModels),
        modlab::Value("rvobliterated", (float)C.rvObliterated), modlab::Value("rvwipes", (float)C.rvWipes), modlab::Value("groundlifts", (float)C.groundLifts), modlab::Value("piecesfreed", (float)C.piecesFreed), modlab::Value("piecesgentle", (float)C.piecesGentle), modlab::Value("piecesshoved", (float)C.piecesShoved), modlab::Value("islandskips", (float)C.islandSkips), modlab::Value("spared", (float)C.spared);
        modlab::Value("restwoken", (float)dmg::g_restWoken), modlab::Value("restcopies", (float)dmg::g_restCopies),
            modlab::Value("restsettled", (float)dmg::g_restSettled), modlab::Value("restfails", (float)dmg::g_restFails),
            modlab::Value("restfalling", (float)dmg::RestMoving()), modlab::Value("restout", (float)dmg::g_rest.size()),
            modlab::Value("restpushed", (float)dmg::g_restPushed), modlab::Value("restbroken", (float)dmg::g_restBroken),
            modlab::Value("restletgo", (float)dmg::g_restLetGo), modlab::Value("restms", (float)dmg::g_restMsMax), modlab::Value("unloadpieces", (float)dmg::g_unloadPieces),
            modlab::Value("unloadcopies", (float)dmg::g_unloadCopies), modlab::Value("unloadoff", (float)dmg::g_unloadOff), modlab::Value("restlost", (float)std::count_if(dmg::g_things.begin(), dmg::g_things.end(), [](const auto& t) { return t.second.lost; }));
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
    // v2: a board model's boards and pieces (planks REF); one board, or all, given no health left (breakboard REF N|all:
    // the next rebuild blows its pieces off and drops whatever hung on them)
    if ((c == "planks" || c == "breakboard") && t.size() >= 3)
    {
        void* ref = RefArg(t[2]);
        if (ref && c == "breakboard")
            dmg::Find(ref, 9, true);  // WOOD: made now if no round has hit it yet
        auto it = ref ? dmg::g_objs.find(g::Id(ref)) : dmg::g_objs.end();
        if (it == dmg::g_objs.end() || !it->second.planks)
        {
            modlab::Out("%s %s: no boards (%s)", c.c_str(), t[2].c_str(), it == dmg::g_objs.end() ? "no record" : "not a board model");
            modlab::Value("boards", 0);
            return 1;
        }
        dmg::Obj& o = it->second;
        nvd::Planks& pl = *o.planks;
        if (c == "breakboard" && t.size() >= 4)
        {
            int n = 0;
            for (nvd::BoardPiece& p : pl.pieces)
                if (!p.fallen && (t[3] == "all" || std::atoi(t[3].c_str()) == p.board))
                {
                    p.hp = 0, ++n;
                    float d[3] = {0, 0, 0};
                    d[pl.f.k] = -1;  // pushed straight back
                    std::copy(d, d + 3, p.push);
                }
            ++o.rec.version;
            modlab::Out("breakboard %08X %s: %d pieces out of health", o.id, t[3].c_str(), n);
        }
        modlab::Out("planks %08X: %u boards (%d standing), %u pieces, %d standing, %d of them on the ground; %d touching pairs; "
                    "counters: gaps %u, board hits %u, cut apart %u, blown off %u, pieces fallen %u, fails %u, swings %u, blasts %u",
                    o.id, (unsigned)pl.planks.size(), pl.BoardsStanding(), (unsigned)pl.pieces.size(), pl.Standing(), pl.Ground(),
                    pl.contacts, dmg::C.plankGaps, dmg::C.plankHits, dmg::C.boardSplits, dmg::C.boardsBroken, dmg::C.planksFell,
                    dmg::C.plankFails, dmg::C.boardSwings, dmg::C.boardBlasts);
        const nvd::Frame& f = pl.f;
        for (size_t b = 0; b < pl.planks.size(); ++b)
        {
            const nvd::Board& P = pl.planks[b];
            float open = 0, across = 0;
            nvd::BoardWear(P, open, across);
            float hp = 0, hpMax = 0;
            int pieces = 0, standing = 0, ground = 0;
            std::set<int> touched;  // the boards its standing pieces touch
            for (size_t i = 0; i < pl.pieces.size(); ++i)
                if (pl.pieces[i].board == (int)b)
                {
                    const nvd::BoardPiece& q = pl.pieces[i];
                    ++pieces, hpMax += q.hpMax;
                    if (!q.fallen)
                    {
                        ++standing, hp += q.hp, ground += q.ground;
                        for (int x : pl.touch[i])
                            touched.insert(pl.pieces[(size_t)x].board);
                    }
                }
            std::string tl1;
            for (int x : touched)
                tl1 += " " + std::to_string(x);
            bool broken = false;
            for (const nvd::BoardPiece& q : pl.pieces)
                broken = broken || (q.board == (int)b && q.broken);
            modlab::Out("  board %u: %s%s, touches%s, centre %.1f %.1f %.1f, face %.3f %.3f, open %.3f, across %.3f, health %.0f of "
                        "%.0f, pieces %d standing %d, holes %u",
                        (unsigned)b, P.fallen ? (broken ? "broken" : "fallen") : (broken ? "standing (part blown off)" : "standing"),
                        ground ? " on the ground" : "", tl1.c_str(), P.c[0], P.c[1], P.c[2],
                        (P.c[f.u] - f.lo[f.u]) / std::max(1e-3f, f.hi[f.u] - f.lo[f.u]),
                        (P.c[f.v] - f.lo[f.v]) / std::max(1e-3f, f.hi[f.v] - f.lo[f.v]), open, across, hp, hpMax, pieces, standing,
                        (unsigned)P.rec.holes.size());
            if (o.shack || o.rv || o.small != nvd::SmallKind::None)
            {
                // Q23: what it is and where (world), its thin axis (world), and the pieces it holds up (Q26: an RV's panels too)
                void* root = dmg::At3D(ref);
                float wc[3] = {P.c[0], P.c[1], P.c[2]}, wn[3] = {P.a[2][0], P.a[2][1], P.a[2][2]};
                if (root)
                {
                    const g::Xf x = g::World(root);
                    x.Apply(P.c, wc);
                    x.Rotate(P.a[2], wn);
                }
                float deep = 0;
                for (const nvd::Dent& dn : P.dents)
                    deep = std::max(deep, std::fabs(dn.depth));
                modlab::Out("    shack piece %u: %s %.0f x %.0f x %.0f cm, %.0f kg, world %.1f %.1f %.1f, normal %.3f %.3f %.3f, dents %u "
                            "deepest %.1f cm", (unsigned)b, P.sheet ? "sheet" : "wood", nvd::Cm(2 * P.h[0]), nvd::Cm(2 * P.h[1]),
                            nvd::Cm(2 * P.h[2]), P.kg, wc[0], wc[1], wc[2], wn[0], wn[1], wn[2], (unsigned)P.dents.size(),
                            nvd::Cm(deep / nvd::kBoardScale));
            }
        }
        if (o.small != nvd::SmallKind::None)  // Q36: where it is now, how upright, its dents and holes, whether a copy is out
        {
            const g::Xf w = dmg::At3D(ref) ? g::World(dmg::At3D(ref)) : g::Xf();
            float at[3], dents = 0, holes = 0, open = 0;
            w.Apply(o.mid, at);
            for (const nvd::Board& b : pl.planks)
                dents += (float)b.dents.size(), holes += (float)b.rec.holes.size(), open += (float)b.rec.OpenCells();
            modlab::Value("small", (float)o.small), modlab::Value("units", (float)pl.unitKg.size());
            modlab::Value("wx", at[0]), modlab::Value("wy", at[1]), modlab::Value("wz", at[2]), modlab::Value("upright", w.r[8]);
            modlab::Value("dents", dents), modlab::Value("holes", holes), modlab::Value("opened", open);
            modlab::Value("copy", dmg::CopyNode(o.id) ? 1.f : 0.f), modlab::Value("bodyout", o.collisionOut ? 1.f : 0.f);
        }
        if (o.shack)
            modlab::Value("sheets", (float)nvd::Sheets(pl)), modlab::Value("shack", 1);
        if (o.rv)
            modlab::Value("rv", 1), modlab::Value("panels", (float)pl.planks.size()), modlab::Value("standing", (float)pl.Standing()),
                modlab::Value("obliterated", (float)pl.obliterated), modlab::Value("chassis", pl.restGone ? 0.f : 1.f);
        {
            float gu = 0, gv = 0;
            const float gr = nvd::WidestGap(pl, gu, gv, 20.f);  // 20 units in: inside the collision box, off the ground
            modlab::Out("  widest gap: %.1f units clear at %.1f %.1f (face %.3f %.3f)", gr, gu, gv,
                        (gu - f.lo[f.u]) / std::max(1e-3f, f.hi[f.u] - f.lo[f.u]), (gv - f.lo[f.v]) / std::max(1e-3f, f.hi[f.v] - f.lo[f.v]));
            modlab::Value("gapr", gr), modlab::Value("gapu", gu), modlab::Value("gapv", gv);
        }
        UInt32 shown = 0;  // the triangles the object's own shapes show now (from their last cut)
        for (const dmg::Piece& p : o.pieces)
            shown += p.tris ? p.tris : (UInt32)p.orig.Tris();
        modlab::Value("shown", (float)shown);
        modlab::Value("boards", (float)pl.planks.size());
        modlab::Value("tough", pl.rules.tough);
        modlab::Value("boardsstanding", (float)pl.BoardsStanding());
        modlab::Value("pieces", (float)pl.pieces.size());
        modlab::Value("standing", (float)pl.Standing());
        int up = 0;  // Q32: an RV's frame sections still standing
        for (const nvd::BoardPiece& P : pl.pieces)
            up += pl.planks[(size_t)P.board].frame && !P.fallen;
        modlab::Value("frames", (float)pl.frames), modlab::Value("framesup", (float)up);
        modlab::Value("ground", (float)pl.Ground());
        modlab::Value("touching", (float)pl.contacts);
        modlab::Value("gaps", (float)dmg::C.plankGaps);
        modlab::Value("boardhits", (float)dmg::C.plankHits);
        modlab::Value("boardsplits", (float)dmg::C.boardSplits);
        modlab::Value("boardsbroken", (float)dmg::C.boardsBroken);
        modlab::Value("boardsfell", (float)dmg::C.planksFell);
        modlab::Value("plankfails", (float)dmg::C.plankFails);
        modlab::Value("boardswings", (float)dmg::C.boardSwings);
        modlab::Value("boardblasts", (float)dmg::C.boardBlasts);
        return 1;
    }
    // `nvd shapes REF`: what its 3D shows now: each shape, its data, triangles, and whether that data is a cut of ours. The
    // values: shapes, tris, cut, and shapeid, a number that changes when any of its shapes is another one.
    if (c == "shapes" && t.size() >= 3)
    {
        void* ref = RefArg(t[2]);
        void* root = ref ? g::Node(ref) : nullptr;
        if (!g::LiveObject(root))
        {
            modlab::Out("shapes %s: no 3D", t[2].c_str());
            return 1;
        }
        int n = 0, tris = 0, cut = 0;
        uint32_t ids = 2166136261u;
        g::ForGeometry(root, [&](void* s) {
            void* d = g::GeomData(s);
            nvd::Mesh m;
            g::ReadMesh(s, g::Xf(), m);
            const bool ours = dmg::g_cutData.count(d) != 0;
            ++n, tris += (int)m.Tris(), cut += ours;
            ids = (ids ^ (uint32_t)(uintptr_t)s) * 16777619u;
            modlab::Out("shape %p data %p tris %d%s", s, d, (int)m.Tris(), ours ? " cut" : "");
        });
        modlab::Value("shapes", (float)n), modlab::Value("shapetris", (float)tris), modlab::Value("shapecut", (float)cut);
        modlab::Value("shapeid", (float)(ids & 0xFFFFFF));
        modlab::Value("rootid", (float)(((uint32_t)(uintptr_t)root >> 4) & 0xFFFFFF));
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
        modlab::Value("tough", r.tough);
        modlab::Value("open", (float)r.OpenCells());
        modlab::Value("cells", (float)(r.nu * r.nv));
        float sideOpen = 0;  // Q36: its faces' open squares (a crate, a sign, a chain-link corner)
        for (const nvd::Record& q : o.sides)
            sideOpen += (float)q.OpenCells();
        modlab::Value("sideopen", sideOpen);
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
        if (o->planks && o->rec.shape == nvd::Shape::Panel)
        {
            // v2: the board under the swing (as OnSwing): its hole and the weapon's damage on its health
            std::vector<int> struck;
            const int k = nvd::BoardsSwing(*o->planks, p, n, sw, dmg::WeaponDamage(weap) * (power ? nvd::kSwingPower : 1.f), dmg::L.ragged,
                                           nvd::SwingFollow(o->planks->rules, dmg::WeaponType(weap), dmg::WeaponDamage(weap)), &struck);
            if (k >= 0)
                ++o->rec.version, ++dmg::C.boardSwings, dmg::C.boardFollows += (UInt32)(struck.size() - 1);
            modlab::Value("swstruck", (float)struck.size());
            std::string sb;
            for (int x : struck)
                sb += " " + std::to_string(o->planks->pieces[(size_t)x].board);
            modlab::Out("swing: boards struck:%s", sb.c_str());
            modlab::Value("swpiece", (float)k);
            modlab::Value("swboard", k >= 0 ? (float)o->planks->pieces[(size_t)k].board : -1.f);
            modlab::Value("swhp", k >= 0 ? o->planks->pieces[(size_t)k].hp : 0.f);
            opened = k >= 0;
        }
        else if (o->rec.shape == nvd::Shape::Panel)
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
        if (dmg::L.small)  // (as H8 does in play)
            modlab::Value("fencehit", claws::SwingFences(g::Player(), claws::WeaponOf(g::Player()), false) ? 1.f : 0.f);
        modlab::Out("melee: %s", hit ? "hit something" : "nothing hit");
        modlab::Value("meleehit", hit ? 1.f : 0.f);
        return 1;
    }
    if (c == "tough")  // nvd tough [KEY X]: [Toughness] for objects not hit yet (`nvd tough fRVs 2`)
    {
        for (int k = 0; t.size() >= 4 && k < dmg::kTCount; ++k)
            if (t[2] == dmg::g_tough[k].key)
                dmg::g_tough[k].x = (float)std::atof(t[3].c_str());
        dmg::ToughApply();
        for (int k = 0; k < dmg::kTCount; ++k)
            modlab::Value(dmg::g_tough[k].key, k ? dmg::Tough(k) : dmg::g_tough[0].x);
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
    if (c == "clawattack" && t.size() >= 4)
    {
        // nvd clawattack <ref|tag> <group>: the creature starts that attack as the melee procedure would (TryAttack)
        void* ref = RefArg(t[2]);
        const int gid = claws::GroupId(t[3]);
        const bool ok = ref && claws::TryAttack(ref, gid);
        modlab::Out("clawattack %s (%d): %s", t[3].c_str(), gid, ok ? "started" : "refused");
        modlab::Value("attack", ok ? 1.f : 0.f), modlab::Value("group", (float)gid);
        return 1;
    }
    if (c == "formstrings" && t.size() >= 3)
    {
        // nvd formstrings <ref|tag>: the strings its base form points to in its first 0x200 bytes (finding a record's
        // fields at run time: the deathclaw check's model and name)
        void* ref = RefArg(t[2]);
        void* base = ref ? g::Base(ref) : nullptr;
        if (!base)
            return 1;
        modlab::Out("base %08X type %02X", (unsigned)g::Id(base), (unsigned)g::Type(base));
        for (unsigned off = 0; off < 0x200; off += 4)
        {
            const char* q = *(const char**)((char*)base + off);
            if ((uintptr_t)q < 0x10000 || IsBadReadPtr(q, 8))
                continue;
            int n = 0;
            while (n < 80 && !IsBadReadPtr(q + n, 1) && q[n] >= 32 && q[n] < 127)
                ++n;
            if (n >= 3 && (n == 80 || q[n] == 0))
                modlab::Out("  +%03X %.80s", off, q);
            void* f = *(void**)((char*)base + off);
            if (!IsBadReadPtr(f, 0x10) && g::Type(f) == 0x2B && f != base)
                modlab::Out("  +%03X a creature form %08X", off, (unsigned)g::Id(f));
        }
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
    if ((c == "watchpos" || c == "watchparent") && t.size() >= 3)
    {
        // nvd watchpos REF: a hardware watch on the ref's position (x at +0x30): the first writes log their code and
        // callers (lab: who moves a reference our pieces belong to). watchparent: on its 3D root's parent instead (+0x18)
        void* r = g::Form(modlab::Hex(t[2]));
        if (!r)
            return 1;
        static bool veh = false;
        if (!veh)
        {
            veh = true;
            struct H
            {
                static LONG WINAPI Fn(EXCEPTION_POINTERS* e)
                {
                if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(e->ContextRecord->Dr6 & 0xF))
                    return EXCEPTION_CONTINUE_SEARCH;
                static int n = 0;
                if (n++ < 12)
                {
                    char buf[400];
                    int k = snprintf(buf, sizeof buf, "watchpos: written at %08lX, stack", (unsigned long)e->ContextRecord->Eip);
                    const UInt32* sp = (const UInt32*)(uintptr_t)e->ContextRecord->Esp;
                    for (int i = 0, f = 0; i < 160 && f < 14 && k < 380; ++i)
                        if (!IsBadReadPtr(sp + i, 4) && sp[i] > 0x00401000 && sp[i] < 0x00FE0000)
                            k += snprintf(buf + k, sizeof buf - k, " %08X", sp[i]), ++f;
                    dmg::Log("%s", buf);
                }
                e->ContextRecord->Dr6 = 0;
                return EXCEPTION_CONTINUE_EXECUTION;
                }
            };
            AddVectoredExceptionHandler(1, &H::Fn);
        }
        CONTEXT ctx = {};
        ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        HANDLE th = GetCurrentThread();
        GetThreadContext(th, &ctx);
        ctx.Dr0 = (DWORD)(uintptr_t)((char*)r + 0x30);
        ctx.Dr1 = (DWORD)(uintptr_t)((char*)r + 0x34);
        if (c == "watchparent" && g::Node(r))
            ctx.Dr0 = ctx.Dr1 = (DWORD)(uintptr_t)((char*)g::Node(r) + 0x18);
        ctx.Dr7 = (1 << 0) | (1 << 2) | (1u << 16) | (3u << 18) | (1u << 20) | (3u << 22);  // DR0, DR1: on write, 4 bytes
        BOOL ok = SetThreadContext(th, &ctx);
        modlab::Out("watchpos %s: %s", t[2].c_str(), ok ? "on" : "FAILED");
        return 1;
    }
    if (c == "paint")
    {
        // Q35. nvd paint: graffiti and the like on broken objects: the triangles each has left on its object, its place, and how many
        // fallen pieces carry some
        int n = 0, refs = 0, with = 0, tris = 0;
        for (const auto& kv : dmg::g_paint)
            for (const dmg::PaintRef& pr : kv.second.refs)
            {
                void* r = g::Ref(pr.id);
                int left = 0, orig = 0;
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                if (r && g::Node(r))
                    g::ForGeometryXf(g::Node(r), g::World(g::Node(r)), [&](void* sh, const g::Xf& w) {
                        nvd::Mesh m;
                        if (!g::ReadMesh(sh, w, m))
                            return;
                        for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
                        {
                            float nn[3];
                            if (nvd::paint_detail::Area(m.v[m.idx[t]], m.v[m.idx[t + 1]], m.v[m.idx[t + 2]], nn) < 1e-4f)
                                continue;
                            ++left;
                            for (int q = 0; q < 3; ++q)
                                for (int k = 0; k < 3; ++k)
                                    lo[k] = std::min(lo[k], m.v[m.idx[t + (size_t)q]].p[k]), hi[k] = std::max(hi[k], m.v[m.idx[t + (size_t)q]].p[k]);
                        }
                    });
                std::string on;
                for (const dmg::PaintShape& ps : pr.shapes)
                    for (size_t b = 0; b < ps.paint.local.size(); ++b)
                        if (!ps.paint.local[b].idx.empty())
                            on += " " + std::to_string(b);
                (void)orig;
                modlab::Out("paint %08X on %08X: %d triangles left, box %.0f %.0f %.0f to %.0f %.0f %.0f, boards%s", pr.id, kv.first, left,
                            left ? lo[0] : 0, left ? lo[1] : 0, left ? lo[2] : 0, left ? hi[0] : 0, left ? hi[1] : 0, left ? hi[2] : 0, on.c_str());
                ++refs, n += left > 0;
            }
        for (const dmg::LivePiece& lp : dmg::g_live)
        {
            int k = 0;
            if (lp.vis)
                g::ForChildren(lp.vis, [&](void* c2) {
                    nvd::Mesh m;
                    if (!strcmp(g::NodeName(c2), dmg::kPaintName) && g::ReadMesh(c2, g::Xf(), m) && m.idx.size() > 3)
                        k += (int)m.Tris();
                });
            with += k > 0, tris += k;
            if (k)
                modlab::Out("piece of %08X board %d carries %d triangles of paint", lp.id, lp.loose ? lp.loose->board : -1, k);
        }
        modlab::Value("paint", (float)refs), modlab::Value("shown", (float)n), modlab::Value("carried", (float)with);
        modlab::Out("paint: %d refs, %d shown, %d fallen pieces carry %d triangles; found %u, written %u, on pieces %u", refs, n, with, tris,
                    dmg::g_paintFound, dmg::g_paintWrites, dmg::g_paintFell);
        return true;
    }
    if (c == "orphans" || c == "hop")
    {
        // Q33. nvd orphans: pieces of ours still drawn that nothing of ours holds any more (the eighth play: a beam and sheets in the
        // sky). nvd hop REF: the ref's 3D goes to the cell's other branch, as the game does it, and every live piece is
        // removed in the same frame (value moved).
        std::unordered_set<void*> roots, branches, held;
        for (UInt32 id : dmg::g_loaded)
            if (void* r = g::Ref(id); r && g::LiveObject(g::Node(r)))
                roots.insert(g::Node(r)), branches.insert(g::Parent(g::Node(r)));
        if (c == "hop" && t.size() >= 3)
        {
            void* r = g::Form(modlab::Hex(t[2]));
            void* root = r ? g::Node(r) : nullptr;
            void* from = root ? g::Parent(root) : nullptr;
            void* to = nullptr;
            if (from && g::Parent(from))
                g::ForChildren(g::Parent(from), [&](void* b) {
                    if (b != from && !to && !std::strcmp(g::RttiName(b), "NiNode"))
                        to = b;
                });
            branches.insert(to);
            if (to)
            {
                g::IncRef(root);
                dmg::hk::Detach(from, root);
                dmg::hk::Attach(to, root);
                g::DecRef(root);
                dmg::ClearPieces();
            }
            modlab::Out("hop %s: %p to %p", t[2].c_str(), from, to);
            modlab::Value("moved", to ? 1.f : 0.f);
            return 1;
        }
        for (const dmg::LivePiece& lp : dmg::g_live)
            held.insert(lp.node);
        for (const dmg::RestCopy& rc : dmg::g_rest)
            held.insert(rc.node);
        int n = 0, ours = 0;
        for (void* k : std::unordered_set<void*>(branches))  // and the cells' other branches
            if (k && g::Parent(k))
                g::ForChildren(g::Parent(k), [&](void* b) { branches.insert(b); });
        branches.erase(nullptr);
        for (void* b : branches)  // (some are shapes: read as a node's, their children faulted: 6 s of it in the ninth play)
            if (g::IsKind(b, "NiNode")) g::ForChildren(b, [&](void* k) {
                if (roots.count(k) || !g::IsKind(k, "BSFadeNode") || *g::NodeName(k) || !g::Collision(k))
                    return;
                ++ours;
                if (held.count(k))
                    return;
                const g::Xf w = g::World(k);
                if (n++ < 20)
                    modlab::Out("orphan %p at %.0f %.0f %.0f on %p", k, w.t[0], w.t[1], w.t[2], b);
            });
        modlab::Out("orphans: %d of %d pieces drawn", n, ours);
        modlab::Value("orphans", (float)n), modlab::Value("drawn", (float)ours);
        return 1;
    }
    if (c == "land" && t.size() >= 4)
    {
        // nvd land X Y: the terrain's height there (the player's cell's LAND); value land (-1e9 when none)
        float h = -1e9f;
        void* pc = g::Player();
        bool ok = pc && g::LandZ(g::Cell(pc), (float)atof(t[2].c_str()), (float)atof(t[3].c_str()), 0.f, h);
        modlab::Out("land %s %s: %s %.1f", t[2].c_str(), t[3].c_str(), ok ? "height" : "none", h);
        modlab::Value("land", ok ? h : -1e9f);
        return 1;
    }
    if (c == "overlaps")
    {
        // nvd overlaps [DEEP]: loose RV pieces lying in each other
        int pairs, pieces, grouped, freePairs;
        dmg::PieceOverlaps(t.size() > 2 ? (float)atof(t[2].c_str()) : 1.f, pairs, pieces, grouped, freePairs);
        modlab::Value("overlapfree", (float)freePairs);
        modlab::Value("overlappairs", (float)pairs), modlab::Value("overlappieces", (float)pieces), modlab::Value("overlapgrouped", (float)grouped);
        return 1;
    }
    if (c == "meet" && t.size() >= 3)  // nvd meet 0|1: [RVs] bPiecesMeet while it runs
    {
        dmg::L.piecesMeet = atoi(t[2].c_str()) != 0;
        return 1;
    }
    if (c == "angles" && t.size() >= 3)
    {
        // nvd angles REF...: each ref's stored angles and position against what RotAngles reads off its node (Q25)
        for (size_t i = 2; i < t.size(); ++i)
        {
            void* r = g::Form(modlab::Hex(t[i]));
            void* root = r ? g::Node(r) : nullptr;
            if (!root)
                continue;
            const float* a = (const float*)((char*)r + 0x24);
            float b[3];
            const g::Xf w = g::World(root);
            dmg::RotAngles(w, b);
            const float* p = g::Pos(r);
            modlab::Out("angles %s: stored %.4f %.4f %.4f, from its node %.4f %.4f %.4f; pos %.1f %.1f %.1f node %.1f %.1f %.1f",
                        t[i].c_str(), a[0], a[1], a[2], b[0], b[1], b[2], p[0], p[1], p[2], w.t[0], w.t[1], w.t[2]);
        }
        return 1;
    }
    if (c == "putref" && t.size() >= 9)
    {
        // nvd putref REF X Y Z AX AY AZ (radians): a placed object set down there, by the game's own calls (0x00575830 its place,
        // 0x00575700 its angles) and its 3D with it: puts back what builds Q25 to Q31 moved in a save (tools/props_home.py; the
        // console moves no static)
        void* r = g::Form(modlab::Hex(t[2]));
        void* root = r ? g::Node(r) : nullptr;
        if (!g::LiveObject(root) || !g::Parent(root))
        {
            modlab::Out("putref %s: no 3D", t[2].c_str());
            return 1;
        }
        float p[3], a[3];
        for (int k = 0; k < 3; ++k)
            p[k] = (float)atof(t[3 + k].c_str()), a[k] = (float)atof(t[6 + k].c_str());
        dmg::hk::CollisionOut(root, true);
        ((void(__thiscall*)(void*, float*))0x00575830)(r, p);
        ((void(__thiscall*)(void*, float, float, float))0x00575700)(r, a[0], a[1], a[2]);
        // its node by the game's convention (RotAngles reads the same back: `nvd angles` checks it)
        g::Xf w;
        const float sx = std::sin(a[0]), cx = std::cos(a[0]), sy = std::sin(a[1]), cy = std::cos(a[1]), sz = std::sin(a[2]), cz = std::cos(a[2]);
        const float m[9] = {cy * cz, cy * sz, -sy, sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy, cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy};
        std::copy(m, m + 9, &w.r[0]);
        for (int k = 0; k < 3; ++k)
            w.t[k] = p[k];
        w.s = g::World(root).s;
        g::SetLocal(root, g::World(g::Parent(root)).Inverse().After(w));
        dmg::hk::Update(root);
        dmg::hk::AddToWorld(r, root);
        float b[3];
        dmg::RotAngles(g::World(root), b);
        modlab::Out("putref %s: at %.1f %.1f %.1f, angles %.4f %.4f %.4f, its node reads %.4f %.4f %.4f", t[2].c_str(), p[0], p[1], p[2], a[0], a[1], a[2], b[0], b[1], b[2]);
        return 1;
    }
    if (c == "reftype" && t.size() >= 3)
    {
        // nvd reftype REF...: each ref's type and its base's type (form type bytes), whether its 3D is loaded
        for (size_t i = 2; i < t.size(); ++i)
        {
            void* r = g::Form(modlab::Hex(t[i]));
            void* base = r ? g::Base(r) : nullptr;
            modlab::Out("reftype %s: ref %02X base %02X 3d %d", t[i].c_str(), r ? g::Type(r) : 0, base ? g::Type(base) : 0,
                        r && g::Node(r) ? 1 : 0);
        }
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
            void* r = g::Ref(id);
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
            void* r = g::Ref(id);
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
            if (o->planks && o->rec.shape == nvd::Shape::Panel)
            {
                // v2: a line straight through from the front (+k), board by board (core/planks.h BoardsRound)
                float p[3], d[3] = {0, 0, 0};
                p[f.u] = u, p[f.v] = v, p[f.k] = f.hi[f.k] + 10.f;
                d[f.k] = -1;
                nvd::BoardsRoundResult br = nvd::BoardsRound(*o->planks, p, d, rd, -1, 1e30f, dmg::L.ragged);
                through += br.through && br.boards > 0, opened += br.opened;
                if (br.boards)
                    ++o->rec.version;
            }
            else if (o->rec.shape == nvd::Shape::Panel)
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
    if (c == "things" && t.size() >= 3)
    {
        // nvd things <radius>: every loaded ref (no actors) round the player: kind, base, place, angles (degrees), its 3D's box,
        // the gap under it and what is there, hidden, its model, what the mod decided
        const float rad = (float)atof(t[2].c_str());
        const float* q = g::Pos(g::Player());
        std::unordered_set<UInt32> seen;
        int n = 0;
        for (auto it = dmg::g_loaded.rbegin(); it != dmg::g_loaded.rend(); ++it)
        {
            void* r = seen.insert(*it).second ? g::Ref(*it) : nullptr;
            void* base = r ? g::Base(r) : nullptr;
            void* root = r ? g::Node(r) : nullptr;
            if (!base || !g::LiveObject(root))
                continue;
            const float* p = g::Pos(r);
            float lo[3], hi[3];
            const dmg::RestCopy* rc = dmg::CopyOf(*it);
            if ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) > rad * rad || !dmg::WorldBox(rc ? rc->vis : root, lo, hi))
                continue;
            if (rc)
                p = rc->last;
            void* on = nullptr;
            const float gap = dmg::GapUnder(r, lo, hi, 800.f, &on);
            const float* a = (const float*)((char*)r + 0x24);
            auto oi = dmg::g_objs.find(*it);
            if (++n <= 700)
                modlab::Out("thing %08X type %02X base %08X at %.0f %.0f %.0f ang %.0f %.0f %.0f size %.0f %.0f %.0f gap %.0f on %08X hidden %d | %s | %s",
                            *it, g::Type(base), g::Id(base), p[0], p[1], p[2], a[0] * 57.3f, a[1] * 57.3f, a[2] * 57.3f, hi[0] - lo[0],
                            hi[1] - lo[1], hi[2] - lo[2], gap, on ? g::Id(on) : 0, (*(UInt32*)((char*)root + 0x30) & 1) ? 1 : 0,
                            dmg::RestModel(base), rc ? (rc->still >= 90 ? "copy, still" : "copy, moving") : oi == dmg::g_objs.end() ? "-" : oi->second.planks ? (oi->second.planks->Standing() ? "boards" : "boards, all down") : "panel or lump");
        }
        modlab::Value("things", (float)n);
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
            void* r = g::Ref(id);
            if (!r || !g::Node(r) || !g::Base(r) || (g::Type(g::Base(r)) != g::kStatic && g::Type(g::Base(r)) != g::kMovableStatic))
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
    if (c == "wall" && t.size() >= 3)
    {
        // nvd wall <ref>: the placement census (Q22). The static's model bounds as Make reads them: its thin axis in
        // the world (values wnx wny wnz, the -k face looks the other way), its centre (wcx wcy wcz), its size (wu wv
        // wk, units), the rays of Q20's wall test that meet something off each face (walllo, wallhi, of 9), whether
        // its mesh is a real door's (walldoor), and the verdict (wall 1: on a wall)
        void* r = RefArg(t[2]);
        void* root = r ? g::Node(r) : nullptr;
        const dmg::ModelShapes* ms = root ? &dmg::ModelOf(g::Model(g::Base(r))) : nullptr;
        if (!ms || !ms->ok || ms->pieces.empty())
        {
            modlab::Out("wall: no 3D or model");
            return 1;
        }
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const dmg::Piece& pc : ms->pieces)
        {
            float a[3], b[3];
            nvd::Bounds(pc.orig, a, b);
            for (int k = 0; k < 3; ++k)
                lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], b[k]);
        }
        nvd::Frame f;
        nvd::MakeFrame(lo, hi, f);
        int sides[2];
        const bool flush = dmg::OnWall(root, lo, hi, f, sides);
        int shut[2];
        float dist[14];
        const bool closed = dmg::ClosedIn(root, lo, hi, f, shut, dist);
        for (int s = 0; s < 2; ++s)
            modlab::Out("wall rays off %s (out, up, along, back along, out+along, out-along, out+up): %.0f %.0f %.0f %.0f "
                        "%.0f %.0f %.0f", s ? "+k" : "-k", dist[s * 7], dist[s * 7 + 1], dist[s * 7 + 2], dist[s * 7 + 3],
                        dist[s * 7 + 4], dist[s * 7 + 5], dist[s * 7 + 6]);
        int seen[2];
        const bool both = dmg::SeenBothSides(root, lo, hi, f, seen);
        const bool on = flush || closed || !both;
        modlab::Out("wall seen: %d of 10 far rays reach the -k face clear, %d the +k face", seen[0], seen[1]);
        modlab::Value("seenlo", (float)seen[0]), modlab::Value("seenhi", (float)seen[1]);
        const g::Xf w = g::World(root);
        float axis[3] = {0, 0, 0}, n[3], mid[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])}, cw[3];
        axis[f.k] = 1;
        w.Rotate(axis, n);
        w.Apply(mid, cw);
        const bool door = dmg::g_doorMeshes.count(dmg::Lower(g::Model(g::Base(r)))) != 0;
        modlab::Out("wall %s: %s, face +k %.2f %.2f %.2f, %d of 9 short rays meet something off -k, %d off +k; %d of 7 long "
                    "rays off -k, %d off +k%s",
                    t[2].c_str(), flush ? "on a wall" : closed ? "on a building (closed in)" : !both ? "hidden behind (unseen face)" : "free", n[0], n[1], n[2], sides[0],
                    sides[1], shut[0], shut[1], door ? ", a door's mesh" : "");
        modlab::Value("shutlo", (float)shut[0]), modlab::Value("shuthi", (float)shut[1]);
        modlab::Value("closed", closed ? 1.f : 0.f);
        const char* nm[3] = {"wnx", "wny", "wnz"};
        const char* cm[3] = {"wcx", "wcy", "wcz"};
        for (int k = 0; k < 3; ++k)
            modlab::Value(nm[k], n[k]), modlab::Value(cm[k], cw[k]);
        modlab::Value("wu", (hi[f.u] - lo[f.u]) * w.s), modlab::Value("wv", (hi[f.v] - lo[f.v]) * w.s);
        modlab::Value("wk", (hi[f.k] - lo[f.k]) * w.s);
        modlab::Value("walllo", (float)sides[0]), modlab::Value("wallhi", (float)sides[1]);
        modlab::Value("walldoor", door ? 1.f : 0.f), modlab::Value("wall", on ? 1.f : 0.f);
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
            void* r = g::Ref(id);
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
    if (c == "perf")  // `nvd perf [reset]`: frame times and the mod's share since the last reset
    {
        using namespace dmg;
        if (t.size() > 2 && t[2] == "reset")
        {
            perf::Reset();
            return 1;
        }
        std::vector<float> d(perf::dts);
        std::sort(d.begin(), d.end());
        auto at = [&](double q) { return d.empty() ? 0.f : d[std::min(d.size() - 1, (size_t)(q * d.size()))]; };
        const auto& T = perf::T;
        modlab::Out("perf: %u frames; whole frame p50 %.1f p95 %.1f p99 %.1f max %.1f ms, over 20/25/33/50 ms: %u/%u/%u/%u; ours max %.1f "
                    "ms, over 1/3/8/16 ms: %u/%u/%u/%u", T.frames, at(.5), at(.95), at(.99), T.dtMost, T.dt20, T.dt25, T.dt33, T.dt50,
                    T.most, T.over1, T.over3, T.over8, T.over16);
        std::vector<perf::Zone*> by(perf::zones);
        std::sort(by.begin(), by.end(), [](const perf::Zone* a, const perf::Zone* b) { return a->most > b->most; });
        for (const perf::Zone* z : by)
            modlab::Out("perf: %-16s %7u times, %8.1f ms in all, most in a frame %6.2f", z->name, z->n, z->total, z->most);
        modlab::Value("pframes", (float)T.frames), modlab::Value("p50", at(.5)), modlab::Value("p99", at(.99)), modlab::Value("pmax", (float)T.dtMost);
        modlab::Value("dt25", (float)T.dt25), modlab::Value("dt33", (float)T.dt33), modlab::Value("dt50", (float)T.dt50);
        modlab::Value("omax", (float)T.most), modlab::Value("o3", (float)T.over3), modlab::Value("o8", (float)T.over8), modlab::Value("o16", (float)T.over16);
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
    Guarded("NV Ballistics' message", [&] {
        if (msg->type == dmg::kMsgCoverAt && msg->dataLen >= sizeof(dmg::CoverAtMsg))
            dmg::CoverAt(*(dmg::CoverAtMsg*)msg->data);
        else if (msg->type == dmg::kMsgImpact && msg->dataLen >= sizeof(dmg::ImpactMsg))
            dmg::Impact(*(const dmg::ImpactMsg*)msg->data);
    });
}

void Handle(NVSEMessage* msg)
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
    case kMessage_SaveGame:
        claws::HandBack();
        break;
    case kMessage_PreLoadGame:
    case kMessage_NewGame:
    case kMessage_ExitToMainMenu:
        dmg::Reset(), claws::Reset();
        break;
    case kMessage_MainGameLoop:
        dmg::g_loopThread = (unsigned long)GetCurrentThreadId();
        dmg::perf::thread = dmg::g_loopThread;
        if (g_on)
        {
            const std::string slow = dmg::perf::Next();
            if (!slow.empty())
                Log("%s", slow.c_str());
            dmg::Frame();
            NVD_PERF("creatures");
            claws::Frame();
        }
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
                if (base && (g::Type(base) == g::kStatic || g::Type(base) == g::kMovableStatic))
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
void OnMessage(NVSEMessage* msg)
{
    Guarded("a message", [&] { Handle(msg); });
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
    {
        auto* con = (NVSEConsoleInterface*)nvse->QueryInterface(kInterface_Console);
        claws::g_run = con ? (claws::RunLineFn)con->RunScriptLine2 : nullptr;
#ifdef NVD_TESTBUS
        TestInit(con);
#endif
    }
    return true;
}

}  // extern "C"
