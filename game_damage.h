// NV Destruction: damage in the game (tech/hooks.md H1-H3). Rounds and blasts on placed statics become damage records;
// the cut meshes are rebuilt on the main thread at the start of the next frame.
//
// H1 0x009C1EC1: ProcessHits' call of a hit object's DamageObject (8 bytes `mov eax,[edx+0x144]; call eax`), ours after
//    vanilla's: the hit (ProcessHits' [ebp-0x1C]: ref +0, point +4, normal +0x10, material +0x20) and the projectile
//    ([ebp-0x58]).
// H2 0x009B08E9: the explosion loop's call of the same (entry [ebp-8], the explosion [ebp-0xE4]).
// H3 the frame (xNVSE's main loop message): rebuilds, collapse, the counters.
#pragma once
#include "core/projectiles_api.h"
#include "core/pieces.h"
#include "core/record.h"
#include "core/shell.h"
#include "core/tiles.h"
#include "core/openings.h"  // nv-visuals patch 17
#include <cstring>
#include <memory>
#include <deque>
#include "core/tsv.h"
#include "game.h"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace dmg {

void Log(const char* fmt, ...);

// ---- data tables (plugin/data, from tools/make_data.py)
std::unordered_map<void*, nvd::Round> g_ammo;   // ammo record -> round
std::unordered_map<void*, nvd::Round> g_guns;   // energy weapon record -> round
std::unordered_map<void*, float> g_ammoBlast;   // ammo with a blast where it lands (kg TNT)
std::unordered_map<void*, float> g_expl;        // explosion record -> kg TNT
const nvp::Api* g_projectiles = nullptr;  // NV Projectiles installed (its NVProjectiles_Api): rounds that go on stay its same shot
bool g_ballistics = false;                      // NV Ballistics installed: it carries rounds through cover itself

struct Key
{
    std::string file;
    UInt32 local;
};
inline std::string Lower(std::string s)
{
    for (char& c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

void LoadTables(const std::string& dir)
{
    std::unordered_map<std::string, std::vector<std::pair<int, std::vector<std::string>>>> want;  // "file|id" -> rows
    auto ammo = nvd::ReadTsv(dir + "ammo.tsv");
    auto guns = nvd::ReadTsv(dir + "guns.tsv");
    auto expl = nvd::ReadTsv(dir + "explosions.tsv");
    std::unordered_map<std::string, nvd::Round> ammoBy, gunBy;
    std::unordered_map<std::string, float> ammoBlastBy, explBy;
    auto key = [](const std::string& file, const std::string& id) {
        return Lower(file) + "|" + std::to_string(strtoul(id.c_str(), nullptr, 16) & 0xFFFFFF);
    };
    for (auto& r : ammo.rows)
    {
        nvd::Round rd;
        rd.cls = atoi(ammo.Get(r, "class").c_str());
        rd.energy = (float)atof(ammo.Get(r, "energy_j").c_str());
        rd.diameterMm = (float)atof(ammo.Get(r, "width_mm").c_str());
        rd.pellets = atoi(ammo.Get(r, "pellets").c_str());
        rd.heat = ammo.Get(r, "heat") == "1";
        std::string k = key(ammo.Get(r, "file"), ammo.Get(r, "local_id"));
        ammoBy[k] = rd;
        float kg = (float)atof(ammo.Get(r, "explosive_kg").c_str());
        if (kg > 0)
            ammoBlastBy[k] = kg;
    }
    for (auto& r : guns.rows)
    {
        nvd::Round rd;
        rd.cls = atoi(guns.Get(r, "class").c_str());
        rd.energy = (float)atof(guns.Get(r, "energy_j").c_str());
        rd.diameterMm = (float)atof(guns.Get(r, "width_mm").c_str());
        rd.heat = guns.Get(r, "heat") == "1";
        gunBy[key(guns.Get(r, "file"), guns.Get(r, "local_id"))] = rd;
    }
    for (auto& r : expl.rows)
        explBy[key(expl.Get(r, "file"), expl.Get(r, "local_id"))] = (float)atof(expl.Get(r, "charge_kg").c_str());
    g::ForEachForm([&](void* form) {
        const char* f = g::DefiningFile(form);
        if (!f)
            return;
        uint8_t t = g::Type(form);
        if (t != 0x29 && t != 0x28 && t != 0x51)  // AMMO, WEAP, EXPL
            return;
        std::string k = Lower(f) + "|" + std::to_string(g::Id(form) & 0xFFFFFF);
        if (t == 0x29)
        {
            auto it = ammoBy.find(k);
            if (it != ammoBy.end())
                g_ammo[form] = it->second;
            auto b = ammoBlastBy.find(k);
            if (b != ammoBlastBy.end())
                g_ammoBlast[form] = b->second;
        }
        else if (t == 0x28)
        {
            auto it = gunBy.find(k);
            if (it != gunBy.end())
                g_guns[form] = it->second;
        }
        else
        {
            auto it = explBy.find(k);
            if (it != explBy.end())
                g_expl[form] = it->second;
        }
    });
    Log("data: %u of %u ammo, %u of %u energy weapons, %u of %u explosions found in the game", (unsigned)g_ammo.size(),
        (unsigned)ammo.rows.size(), (unsigned)g_guns.size(), (unsigned)guns.rows.size(), (unsigned)g_expl.size(),
        (unsigned)expl.rows.size());
}

// ---- settings ([Rules] in the INI)
struct Limits
{
    float panelMax = 560.f;    // longest side of a panel (8 m)
    float panelAcross = 350.f; // its other side (5 m): bigger is a building's wall
    float lumpMax = 300.f;     // patch (the creator, 14 Dec: rocks to break): lumps up to about 4.3 m (was 161, D4's 2 m)
    float sheetMax = 1000.f, sheetAcross = 600.f;  // patch: sheet metal (signs, scrap walls) by its largest thin shape
    float vehicleMax = 800.f;  // patch: cars, trucks and trailers as lumps up to about 11 m
    float plateMax = 175.f;    // M2 (the creator, 19 Dec): a thin METAL panel up to about 2.5 m (a stop sign 152 units
                               // with its pole, a 50 MPH sign 171) is sheet metal; bigger METAL stays whole
    float rockMax = 1400.f;    // patch (the creator, 14 Dec: "the size of rocks that we can destroy should be a lot
                               // larger, even if they're part of the terrain"): rock lumps up to about 20 m (the ground
                               // itself is landscape, not a placed object, so it never breaks)
    bool vehicleSheets = true;     // nv-visuals patch 13: [Rules] bVehicleSheets: vehicles' sides are sheet metal (holes
                                   // from any round that goes through sheet metal); chunks stay Gauss, .50 and explosives
    float vehicleSheetMax = 1600.f;  // nv-visuals patch 13: [Rules] fVehicleSheetMax: vehicles with sheet-metal sides up to
                                     // about 23 m (the Goodsprings mobile home is 15 m)
    // nv-visuals patch 14: [Rules] bCrates: closed crates (a static with "crate" in its model, not "crater") break as a
    // box of panels, thin wood or sheet metal by their surface; a crate whose lid opens (a shape named "lid") stays whole
    bool crates = true;
    // [Rules] bSheetShells: nv-visuals patch 15: a sign or fence piece whose box is too deep for one panel (a stop sign's
    // plate set at an angle to its post, 20 x 46 x 152 units; a picket fence's corner) breaks by its flat faces, each a
    // panel of its own, as a crate's faces do. Without it they were lumps of thin material: "doesn't break".
    bool sheetShells = true;
    // [Rules] fCrateBreak: share of a crate's faces shot or blown away at which the whole crate falls apart (what's left
    // of each face falls as pieces, its collision goes)
    float crateBreak = 0.15f;
    // [Rules] fCrateFaceBreak: ... or the share of any one face (a side blown out: a frag beside a crate takes ~90 % of
    // the faces nearest it, worst 42 %, and 18 % of the whole crate; 45 s of sweeping minigun fire, 30 % of one face)
    float crateFaceBreak = 0.3f;
    bool vehicles = true;      // patch: on again 14 Dec once the cavity rays were indexed and cached (the truck's rebuild
                               // 4.5 s -> 20-105 ms over 16 Gauss bites, NV Ballistics' lab); INI [Rules] bVehicles
    float thin = 0.3f;         // smallest / middle extent below this: a panel
    int perFrame = 4;          // rebuilds per frame
    float minInterval = 100.f; // ms between one object's rebuilds: rapid fire is cut together
    bool rims = true;
    bool ragged = true;   // ragged edges on open squares (record.h RaggedShapes)
    bool continueRounds = true;
    bool logHits = false;      // [Log] bHits: one log line per round on an object
    float wreck = 0.6f;        // share of a panel's squares open or fallen at which its collision goes
    bool pieces = true;        // [Rules] bPieces: fallen parts become bodies (audit/FALLING.md)
    bool blastPush = true;     // [Rules] bBlastPush: blasts shove fallen pieces (game_pieces.h PushPieces)
    bool melee = true;         // [Rules] bMelee: heavy melee swings break cover (Q2, OnSwing)
    bool collapseShake = true; // [Look] bCollapseShake: falling pieces shake the view (Q1, game_pieces.h ShakeFor)
    bool newShape = true;      // [Look] bNewShapeOnCut: a cut goes out on a new shape (nv-visuals patch 1, NewShape)
    bool backgroundCuts = true;  // [General] bBackgroundCuts: cuts on worker threads (nv-visuals patch 12, RunCut)
    bool tiles = true;         // [Look] bTiles: big cut shapes drawn as several shapes, no hole merging (nv-visuals patch 16)
    bool cavitiesAfter = true; // [Look] bCavitiesAfter: a new bite's inside walls a rebuild later, the cut at once (patch 19)
    // nv-visuals patch 17: [Rules] bVehicleOpenings: a vehicle side with an opening a person fits through gets collision
    // that follows its holes (core/openings.h); [Rules] bPosts: posts fall apart whole; [Rules] fWoodBlastReach: a
    // blast's distances on wood are divided by this (the creator, 19 Dec: grenades beside fences "might not register")
    bool vehicleOpenings = true;
    bool posts = true;
    bool woodLumps = true;      // D21: [Rules] bWoodLumps: wood lumps chip and bite, posts and beams break as panels
    // nv-visuals patch 20: [Rules] bSheetHoles: a round that holes sheet metal by its class (rifles and up, class >= the
    // material's holeClass) leaves its hole in a vehicle's side even when NV Ballistics says the round stopped there.
    // The creator (19 Dec): the curved top and bottom panels of trailers and RVs took minigun rounds without a hole;
    // NV Ballistics measures the steel along the round's line, and at the slant of a curved panel that line runs through
    // the sheet for a long way, so it answered "stopped". The round still stops (its energy goes no further).
    bool sheetHoles = true;
    bool skipFarBlasts = true;  // nv-visuals patch 17: [Rules] bSkipFarBlasts: objects a blast can't reach aren't read
} L;
constexpr int kCrateRiddled = 1;  // nv-visuals patch 14: round holes in or next to a square that count it gone (crates)

// ---- records
struct Piece
{
    nvd::Mesh orig;   // in root space
    g::Xf toRoot;
    uint16_t flags = 0;
    bool strips = false;
    void* original = nullptr;  // the shape's data before our first cut (we hold a reference)
    void* written = nullptr;   // the data we put on it last
    nvd::CutCache cache;       // each triangle's cut pieces from the last rebuild
    size_t lumpBites = 0;      // patch: the bites that reached this shape at its last cut (a lump's bites only grow)
    UInt32 tris = 0, verts = 0;  // its mesh at its last cut (a shape left as it is still counts)
    nvd::LumpCache lump;       // patch: its cavities and ray index between rebuilds (car rebuilds, 14 Dec)
    std::vector<nvd::CutCache> sideCache;  // nv-visuals patch 13: per sheet-metal side of a vehicle, its part's cut
    // nv-visuals patch 19: a bitten vehicle shape's sides as last split from its bitten mesh, and the bites they came
    // from (0: none kept). Before, every rebuild after the first bite cut the shape's bites and every side again uncached
    uint64_t bittenKey = 0;
    std::vector<nvd::Mesh> bittenSides;
    nvd::Mesh bittenRest;
    // nv-visuals patch 16: split into tiles (core/tiles.h; it stays so): its extra shapes by key (each one holds our
    // reference) and each one's last mesh; the base's (the shape's own) last mesh
    struct Tile
    {
        int64_t key = 0;
        void* shape = nullptr;
        uint64_t hash = 0;
    };
    std::vector<Tile> tiles;
    bool tiled = false;
    uint64_t baseHash = 0;
};

// nv-visuals patch 13: a vehicle's sides (core/shell.h) and each shape's triangles by side, made once per object (Make)
// and shared with its cut jobs (an object forgotten while a job is out leaves the job its own copy).
struct ShellMeshes
{
    nvd::Shell sh;
    std::vector<std::vector<nvd::Mesh>> side;  // [shape][side]
    std::vector<nvd::Mesh> rest;               // [shape]: the triangles of no side
};

struct Obj
{
    UInt32 id = 0;
    void* root = nullptr;   // the 3D root the pieces were read from (a reload makes a new one)
    nvd::Record rec;
    std::vector<Piece> pieces;
    int applied = 0;        // the record version the 3D shows
    UInt32 tris = 0, verts = 0, blasts = 0;
    bool mismatchLogged = false;  // its shape count changed: logged once
    float center[3] = {0, 0, 0}, radius = 0;  // world bounds sphere (for the ray test)
    void* collisionOut = nullptr;             // the 3D root whose collision we took out (wrecked, or standing boxes)
    void* standing = nullptr;                 // our node of fixed boxes for the part left standing (referenced)
    void* standingParent = nullptr;           // the node it hangs on: the root's parent (never the root: clones copy it)
    double lastRebuild = -1e9;                // ms (NowMs), for the rebuild interval
    float seenHour = -1.f;                    // game hours when last seen loaded (D3: the cell reset)
    bool failed = false;
    std::string model;
    UInt32 serial = 0;  // nv-visuals patch 12: this object's own number (a job finds the object it was cut for)
    bool busy = false;  // nv-visuals patch 12: a cut of it is on a worker
    bool wallsDue = false;  // nv-visuals patch 19: the last cut left new bites' inside walls for the next one
    // nv-visuals patch 13: a vehicle's sheet-metal sides, each a panel over its own triangles (empty: not a vehicle);
    // rec stays the vehicle's lump, for the chunks heavy rounds and blasts take
    std::vector<nvd::Record> sides;
    std::shared_ptr<const ShellMeshes> shell;
    // nv-visuals patch 14: a closed crate (its faces in sides; rec a lump that never bites) and whether it fell apart
    bool crate = false, crateDown = false;
    // a lump that never bites, only its faces (sides) take damage: a crate (patch 14) or a sign or fence piece (patch 15)
    bool shellOnly = false;
    int crateLogged = 0, crateFaceLogged = 0;  // the shares gone last logged, %
    bool post = false;         // nv-visuals patch 17: a post (two narrow faces), falls apart by the crates' rule
    bool vehicleOpen = false;  // nv-visuals patch 17: a vehicle whose collision is our boxes (an opening in a side)
    size_t sideBites = 0;      // nv-visuals patch 17: the lump's bites already opened in its sides (OpenBitten)
    UInt32 vehicleSig = 0;     // nv-visuals patch 17: its sides' versions when its boxes were last made
    float floorZ = 0;  bool floorKnown = false;  // nv-visuals patch 17: its floor's height (NaN: none found)
};

std::unordered_map<UInt32, Obj> g_objs;

// Our cut data -> the original it replaced. The first object of a model loaded is also the game's master copy: objects
// placed or loaded later are cloned from it and share its geometry data (lab 13 Dec: a second barricade came out with
// the first one's holes). OnSet3D puts the original back on any shape that isn't the cut object's own.
// nv-visuals patch 2 (17 Dec, a crash right after a load on a test machine): the map holds a reference on each cut it names.
// Without one, a cut freed by Reset (its shape given the original back) left its address in the map; the next load put
// a new shape's data at the same address, OnSet3D took it for our cut and gave a ShackHangingLight01 (0016B5EA) the
// barricade's mesh ("restored 0016B5EA: its shape had another object's cut", twice), and the game stopped 0.1 s later
// (exit 0xC0000409). Reset drops the cuts only the map still holds (no shape can carry them).
std::unordered_map<void*, void*> g_cutData;

// Each model's shapes read whole from its file, once (game.h LoadNif): in root space, by the shapes' walk order.
struct ModelShapes
{
    bool ok = false;
    std::vector<Piece> pieces;
    std::vector<uint16_t> verts;  // each shape's vertex count, to check against the placed 3D
};
std::unordered_map<std::string, ModelShapes> g_models;

const ModelShapes& ModelOf(const std::string& model)
{
    std::string key = Lower(model);
    auto it = g_models.find(key);
    if (it != g_models.end())
        return it->second;
    ModelShapes& ms = g_models[key];
    std::string path = "meshes\\" + model;
    void* root = g::LoadNif(path.c_str());
    if (!root)
    {
        Log("model %s: can't load %s", model.c_str(), path.c_str());
        return ms;
    }
    bool bad = false;
    g::ForGeometryXf(root, g::Xf(), [&](void* shape, const g::Xf& toRoot) {
        Piece p;
        p.toRoot = toRoot;
        g::GeomInfo gi = g::Info(shape);
        if (bad || !gi.ok || !g::ReadMesh(shape, toRoot, p.orig))
        {
            bad = true;
            return;
        }
        p.flags = gi.flags;
        p.strips = gi.strips;
        ms.verts.push_back(gi.verts);
        ms.pieces.push_back(std::move(p));
    });
    g::DecRef(root);
    ms.ok = !bad && !ms.pieces.empty();
    Log("model %s: %s, %u shapes", model.c_str(), ms.ok ? "read" : "unreadable", (unsigned)ms.pieces.size());
    return ms;
}
std::unordered_map<UInt32, std::string> g_skipped;  // ref -> why (once per ref)
// M3 (the creator, 19 Dec): "material that doesn't break" is remembered per object and material, not per object, so a
// stop sign first hit on its pole can still break when a later round strikes its plate
std::unordered_set<uint64_t> g_skippedMat;
constexpr int kMetal = 5;  // the game's METAL (Havok material list)
inline uint64_t MatKey(UInt32 id, int havok) { return (uint64_t(id) << 8) | uint64_t(havok & 0xFF); }
UInt32 g_gen = 1;     // nv-visuals patch 12: Reset makes cut jobs begun before it stale
UInt32 g_serial = 0;  // nv-visuals patch 12: each Obj's own number (Make): an object forgotten and made again isn't the job's
int g_inFlight = 0;   // nv-visuals patch 12: cut jobs handed over and not yet finished (main thread only)
UInt32 g_frame = 0;                                 // frames since the plugin started (Frame)

// the last round's hit, whatever it struck (the lab's material census reads them: nvd stats lasthit, lastmat)
UInt32 g_lastHitId = 0;
int g_lastHitMat = -1;

struct Counters
{
    UInt32 hits = 0, objHits = 0, skipped = 0, through = 0, stopped = 0, holes = 0, opened = 0, bites = 0, chips = 0, rebuilds = 0,
           rebuildFails = 0, strips = 0, continued = 0, carried = 0, inHole = 0, blasts = 0, blastsFar = 0, blastOpened = 0, fallen = 0, noRound = 0,
           wrecked = 0, repeats = 0, npcHits = 0, roundBlasts = 0, cellResets = 0, bridged = 0, coverAsks = 0, emptied = 0,
           pieces = 0, foreignStanding = 0, piecesCapped = 0, pieceFails = 0, standingBoxes = 0, swings = 0, swingBreaks = 0, swingOpened = 0,
           swingChips = 0, swingPower = 0, shakesAsked = 0, shakes = 0, newShapes = 0, inPlace = 0, stripPrunes = 0,
           tileShapes = 0, tileWrites = 0, tileOverflows = 0, sheetHoled = 0;
    float lastShake = 0, lastShakeSecs = 0;
    float rotCheck = 0;
    double rebuildMs = 0, cutMs = 0, writeMs = 0;
} C;

inline double NowMs()
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000.0 / f.QuadPart;
}

inline std::string ModelLower(void* base) { return Lower(g::Model(base)); }

// Material by the model's name, for blasts on an object no round has hit yet (a round's hit gives the real one).
inline int HavokByName(const std::string& m)
{
    if (m.find("sandbag") != std::string::npos)
        return 18;
    if (m.find("glass") != std::string::npos || m.find("window") != std::string::npos)
        return 3;
    if (m.find("car") != std::string::npos || m.find("truck") != std::string::npos || m.find("bus") != std::string::npos ||
        m.find("vehicle") != std::string::npos)
        return 20;
    if (m.find("rock") != std::string::npos || m.find("boulder") != std::string::npos)
        return 0;
    if (m.find("concrete") != std::string::npos || m.find("jersey") != std::string::npos ||
        m.find("cinder") != std::string::npos || m.find("brick") != std::string::npos)
        return 19;
    if (m.find("metal") != std::string::npos || m.find("sheet") != std::string::npos || m.find("corrug") != std::string::npos ||
        m.find("tin") != std::string::npos)
        return 17;
    if (m.find("wood") != std::string::npos || m.find("plank") != std::string::npos || m.find("fence") != std::string::npos ||
        m.find("board") != std::string::npos || m.find("barricade") != std::string::npos || m.find("shack") != std::string::npos ||
        m.find("crate") != std::string::npos)
        return 9;
    return -1;
}

bool Skip(UInt32 id, const char* why)
{
    ++C.skipped;
    if (!g_skipped.count(id))
    {
        g_skipped[id] = why;
        Log("skip %08X: %s", id, why);
    }
    return false;
}

void Restore(void* ref);

// nv-visuals patch 13 (the creator, 19 Dec: "class vehicles as sheet metal ... add that same physics we use for the
// wooden barricade"): a vehicle's sides as sheet-metal panels, held at their edges (a cut-free piece falls as a body);
// the lump record keeps taking chunks from heavy rounds and blasts as before.
// faceHavok: the game's surface material for every side (patch 14: a crate's, 9 wood or 17 sheet metal); -1: the
// vehicle rule (sheet metal, wood for a wooden cart)
void BuildShell(Obj& o, const float* lo, const float* hi, uint32_t seed, void* root, int faceHavok = -1)
{
    std::vector<const nvd::Mesh*> meshes;
    for (const Piece& p : o.pieces)
        meshes.push_back(&p.orig);
    auto sm = std::make_shared<ShellMeshes>();
    sm->sh = nvd::FindShell(meshes, lo, hi);
    if (sm->sh.sides.empty())
    {
        Log("shell %08X: no sides found, chunks only", o.id);
        return;
    }
    // nv-visuals patch 17: a vehicle's floor is a side of its own (a mobile home's: grenades on it made no hole, and the
    // collision that follows its holes needs it)
    if (faceHavok < 0 && L.vehicleOpenings)
    {
        o.floorZ = nvd::FloorHeight(meshes, lo, hi), o.floorKnown = true;
        if (nvd::AddFloor(sm->sh, meshes, o.floorZ))
            Log("shell %08X: its floor at %.0f is a side", o.id, o.floorZ);
    }
    // nv-visuals patch 17: on a crate, sign or fence (sides by their faces) the boards' edges go with their side
    sm->sh.claimEdges = faceHavok >= 0 && L.posts;
    const size_t n = sm->sh.sides.size();
    sm->side.resize(o.pieces.size());
    sm->rest.resize(o.pieces.size());
    for (size_t i = 0; i < o.pieces.size(); ++i)
        nvd::SplitShell(o.pieces[i].orig, sm->sh, sm->side[i], sm->rest[i]);
    // sheet metal, but a wooden cart (vehicles\NV_WoodCart.NIF) is wood
    const bool wood = Lower(o.model).find("wood") != std::string::npos;
    const nvd::Material* metal = nvd::MaterialFor(faceHavok >= 0 ? faceHavok : wood ? 9 : 17, nvd::Shape::Panel);
    g::Xf w = g::World(root);
    const float up[3] = {w.r[6], w.r[7], w.r[8]};
    o.sides.assign(n, nvd::Record());
    static const char* names[6] = {"-x", "+x", "-y", "+y", "-z", "+z"};
    std::string list;
    for (size_t s = 0; s < n; ++s)
    {
        const nvd::Frame& f = sm->sh.sides[s].f;
        nvd::Record& r = o.sides[s];
        nvd::InitPanel(r, f, metal, seed + 977u * (uint32_t)(s + 1));
        size_t tris = 0;
        for (size_t i = 0; i < o.pieces.size(); ++i)
            nvd::AddWood(r, sm->side[i][s]), tris += sm->side[i][s].Tris();
        nvd::FinishWood(r);
        r.edgeHeld = true;
        r.skinK = (sm->sh.sides[s].slot & 1) ? f.hi[f.k] : f.lo[f.k];  // the outside face
        if ((int)s == sm->sh.floor)
            r.skinK = f.hi[f.k];  // nv-visuals patch 17: a floor's outside is its top
        r.upU = up[f.u], r.upV = up[f.v];
        char b[96];
        std::snprintf(b, sizeof b, "%s%s %dx%d squares %zu tris %.0f deep", s ? ", " : "", (int)s == sm->sh.floor ? "floor" : names[sm->sh.sides[s].slot], r.nu, r.nv, tris, (double)f.Thick());
        list += b;
    }
    size_t rest = 0;
    for (const nvd::Mesh& m : sm->rest)
        rest += m.Tris();
    for (Piece& p : o.pieces)
        p.sideCache.assign(n, nvd::CutCache());
    o.shell = sm;
    Log("shell %08X: %u %s sides (%s); %zu tris on no side", o.id, (unsigned)n, metal ? metal->name : "?", list.c_str(), rest);
}

// nv-visuals patch 13: the side of a vehicle a point (root space) is on: within its face and near its slab, the side
// facing the hit's normal (root space, may be null) first. -1: none (the chassis, the underside).
inline int SideAt(const Obj& o, const float* p, const float* n)
{
    int best = -1;
    float bestD = 1e30f;
    for (size_t s = 0; s < o.sides.size(); ++s)
    {
        const nvd::Frame& f = o.sides[s].f;
        const float m = 6.f;
        if (p[f.u] < f.lo[f.u] - m || p[f.u] > f.hi[f.u] + m || p[f.v] < f.lo[f.v] - m || p[f.v] > f.hi[f.v] + m)
            continue;
        float d = p[f.k] < f.lo[f.k] ? f.lo[f.k] - p[f.k] : p[f.k] > f.hi[f.k] ? p[f.k] - f.hi[f.k] : 0.f;
        if (d > 40.f)  // collision shells sit outside the visible faces (rays: up to 13 units on barricades)
            continue;
        if (n && std::fabs(n[f.k]) < 0.5f)
            d += 100.f;  // facing elsewhere: only if nothing else takes it
        if (d < bestD)
            bestD = d, best = (int)s;
    }
    return best;
}

// nv-visuals patch 15: models broken by their flat faces when their box is too deep for one panel
inline bool ShellName(const std::string& m)
{
    for (const char* w : {"sign", "billboard", "fence", "roadblock", "target"})
        if (m.find(w) != std::string::npos)
            return true;
    return false;
}

// nv-visuals patch 17 and D21: a post or beam of wood broken as a panel along its length (holes, blasts, and the part
// above a shot-through base falls by the panels' support).
void BeamPanel(Obj& o, const nvd::Frame& f, const nvd::Material* m, uint32_t seed, void* root, const float* e, const char* what)
{
    nvd::InitPanel(o.rec, f, m, seed);
    for (const Piece& p : o.pieces)
        nvd::AddWood(o.rec, p.orig);
    nvd::FinishWood(o.rec);
    g::Xf w = g::World(root);
    o.rec.upU = w.r[6 + f.u], o.rec.upV = w.r[6 + f.v];
    Log("new panel %08X (%s): %s, %s, %u shapes, %.0f x %.0f x %.0f units, thin axis %d", o.id, o.model.c_str(), m->name,
        what, (unsigned)o.pieces.size(), e[0], e[1], e[2], f.k);
}

// Reads the object's 3D into pieces and its bounds into a frame. False: not something that breaks (logged once).
bool Make(void* ref, int havok, Obj& o)
{
    UInt32 id = g::Id(ref);
    void* base = g::Base(ref);
    if (!base || g::Type(base) != g::kStatic)
        return Skip(id, "not a static");
    if (g::Interior(g::Cell(ref)))
        return Skip(id, "indoors (D4: open-air cover)");
    void* root = g::Node(ref);
    if (!root)
        return Skip(id, "no 3D");
    g::Xf inv = g::World(root).Inverse();
    o = Obj();
    o.id = id;
    o.serial = ++g_serial;
    o.root = root;
    o.model = g::Model(base);
    const ModelShapes& ms = ModelOf(o.model);
    if (!ms.ok)
        return Skip(id, "its model can't be read");
    // the placed 3D must have the same shapes as the file (same count, same vertex counts)
    std::vector<void*> live;
    g::ForGeometry(root, [&](void* s) { live.push_back(s); });
    if (live.size() != ms.pieces.size())
        return Skip(id, "its 3D doesn't match its model's shapes");
    // NV Ballistics' patch (14 Dec, the three-mod play-test): after a save is loaded, a piece we had cut came back
    // still carrying the cut, and every later hit skipped it here (13 of 13 skips). Put the original back first (our
    // cut-data map), then, if the shape still differs, write the file's own mesh onto it.
    bool differs = false;
    for (size_t i = 0; i < live.size(); ++i)
        differs |= g::Info(live[i]).verts != ms.verts[i];
    if (differs)
    {
        Restore(ref);
        for (size_t i = 0; i < live.size(); ++i)
            if (g::Info(live[i]).verts != ms.verts[i])
            {
                const Piece& fp = ms.pieces[i];
                if (g::WriteMesh(live[i], fp.toRoot, fp.orig, fp.flags))
                    Log("restored %08X shape %u from its model file (it still held an old cut)", id, (unsigned)i);
            }
    }
    for (size_t i = 0; i < live.size(); ++i)
        if (g::Info(live[i]).verts != ms.verts[i])
            return Skip(id, "its 3D doesn't match its model's vertex counts");
    o.pieces = ms.pieces;
    (void)inv;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (Piece& p : o.pieces)
    {
        float a[3], b[3];
        nvd::Bounds(p.orig, a, b);
        for (int k = 0; k < 3; ++k)
            lo[k] = std::min(lo[k], a[k]), hi[k] = std::max(hi[k], b[k]);
    }
    nvd::Frame f;
    float thin = nvd::MakeFrame(lo, hi, f);
    nvd::Shape shape = thin < L.thin ? nvd::Shape::Panel : nvd::Shape::Lump;
    float scale = g::World(root).s;
    float e[3] = {(hi[0] - lo[0]) * scale, (hi[1] - lo[1]) * scale, (hi[2] - lo[2]) * scale};
    float big = std::max({e[0], e[1], e[2]}), across = std::max(e[f.u], e[f.v]) == big ? std::min(e[f.u], e[f.v]) : big;
    Log("size %08X: %.0f x %.0f x %.0f units (lo %.0f %.0f %.0f hi %.0f %.0f %.0f), thin ratio %.2f", id, e[0], e[1], e[2], lo[0],
        lo[1], lo[2], hi[0], hi[1], hi[2], thin);
    const std::string lowModel = Lower(o.model);
    const bool isCar = havok == 20 || havok == 22 || lowModel.rfind("vehicles\\", 0) == 0 ||
                       (havok < 0 && HavokByName(lowModel) == 20);
    if (isCar && !L.vehicles)
        return Skip(id, "a vehicle (cars off for now)");
    const bool vehicle = isCar;
    const bool rocky = !isCar && nvd::RockModel(lowModel) && lowModel.find("roads") == std::string::npos;
    // nv-visuals patch 14 (the creator, 19 Dec: crates you can't open should break; "if a box can open via lid we
    // probably shouldn't let it break apart"): a closed crate is a box of panels, held at its edges, like a vehicle's
    // sides. Containers (crates that open) aren't statics and never get here; a static crate with a lid shape stays whole.
    if (L.crates && !isCar && shape == nvd::Shape::Lump && lowModel.find("crate") != std::string::npos &&
        lowModel.find("crater") == std::string::npos)
    {
        bool lid = false;
        g::ForGeometry(root, [&](void* sh) { lid |= Lower(g::NodeName(sh)).find("lid") != std::string::npos; });
        if (lid)
            return Skip(id, "a crate with a lid that opens (left whole)");
        // a blast (or NV Ballistics' cover question) has no round's material: the model's name gives it (crate: wood)
        if (havok < 0)
            havok = HavokByName(lowModel);
        // plain METAL (VR testing, 19 Dec: CrateLarge01 skipped; lab: its collision is METAL, its model a wooden
        // crate): the generic material says nothing, so the name decides, as with no round (crate: wood)
        if (havok == kMetal)
            havok = HavokByName(lowModel);
        const int face = (havok == 9 || havok == 12) ? 9 : (havok == kMetal || havok == 16 || havok == 17 || havok == 23) ? 17 : -1;
        if (face < 0)
        {
            Log("crate %08X (%s): Havok material %d", id, o.model.c_str(), havok);
            return Skip(id, "a crate of a material that doesn't break");
        }
        if (big > L.lumpMax)
            return Skip(id, "too big for a crate (up to about 4.3 m)");
        const nvd::Material* m = nvd::MaterialByName(face == 9 ? "thin wood" : "sheet metal");
        float c[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
        g::World(root).Apply(c, o.center);
        o.radius = 0.5f * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) + 8.f;
        uint32_t seed = id * 2654435761u;
        nvd::InitLump(o.rec, f, m, seed);  // never bitten (o.crate): its faces take the damage
        o.crate = true;
        o.shellOnly = true;
        Log("new crate %08X (%s): %s, %u shapes, %.0f x %.0f x %.0f units", id, o.model.c_str(), m->name,
            (unsigned)o.pieces.size(), e[0], e[1], e[2]);
        BuildShell(o, lo, hi, seed, root, face);
        if (o.sides.empty())
            return Skip(id, "a crate with no faces found");
        return true;
    }
    // nv-visuals patch 15 (the creator, 19 Dec: a stop sign in front of him took no holes): a sign, billboard, fence or
    // road block whose box is too deep for one panel is broken by its flat faces, each a panel (BuildShell, as a crate's
    // faces): the stop sign SignStop02 has its plate at an angle to its post (20 x 46 x 152 units, thin ratio 0.44); a
    // picket fence's corner is two boards at a right angle. Its own material decides: wood, or sheet metal for any metal.
    // A post alone (10 x 10) finds no face of 3 squares each way and stays as before. Survey of the masters' outdoor
    // statics: tools/install/lumpscan.py (19 Dec: 45 such models, ~600 placed; trees and barrels are left out by name).
    if (L.sheetShells && !isCar && shape == nvd::Shape::Lump && big <= L.lumpMax && ShellName(lowModel))
    {
        int hv = havok >= 0 ? havok : HavokByName(lowModel);
        if (hv < 0 && lowModel.find("sign") != std::string::npos)
            hv = 17;  // a sign asked with no round's material (a blast, the cover question): sheet metal
        const int face = (hv == 9 || hv == 12) ? 9 : (hv == kMetal || hv == 16 || hv == 17 || hv == 23) ? 17 : -1;
        if (face >= 0)
        {
            const nvd::Material* m = nvd::MaterialByName(face == 9 ? "thin wood" : "sheet metal");
            float c[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
            g::World(root).Apply(c, o.center);
            o.radius = 0.5f * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) + 8.f;
            uint32_t seed = id * 2654435761u;
            if (face == 9 && L.woodLumps)
            {
                // D21 (the creator, 19 Dec): a wooden post (PBFenceEnd01, 17 x 22 x 149 units) is a panel along its length
                // like a beam, not two faces (patch 17's post rule), so shooting it through near its base drops the top
                float x[3] = {e[0], e[1], e[2]};
                std::sort(x, x + 3);
                if (nvd::PostShape(x[0], x[1], x[2]))
                {
                    BeamPanel(o, f, m, seed, root, e, "a post or beam (D21)");
                    return true;
                }
            }
            nvd::InitLump(o.rec, f, m, seed);  // never bitten (shellOnly): its faces take the damage
            o.shellOnly = true;
            BuildShell(o, lo, hi, seed, root, face);
            if (o.sides.empty() && !(L.posts && face == 9))
                return Skip(id, "a sign or fence piece with no flat face found (a post?)");
            if (o.sides.empty())
            {
                // nv-visuals patch 17 (the creator, 19 Dec: fences that never break): a wooden rail, beam or post
                // with no flat face 3 squares each way (PBFenceBeam01, 10 x 10 x 260 units) is a panel along its
                // length: holes, blasts and pieces as a board's
                o.shellOnly = o.crate = o.post = false;
                BeamPanel(o, f, m, seed, root, e, "a beam (no flat face)");
                return true;
            }
            if (L.posts && nvd::PostFaces(o.sides))
            {
                o.crate = o.post = true;  // nv-visuals patch 17: falls apart whole by the crates' rule, nothing hollow left
                Log("post %08X: %u faces at most %d squares across: falls apart whole", id, (unsigned)o.sides.size(),
                    nvd::kPostFaceMax);
            }
            Log("new faces %08X (%s): %s, %u faces, %u shapes, %.0f x %.0f x %.0f units", id, o.model.c_str(), m->name,
                (unsigned)o.sides.size(), (unsigned)o.pieces.size(), e[0], e[1], e[2]);
            return true;
        }
    }
    // nv-visuals patch 13: a vehicle with sheet-metal sides may be bigger than a vehicle lump alone (trailers, buses)
    const bool shellOk = vehicle && L.vehicleSheets && shape == nvd::Shape::Lump && big <= L.vehicleSheetMax;
    if (vehicle && shape == nvd::Shape::Lump && (big <= L.vehicleMax || shellOk))
        havok = 20;  // patch: a car is a car lump whatever its hit material (hulks are HOLLOW METAL in places)
    const bool tooBig = (shape == nvd::Shape::Panel && (big > L.panelMax || across > L.panelAcross)) ||
                        (shape == nvd::Shape::Lump &&
                         big > (vehicle ? (shellOk ? L.vehicleSheetMax : L.vehicleMax) : rocky ? L.rockMax : L.lumpMax));
    // NV Ballistics' patch (the creator, 14 Dec: the billboard "is essentially a giant piece of sheet metal ... something
    // we can shoot through"): sheet metal too big as a whole (a sign's legs and frame make its box deep) is taken by
    // its largest thin shape, up to sheetMax x sheetAcross, as a panel
    const int byName = HavokByName(lowModel);
    const bool sheetName = byName == 17 || lowModel.find("billboard") != std::string::npos ||
                           lowModel.find("sign") != std::string::npos;
    if (tooBig && !vehicle && havok < 0 && !sheetName)
    {
        // patch: asked with no round's material (NV Ballistics' cover question): not remembered, so a round can sort it
        ++C.skipped;
        return false;
    }
    // nv-visuals patch 8 (18 Dec): sign-named models only, as the design says (nv-destruction JOURNAL, 13 Dec: "sign-named
    // models take their largest thin shape"). A metal hit alone also let in buildings: Victor's shack
    // (NV_ShackVictor.NIF) was framed by its roof and every hit on its walls cut all 4 shapes along the roof's squares,
    // over the strip limit even with no round holes, so nothing was written and each hit cost 150-350 ms in the creator's
    // game (181 rebuilds); the Goodsprings water tank was taken the same way.
    if (tooBig && !vehicle && sheetName && (havok == 16 || havok == 17 || havok < 0))
    {
        int bestI = -1;
        float bestA = 0, blo[3] = {0, 0, 0}, bhi[3] = {0, 0, 0};
        for (size_t i = 0; i < o.pieces.size(); ++i)
        {
            float a[3], b[3];
            nvd::Bounds(o.pieces[i].orig, a, b);
            nvd::Frame pf;
            float pt = nvd::MakeFrame(a, b, pf);
            float area = (b[pf.u] - a[pf.u]) * (b[pf.v] - a[pf.v]);
            if (pt < L.thin && area > bestA)
                bestA = area, bestI = (int)i, std::memcpy(blo, a, sizeof blo), std::memcpy(bhi, b, sizeof bhi);
        }
        if (bestI >= 0)
        {
            for (int k = 0; k < 3; ++k)
                lo[k] = blo[k], hi[k] = bhi[k], e[k] = (hi[k] - lo[k]) * scale;
            thin = nvd::MakeFrame(lo, hi, f);
            // a sign's face shape is often a flat plane with the board a few units behind it: rounds strike the board,
            // so the panel takes in 20 units either side of the face (the billboard 001698CB: face at -82.7, hits -70.6)
            f.lo[f.k] -= 20.f, f.hi[f.k] += 20.f;
            lo[f.k] = f.lo[f.k], hi[f.k] = f.hi[f.k];
            e[f.k] = (hi[f.k] - lo[f.k]) * scale;
            havok = 17;  // sheet metal, whatever the board's own hit material (the creator: "a giant piece of sheet metal")
            shape = nvd::Shape::Panel;
            big = std::max({e[0], e[1], e[2]});
            across = std::max(e[f.u], e[f.v]) == big ? std::min(e[f.u], e[f.v]) : big;
            if (big > L.sheetMax || across > L.sheetAcross)
                return Skip(id, "too big even as sheet metal");
            Log("sheet %08X: taken by its shape %d, %.0f x %.0f x %.0f units", id, bestI, e[0], e[1], e[2]);
        }
        else
            return Skip(id, "sheet metal with no thin shape");
    }
    else if (tooBig && shape == nvd::Shape::Panel)
        return Skip(id, "too big for a panel (a building's wall?)");
    else if (tooBig)
        return Skip(id, vehicle ? "too big for a vehicle (up to about 11 m)" : rocky ? "too big for a rock (up to about 20 m)"
                                                                                       : "too big for a lump (up to about 4.3 m)");
    bool fromHit = havok >= 0;
    if (!fromHit)
        havok = sheetName && shape == nvd::Shape::Panel && byName < 0 ? 17 : HavokByName(lowModel);
    havok = nvd::SortStone(havok, shape, Lower(o.model));  // concrete is STONE in New Vegas (audit/CONCRETE.md C1)
    if (havok == kMetal && shape == nvd::Shape::Panel && big <= L.plateMax)
    {
        Log("plate %08X: METAL panel %.0f units long, taken as sheet metal (M2)", id, big);
        havok = 17;
    }
    // D21 (the creator, 19 Dec, audit/MATERIALS.md M1 (a)): wood lumps break. What grows never does; a post or beam
    // (long for its width) is a panel along its length, so a post shot through near its base falls; the rest (plank
    // piles, wall chunks) are "solid wood" lumps that chip and bite like concrete (core/rules.h)
    if (L.woodLumps && shape == nvd::Shape::Lump && !vehicle && (havok == 9 || havok == 12))
    {
        if (nvd::PlantModel(lowModel))
            return fromHit ? Skip(id, "a tree or plant (wood that grows doesn't break)") : (++C.skipped, false);
        float x[3] = {e[0], e[1], e[2]};
        std::sort(x, x + 3);
        if (nvd::PostShape(x[0], x[1], x[2]))
        {
            float c[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
            g::World(root).Apply(c, o.center);
            o.radius = 0.5f * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) + 8.f;
            BeamPanel(o, f, nvd::MaterialByName("thin wood"), id * 2654435761u, root, e, "a post or beam (D21)");
            return true;
        }
    }
    const nvd::Material* m = nvd::MaterialFor(havok, shape);
    if (m && shape == nvd::Shape::Lump && !L.woodLumps && std::strcmp(m->name, "solid wood") == 0)
        m = nullptr;  // [Rules] bWoodLumps=0: wood lumps don't break, as before D21
    if (!m && !fromHit)
    {
        // a blast or the test tool, with no round's material: not remembered, so a round can still sort it (C2)
        ++C.skipped;
        return false;
    }
    if (!m)
    {
        ++C.skipped;
        if (g_skippedMat.insert(MatKey(id, havok)).second)
            Log("skip %08X: material %d doesn't break (a round on another material may still)", id, havok);
        return false;
    }
    {
        float c[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
        g::World(root).Apply(c, o.center);
        o.radius = 0.5f * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) + 8.f;
    }
    uint32_t seed = id * 2654435761u;
    if (shape == nvd::Shape::Panel)
    {
        nvd::InitPanel(o.rec, f, m, seed);
        for (const Piece& p : o.pieces)
            nvd::AddWood(o.rec, p.orig);
        nvd::FinishWood(o.rec);
        // world up in the panel's plane: the root's rotation sends root axes to world; up = row 2 of the rotation
        g::Xf w = g::World(root);
        float up[3] = {w.r[6], w.r[7], w.r[8]};  // world z of each root axis
        o.rec.upU = up[f.u], o.rec.upV = up[f.v];
    }
    else
        nvd::InitLump(o.rec, f, m, seed);
    Log("new %s %08X (%s): %s, %u shapes, %.0f x %.0f x %.0f units, thin axis %d", shape == nvd::Shape::Panel ? "panel" : "lump",
        id, o.model.c_str(), m->name, (unsigned)o.pieces.size(), e[0], e[1], e[2], f.k);
    if (shellOk && shape == nvd::Shape::Lump)
        BuildShell(o, lo, hi, seed, root);
    return true;
}

Obj* Find(void* ref, int havok, bool create)
{
    // a disabled or deleted object (TESForm flags 0x800, 0x20) is left alone, record or not: VR testing saw hits logged
    // on a barricade after disable + markfordelete, then a fault in BaseExtraList::GetExtraData 0x00410220 (18 Dec, not
    // reproduced flat: there the rounds stopped hitting it)
    if (!ref || (g::Flags(ref) & (0x20u | 0x800u)))
        return nullptr;
    UInt32 id = g::Id(ref);
    auto it = g_objs.find(id);
    if (it != g_objs.end())
        return &it->second;
    if (!create || g_skipped.count(id) || (havok >= 0 && g_skippedMat.count(MatKey(id, havok))))
        return nullptr;
    Obj o;
    if (!Make(ref, havok, o))
        return nullptr;
    return &(g_objs[id] = std::move(o));
}

// Where a world point is in the object's own space.
inline bool ToRoot(void* ref, const float* world, float* out, const float* dirWorld = nullptr, float* dirOut = nullptr)
{
    void* root = g::Node(ref);
    if (!root)
        return false;
    g::Xf inv = g::World(root).Inverse();
    inv.Apply(world, out);
    if (dirWorld && dirOut)
    {
        inv.Rotate(dirWorld, dirOut);
        nvd::Normalize(dirOut);
    }
    return true;
}

// Is a point (object space) in an opening already: a round hole or an open square.
inline bool InOpening(const nvd::Record& r, const float* p)
{
    if (r.shape != nvd::Shape::Panel)
        return false;
    float u = p[r.f.u], v = p[r.f.v];
    int i, j;
    if (r.CellAt(u, v, i, j) && r.state[r.Index(i, j)] != nvd::kSolid)
        return true;
    if (L.ragged && nvd::InRagged(r, u, v))
        return true;
    for (const nvd::RoundHole& h : r.holes)
        if ((h.u - u) * (h.u - u) + (h.v - v) * (h.v - v) <= h.r * h.r)
            return true;
    return false;
}
inline bool InOpening(const Obj& o, const float* p) { return InOpening(o.rec, p); }

// ---- rounds that go on: a new round beyond the wall (as the ballistics mod makes them: 0x009BCA60, the muzzle check
// at 0x009BDDE9 skipped while we make it, the angles put back)
bool g_making = false;
typedef bool(__fastcall* SpawnCheckFn)(void* self, void* edx);
SpawnCheckFn g_nextSpawnCheck = nullptr;
bool __fastcall SpawnCheck(void* p, void* edx) { return g_making ? false : g_nextSpawnCheck(p, edx); }

void* GoOn(void* proj, const float* at, const float* dir, float speedShare)
{
    if (!g_nextSpawnCheck)
        return nullptr;
    float yaw = std::atan2(dir[0], dir[1]), pitch = -std::asin(std::max(-1.f, std::min(1.f, dir[2])));
    g_making = true;
    void* made = g::CreateProjectile(g::Base(proj), g::ProjOwner(proj), nullptr, g::ProjWeapon(proj),
                                     g::Point3{at[0], at[1], at[2]}, yaw, pitch, nullptr, nullptr, false, false, 0.f, 0.f, 0);
    g_making = false;
    if (made)
    {
        *(float*)((char*)made + 0x24) = pitch;
        *(float*)((char*)made + 0x2C) = yaw;
        ++C.continued;
        // NV Projectiles: the new round is the same shot, its distance and drag carried on (else it would leave at the
        // muzzle speed again, from here)
        if (g_projectiles && g_projectiles->Flying && g_projectiles->Flying() && g_projectiles->Carry(made, proj, speedShare))
            ++C.carried;
    }
    return made;
}

nvd::Round RoundOf(void* proj, bool& known)
{
    known = true;
    void* weapon = g::ProjWeapon(proj);
    auto gi = g_guns.find(weapon);
    if (gi != g_guns.end())
        return gi->second;
    if (void* ammo = g::CurrentAmmo(weapon, g::ProjOwner(proj)))
    {
        auto it = g_ammo.find(ammo);
        if (it != g_ammo.end())
            return it->second;
    }
    known = false;
    nvd::Round r;  // something unknown: a light pistol round
    r.energy = 500, r.cls = 1, r.diameterMm = 9;
    return r;
}

struct Hit
{
    void* ref;
    float point[3], normal[3];
    void* item;
    int material;
};

// ---- the bridge with NV Ballistics (tech/integration.md 2): xNVSE plugin messages from "NVBallistics", answered at
// once (Dispatch is synchronous). Both structs start with their size, so either side can grow them.
const UInt32 kMsgCoverAt = 0x4E440001;  // "ND" 1: is there an opening at this point? (before it decides)
const UInt32 kMsgImpact = 0x4E440002;   // "ND" 2: its decision, for the wall (after it decides)

struct CoverAtMsg
{
    UInt32 size;          // sizeof(CoverAtMsg)
    void* ref;            // in: the object hit
    float point[3];       // in: world point
    float dir[3];         // in: the round's line (unit)
    UInt32 breaks;        // out: 1 we model this object (it can break)
    UInt32 open;          // out: 1 the point is in an opening: the round passes with no loss
    float left;           // out: how much of the square's strength is left there (1 whole .. 0); 1 for lumps
};

struct ImpactMsg
{
    UInt32 size;          // sizeof(ImpactMsg)
    void* ref;            // the object hit
    void* proj;           // the projectile (H1 then skips this projectile on this object)
    float point[3], normal[3];
    int material;         // the hit's Havok material
    int cls;              // round class 0-6 (range and covers crossed included)
    float energy;         // joules at impact (one pellet)
    int pellets;
    UInt32 heat;          // lasers and plasma
    float diameterMm;
    UInt32 passed;        // its answer: 1 through, 0 stopped
    float dir[3];         // the round's line (unit, world)
    void* shooter;        // who fired (the player or an NPC)
    void* ammo;           // the ammo record (explosive rounds blast where they hit), or null
};

void OnRound(void* ref, const Hit* h, void* proj, const nvd::Round* over, int passed, const ImpactMsg* im);

void CoverAt(CoverAtMsg& m)
{
    ++C.coverAsks;
    m.breaks = m.open = 0;
    m.left = 1.f;
    Obj* o = m.ref ? Find(m.ref, -1, true) : nullptr;
    float p[3];
    if (!o || !ToRoot(m.ref, m.point, p))
        return;
    m.breaks = 1;
    const int si = o->sides.empty() ? -1 : SideAt(*o, p, nullptr);  // nv-visuals patch 13: a vehicle's side
    const nvd::Record& r = si >= 0 ? o->sides[si] : o->rec;
    m.open = InOpening(r, p) ? 1 : 0;
    if (r.shape == nvd::Shape::Panel)
        m.left = m.open ? 0.f : nvd::SquareLeft(r, p[r.f.u], p[r.f.v]);
}

void Impact(const ImpactMsg& m)
{
    if (!m.ref || !m.proj)
        return;
    Hit h{};
    h.ref = m.ref;
    for (int k = 0; k < 3; ++k)
        h.point[k] = m.point[k], h.normal[k] = m.normal[k];
    h.material = m.material;
    nvd::Round rd;
    rd.cls = m.cls, rd.energy = m.energy, rd.pellets = std::max(1, m.pellets), rd.heat = m.heat != 0;
    rd.diameterMm = m.diameterMm > 0 ? m.diameterMm : 9.f;
    OnRound(m.ref, &h, m.proj, &rd, m.passed ? 1 : 0, &m);
}

// nv-visuals patch 13: a blast opens a vehicle's sides too (each by its own squares' distance), as it would a sign.
int BlastSides(Obj& o, const float* p, float kgScaled, float woodUnits = 0.f)
{
    int n = 0;
    for (nvd::Record& r : o.sides)
        n += nvd::BlastPanel(r, p, kgScaled, woodUnits);
    if (n)
        ++o.rec.version, C.blastOpened += n;
    return n;
}

// A blast of kg TNT at a point in the object's own space (an explosive round's).
void RoundBlast(Obj& o, void* ref, const float* p, float kg)
{
    ++C.roundBlasts;
    float sc = std::max(0.01f, g::World(g::Node(ref)).s);
    if (o.rec.shape == nvd::Shape::Panel)
        C.blastOpened += nvd::BlastPanel(o.rec, p, kg / (sc * sc * sc));
    else if (!o.shellOnly)  // nv-visuals patch 14/15: a crate's or sign's faces take blasts, never a crater
        C.bites += nvd::BlastLump(o.rec, p, kg, o.rec.seed + 4242u + (uint32_t)o.rec.bites.size(),
                                  o.sides.empty() || !L.vehicleOpenings ? 1e30f : nvd::BlastReachUnits(kg, 350.f));
    BlastSides(o, p, kg / (sc * sc * sc));
}

// A round hit a placed object (H1).
// over / passed / im: the ballistics mod's round (class, energy at impact), its pass answer and its message (bridge,
// integration.md): the projectile isn't read then. Null / -1 when we judge the hit ourselves at H1.
void OnRound(void* ref, const Hit* h, void* proj, const nvd::Round* over = nullptr, int passed = -1, const ImpactMsg* im = nullptr)
{
    ++C.hits;
    if (!ref || !h || !proj)
        return;
    // one projectile's hit list can hold the same object twice (lab 13 Dec): one hit per projectile and object
    // (the same frame too: the game reuses a spent projectile's memory for the next shot, lab 13 Dec)
    static void* s_lastProj = nullptr;
    static void* s_lastRef = nullptr;
    static UInt32 s_lastFrame = 0;
    if (proj == s_lastProj && ref == s_lastRef && g_frame - s_lastFrame <= 1)
    {
        ++C.repeats;
        return;
    }
    s_lastProj = proj, s_lastRef = ref, s_lastFrame = g_frame;
    g_lastHitId = g::Id(ref), g_lastHitMat = h->material;  // for the lab's material census (nvd stats)
    Obj* o = Find(ref, h->material, true);
    if (!o)
        return;
    ++C.objHits;
    void* owner = im ? im->shooter : g::ProjOwner(proj);
    if (owner != g::Player())
        ++C.npcHits;  // D8: enemies break cover by the same rules
    bool known = true;
    nvd::Round rd = over ? *over : RoundOf(proj, known);
    if (!known)
        ++C.noRound;
    if (over)
        ++C.bridged;
    float dirW[3];
    if (im)
        dirW[0] = im->dir[0], dirW[1] = im->dir[1], dirW[2] = im->dir[2];
    else
        g::Direction(proj, dirW);
    float p[3], d[3];
    if (!ToRoot(ref, h->point, p, dirW, d))
        return;
    bool through = false, inHoleHit = false;
    // nv-visuals patch 13: on a vehicle, the side the round struck (by the hit's normal, in root space)
    nvd::Record* side = nullptr;
    if (!o->sides.empty())
    {
        float nW[3] = {h->normal[0], h->normal[1], h->normal[2]}, n[3];
        g::World(g::Node(ref)).Inverse().Rotate(nW, n);
        nvd::Normalize(n);
        int si = SideAt(*o, p, n);
        if (si >= 0)
            side = &o->sides[si];
        if (L.logHits && C.objHits <= 2000)
            Log("  side %d of %u (local %.1f %.1f %.1f)", si, (unsigned)o->sides.size(), (double)p[0], (double)p[1], (double)p[2]);
    }
    if (L.logHits && C.objHits <= 2000)
    {
        void* w = im ? nullptr : g::ProjWeapon(proj);
        Log("hit %08X thread %lu proj %p weapon %p", (unsigned)o->id, (unsigned long)GetCurrentThreadId(), proj, w);
        Log("  round class %d energy %.0f pellets %d", rd.cls, (double)rd.energy, rd.pellets);
        Log("  at %.1f %.1f %.1f local u %.1f v %.1f k %.1f material %d", (double)h->point[0], (double)h->point[1],
            (double)h->point[2], (double)p[o->rec.f.u], (double)p[o->rec.f.v], (double)p[o->rec.f.k], h->material);
    }
    if (side ? InOpening(*side, p) : InOpening(*o, p))
    {
        // into an opening already there (too small for new collision): it loses nothing (DESIGN.md F1)
        ++C.inHole;
        inHoleHit = true;
        through = true;
    }
    else if (side)
    {
        // nv-visuals patch 13: the side as sheet metal (holes, squares open), then the vehicle's lump as before
        // (chunks from Gauss, .50 rounds; a smaller round does nothing to it)
        const int v0 = side->version;
        // patch 20: a stopped round of a sheet-holing class still holes the side (the round stays stopped)
        const bool sheetHole = L.sheetHoles && passed == 0 && rd.energy > 0 && side->mat && rd.cls >= side->mat->holeClass;
        nvd::PanelHit ph = nvd::HitPanel(*side, p[side->f.u], p[side->f.v], rd, sheetHole ? 1 : passed);
        if (sheetHole)
            ph.through = false, ++C.sheetHoled;
        ph.opened += nvd::OpenAround(*side, p[side->f.u], p[side->f.v], rd.energy);
        through = ph.through;
        (through ? C.through : C.stopped)++;
        C.holes += ph.holeR > 0;
        C.opened += ph.opened;
        if (side->version != v0)
            ++o->rec.version;
        float nW[3] = {h->normal[0], h->normal[1], h->normal[2]}, n[3];
        g::World(g::Node(ref)).Inverse().Rotate(nW, n);
        nvd::Normalize(n);
        // merge with M4 (the creator, 19 Dec: small arms hole cars): one hole per hit. A round the side holed leaves
        // that hole only (the lump still takes Gauss and .50 bites); a round the side stopped (pistols: class 1-2 under
        // sheet metal's 3) leaves M4's bullet hole in the body
        const bool sideHoled = through || ph.holeR > 0 || ph.opened > 0;
        const nvd::Material* lm = o->rec.mat;
        const bool bites = lm && !rd.heat && rd.cls >= lm->biteGate && rd.energy * std::max(1, rd.pellets) >= lm->biteMinJ;
        nvd::LumpHit lh = !sideHoled || bites ? nvd::HitLump(o->rec, p, n, rd, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u)
                                              : nvd::LumpHit();
        C.bites += lh.bite;
        C.chips += lh.chip;
        if (L.logHits && C.objHits <= 2000)
            Log("  side: %s%s, hole %.1f, %d squares opened; lump: %s", through ? "through" : "stopped",
                sheetHole ? " (NV Ballistics: stopped; holed by its class)" : "", (double)ph.holeR, ph.opened,
                lh.bite ? "bite" : lh.chip ? "chip" : "nothing");
    }
    else if (o->rec.shape == nvd::Shape::Panel)
    {
        nvd::PanelHit ph = nvd::HitPanel(o->rec, p[o->rec.f.u], p[o->rec.f.v], rd, passed);
        ph.opened += nvd::OpenAround(o->rec, p[o->rec.f.u], p[o->rec.f.v], rd.energy);  // patch: Gauss-size holes
        through = ph.through;
        (through ? C.through : C.stopped)++;
        C.holes += ph.holeR > 0;
        C.opened += ph.opened;
    }
    else
    {
        float nW[3] = {h->normal[0], h->normal[1], h->normal[2]}, n[3];
        g::Xf inv = g::World(g::Node(ref)).Inverse();
        inv.Rotate(nW, n);
        nvd::Normalize(n);
        nvd::LumpHit lh = nvd::HitLump(o->rec, p, n, rd, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u);
        C.bites += lh.bite;
        C.chips += lh.chip;
        ++C.stopped;
        if (L.logHits && C.objHits <= 2000)  // patch: what the round did to the lump
            Log("  lump: %s radius %.1f", lh.bite ? "bite" : lh.chip ? "chip" : lh.core ? "core (none)" : "nothing", (double)lh.r);
    }
    // explosive rounds (D2: the anti-materiel rifle's): a small blast where they hit, on top of the round
    // patch: a bridged hop through the same object (energy 0) never blasts again (a car's skins: heavy lag, 14 Dec)
    if (void* ammo = im ? (im->energy > 0 ? im->ammo : nullptr) : g::CurrentAmmo(g::ProjWeapon(proj), g::ProjOwner(proj)))
    {
        auto eb = g_ammoBlast.find(ammo);
        if (eb != g_ammoBlast.end())
            RoundBlast(*o, ref, p, eb->second);
    }
    if (through && L.continueRounds && !g_ballistics && !im)  // (a bridged round: the ballistics mod carries it on)
    {
        // beyond the far face: the panel's thickness along the line, plus a margin
        const nvd::Frame& tf = side ? side->f : o->rec.f;
        float thick = tf.Thick() * g::World(g::Node(ref)).s;
        float at[3];
        for (int k = 0; k < 3; ++k)
            at[k] = h->point[k] + dirW[k] * (thick / std::max(0.2f, std::fabs(d[tf.k])) + 6.f);
        // through an opening it loses nothing; through the wood or metal it keeps kThroughKept of its energy, the share
        // the wall took (the split the creator agreed 19 Dec: NV Projectiles flies on with the speed that is left)
        GoOn(proj, at, dirW, inHoleHit ? 1.f : std::sqrt(nvd::kThroughKept));
    }
}

// The game's weapon type (0 hand to hand, 1 and 2 melee, 3 and up guns) and its record's base damage (TESObjectWEAP
// +0x9C TESAttackDamageForm: a 16-bit damage at +0xA0; the type through TESObjectWEAP::GetWeaponType 0x00446390).
inline int WeaponType(void* weap) { return weap ? ((int(__thiscall*)(void*))0x00446390)(weap) : -1; }
inline float WeaponDamage(void* weap) { return weap ? (float)*(const uint16_t*)((const char*)weap + 0xA0) : 0.f; }
// Q6: a blade by its record: the weapon's impact data set (TESObjectWEAP +0x24C, the one the swing's own effects use
// through 0x00522BA0) is FalloutNV.esm's KnifeImpactDataSet (00060A0F: knives, machetes, hatchets, cleavers, razors)
// or SwordImpactDataSet (00056D0E: the katana, the Shishkebab). The skill can't tell (every melee weapon is Melee
// Weapons); the Ripper has its own set (RipperImpactDataSet) and stays on the damage rule (audit/MELEE.md).
constexpr UInt32 kKnifeImpacts = 0x00060A0F, kSwordImpacts = 0x00056D0E;
inline bool WeaponBlade(void* weap)
{
    void* ipds = weap ? *(void**)((char*)weap + 0x24C) : nullptr;
    return ipds && (g::Id(ipds) == kKnifeImpacts || g::Id(ipds) == kSwordImpacts);
}

// Q2: the player's melee swing reached a placed object (H7, in 0x008AE660: the swing's ray found no actor). world: the
// hit point; material: the hit's Havok material; power: a power attack's animation.
void OnSwing(void* ref, void* actor, void* weap, bool power, const float* world, int material)
{
    ++C.swings;
    if (!L.melee || !ref || !weap)
        return;
    const nvd::Swing sw = nvd::MeleeSwing(WeaponType(weap), WeaponDamage(weap), power, WeaponBlade(weap));
    if (sw.t < 0)
        return;  // one-handed blades, fists, light weapons: the game's own marks only
    Obj* o = Find(ref, material, true);
    float p[3];
    if (!o || !ToRoot(ref, world, p))
        return;
    C.swingPower += power;
    // the outward normal: towards whoever swung (their middle, about 80 units up)
    float* a = g::Pos(actor);
    float nW[3] = {a[0] - world[0], a[1] - world[1], a[2] + 80.f - world[2]}, n[3];
    g::World(g::Node(ref)).Inverse().Rotate(nW, n);
    nvd::Normalize(n);
    // VR testing, 19 Dec: an object broken by its faces (a crate, a picket corner, a sign, a vehicle's sides) took no
    // damage from melee: the swing went to its lump, which never bites (shellOnly). A swing goes to the face it landed on,
    // as a round does (OnRound); a vehicle swing that meets no side goes to its body as before.
    const int si = o->sides.empty() ? -1 : SideAt(*o, p, n);
    if (si >= 0)
    {
        nvd::Record& side = o->sides[si];
        const int v0 = side.version;
        int k = nvd::SwingPanel(side, p[side.f.u], p[side.f.v], sw);
        if (k >= 0)
            ++C.swingBreaks, C.swingOpened += k;
        if (side.version != v0)
            ++o->rec.version;
    }
    else if (o->shellOnly)
    {
        // between its faces (a crate's edge, a post's core): nothing, as for a round there
    }
    else if (o->rec.shape == nvd::Shape::Panel)
    {
        int k = nvd::SwingPanel(o->rec, p[o->rec.f.u], p[o->rec.f.v], sw);
        if (k >= 0)
            ++C.swingBreaks, C.swingOpened += k;
    }
    else
    {
        nvd::LumpHit lh = nvd::SwingLump(o->rec, p, n, sw, o->rec.seed + (uint32_t)o->rec.bites.size() * 7919u + 77u);
        C.swingChips += lh.chip, C.swingBreaks += lh.chip;
    }
    if (L.logHits)
        Log("swing %08X: weapon %08X type %d damage %.0f%s%s: wood %.0f cm, metal %.0f cm, chip %.1f", (unsigned)o->id,
            (unsigned)g::Id(weap), WeaponType(weap), (double)WeaponDamage(weap), WeaponBlade(weap) ? " blade" : "",
            power ? " (power)" : "", (double)sw.woodCm,
            (double)sw.metalCm, (double)sw.chipR);
}

// A blast reached a placed object (H2). The explosion's loop calls it again on later frames for the same object (lab 13
// Dec: six calls for one frag grenade): one blast per explosion and object.
struct BlastSeen
{
    void* explosion;
    UInt32 id;
    UInt32 frame;
    float p[3];
};
std::vector<BlastSeen> g_blastSeen;

void OnBlast(void* ref, void* explosion)
{
    if (!ref || !explosion)
        return;
    UInt32 rid = g::Id(ref);
    // patch: the game reuses a spent explosion's memory, so a second missile on the same object within the 10 s window
    // was taken for the first one's later call and ignored; an explosion somewhere else is a new one
    const float* ep = g::Pos(explosion);
    for (const BlastSeen& b : g_blastSeen)
        if (b.explosion == explosion && b.id == rid && std::fabs(b.p[0] - ep[0]) + std::fabs(b.p[1] - ep[1]) + std::fabs(b.p[2] - ep[2]) < 30.f)
            return;
    g_blastSeen.push_back({explosion, rid, g_frame, {ep[0], ep[1], ep[2]}});
    float kg = 0;
    auto it = g_expl.find(g::Base(explosion));
    if (it == g_expl.end())
        return;
    kg = it->second;
    // nv-visuals patch 17: the game's own radius for this explosion (BGSExplosion's data at +0x74, fRadius at +0x7C:
    // bgsexplosion_types_BGSExplosion.h); thin wood opens within WoodBlastRadius of it
    float gameRadius = 0.f;
    if (void* base = g::Base(explosion))
    {
        const float rad = *(const float*)((const char*)base + 0x7C);
        if (rad > 0 && rad < 1e5f)
            gameRadius = rad;
    }
    // nv-visuals patch 17: an object not known yet is read (its model file loaded) only when the blast can reach it: the
    // first missile in a spot read every rock and fence in the game's radius, 20 models, and stalled the game 100-180 ms
    // (the creator, 19 Dec: "it would take like a second to disappear"). Reach: the wood share of the game's radius
    // (and its ring), or where the charge still opens heavy wood (100 kPa, the weakest but glass), from the object's
    // bounding sphere (NiAVObject +0x20, m_kWorldBound: centre and radius)
    if (L.skipFarBlasts && !Find(ref, -1, false))
    {
        void* node = g::Node(ref);
        const float* sph = node ? *(const float* const*)((const char*)node + 0x20) : nullptr;
        if (sph && sph[3] > 0 && sph[3] < 1e5f)
        {
            const float dx = ep[0] - sph[0], dy = ep[1] - sph[1], dz = ep[2] - sph[2];
            const float gap = std::sqrt(dx * dx + dy * dy + dz * dz) - sph[3];
            const float reach = std::max(1.3f * nvd::WoodBlastRadius() * gameRadius,
                                         nvd::OpensWithin(kg, 100.f) * nvd::kUnitsPerM * std::max(1.f, nvd::WoodBlastReach())) +
                                30.f;
            if (gap > reach)
            {
                ++C.blastsFar;
                if (L.logHits)
                    Log("blast far %08X: sphere %.0f %.0f %.0f r %.0f, blast at %.0f %.0f %.0f, gap %.0f over reach %.0f", rid,
                        (double)sph[0], (double)sph[1], (double)sph[2], (double)sph[3], (double)ep[0], (double)ep[1],
                        (double)ep[2], (double)gap, (double)reach);
                return;
            }
        }
    }
    Obj* o = Find(ref, -1, true);
    if (!o)
        return;
    ++C.blasts;
    ++o->blasts;
    float c[3];
    if (!ToRoot(ref, g::Pos(explosion), c))
        return;
    // nv-visuals patch 17: thin wood opens within a share of the game's own radius, in object space like the distances
    const float woodUnits = nvd::WoodBlastRadius() * gameRadius / std::max(0.01f, g::World(g::Node(ref)).s);
    if (o->rec.shape == nvd::Shape::Panel)
        {
        // distances in object space are the world's over the scale: the same pressure from a charge over scale cubed
        float sc = std::max(0.01f, g::World(g::Node(ref)).s);
        int n = nvd::BlastPanel(o->rec, c, kg / (sc * sc * sc), woodUnits);
        C.blastOpened += n;
        if (L.logHits)
            Log("blast %08X: %.2f kg at local %.0f %.0f %.0f: %d squares opened", (unsigned)o->id, (double)kg, (double)c[0],
                (double)c[1], (double)c[2], n);
    }
    else if (!o->shellOnly)  // nv-visuals patch 14/15: a crate's or sign's faces take blasts, never a crater
    {
        // nv-visuals patch 17: a vehicle's chunk no wider than the blast's reach on sheet metal (BlastReachUnits)
        const float maxRad = o->sides.empty() || !L.vehicleOpenings ? 1e30f : nvd::BlastReachUnits(kg, 350.f);
        int b = nvd::BlastLump(o->rec, c, kg, o->rec.seed + 31337u + (uint32_t)o->rec.bites.size(), maxRad);
        C.bites += b;
        if (L.logHits)
            Log("blast %08X: %.2f kg at local %.0f %.0f %.0f: %s", (unsigned)o->id, (double)kg, (double)c[0], (double)c[1],
                (double)c[2], b ? "a bite" : "nothing");
    }
    if (!o->sides.empty())
    {
        float sc = std::max(0.01f, g::World(g::Node(ref)).s);
        int n = BlastSides(*o, c, kg / (sc * sc * sc), woodUnits);
        if (L.logHits)
            Log("blast %08X: %d squares opened in its sides", (unsigned)o->id, n);
    }
}

// Rebuild the 3D from the record (H3). The pieces' originals are cut, never an earlier cut.
#include "game_pieces.h"

// nv-visuals patch 1 (New Vegas RTX, 17 Dec): a cut goes out on a new shape, not as new data on the same one. New Vegas
// RTX's scene statics (SceneGraphStatics=1, its default) claim a static's shape once and skip the engine's draws of it;
// new data on that shape isn't noticed and the uncut wall stays on screen. A new shape is: the engine's first draw of it
// claims it, and the old one, off its parent, is hidden ("a detached chain") and destroyed with ~NiGeometry. The new
// shape is a clone of the old (NiObject::Clone 0x00A5D680: same name, transform, properties, shader), given the cut
// data before it is attached, then put at the old one's child index (NiNode::SetAt, vtable +0xF4, as SetChildAt
// 0x00A93EA0 calls it), so the shape walk keeps its order. The old shape is released a few frames later, never in the
// frame that swapped it (render lists may still name it). A shape with its own collision keeps the in-place swap.
// nv-visuals patch 16: held 120 frames (was 8), so New Vegas RTX can keep drawing the old shape until the new one is
// built (its scene statics hold a detached shape on screen until the shape at its place is claimed, 90 frames at most;
// a shape it has let go of is destroyed when we release it)
constexpr UInt32 kOldShapeFrames = 120;
// nv-visuals patch 17: a shape cut away entirely (one zero-area triangle left) is let go after 8 frames, as before patch
// 16: nothing of the new one for New Vegas RTX to wait for. (The fence that stayed 2 s after its blast, p17-vanish.mkv,
// 19 Dec, was our New Vegas RTX build's own 90-frame hold of a replaced shape: patches/new-vegas-rtx 0003 ends it.)
constexpr UInt32 kGoneShapeFrames = 8;
struct OldShape
{
    void* shape;
    UInt32 frame;
    UInt32 hold = kOldShapeFrames;
};
std::vector<OldShape> g_oldShapes;

inline void ReleaseOldShapes(bool all)
{
    size_t k = 0;
    for (const OldShape& s : g_oldShapes)
        if (all || g_frame - s.frame > s.hold)
            g::DecRef(s.shape);
        else
            g_oldShapes[k++] = s;
    g_oldShapes.resize(k);
}

inline void* NewShape(void*& shape, const g::Xf& toRoot, const nvd::Mesh& m, uint16_t flags, const g::Prepared* pr = nullptr,
                      bool gone = false)
{
    // nv-visuals patch 12: arrays a worker already prepared (PrepareMesh) need only copying here
    auto write = [&](void* target) { return pr && pr->ok ? g::WritePrepared(target, *pr) : g::WriteMesh(target, toRoot, m, flags); };
    void* parent = g::Parent(shape);
    int at = -1;
    if (parent && !g::Collision(shape))
    {
        void** data = *(void***)((char*)parent + 0xA0);
        uint16_t n = *(uint16_t*)((char*)parent + 0xA6);
        for (uint16_t i = 0; data && i < n && at < 0; ++i)
            if (data[i] == shape)
                at = i;
    }
    void* clone = at >= 0 ? ((void*(__thiscall*)(void*))0x00A5D680)(shape) : nullptr;
    if (!clone)
    {
        ++C.inPlace;
        return write(shape);
    }
    g::IncRef(clone);
    void* d = write(clone);
    if (!d)
    {
        g::DecRef(clone);
        return nullptr;
    }
    void* out = nullptr;
    void** vt = *(void***)parent;
    ((void(__thiscall*)(void*, unsigned, void*, void**))vt[0xF4 / 4])(parent, (unsigned)at, clone, &out);
    hk::Update(clone);
    ((void(__thiscall*)(void*))0x00A5A040)(clone);                  // NiAVObject::UpdateProperties
    ((void(__cdecl*)(void*, bool, bool))0x00B57E30)(clone, false, false);  // BSShaderManager::UpdateObjectTypeRecurse
    g::DecRef(clone);  // the parent holds it
    if (out)
        g_oldShapes.push_back({out, g_frame, gone ? kGoneShapeFrames : kOldShapeFrames});
    shape = clone;
    ++C.newShapes;
    return d;
}

// nv-visuals patch 16: a new tile shape beside a shape: a clone of it (same properties, shader, transform) named
// NVDTile (the shape walks skip it), given its triangles, attached to the same parent. Returns it with our reference.
inline void* NewTile(void* base, const g::Prepared& pr)
{
    void* parent = g::Parent(base);
    if (!parent || g::Collision(base) || !pr.ok)
        return nullptr;
    void* clone = ((void*(__thiscall*)(void*))0x00A5D680)(base);
    if (!clone)
        return nullptr;
    g::IncRef(clone);
    g::SetName(clone, g::kTileName);
    if (!g::WritePrepared(clone, pr))
    {
        g::DecRef(clone);
        return nullptr;
    }
    hk::Attach(parent, clone);
    hk::Update(clone);
    ((void(__thiscall*)(void*))0x00A5A040)(clone);                  // NiAVObject::UpdateProperties
    ((void(__cdecl*)(void*, bool, bool))0x00B57E30)(clone, false, false);  // BSShaderManager::UpdateObjectTypeRecurse
    ++C.tileShapes;
    return clone;
}

// A piece's tiles taken off the 3D (if still on it) and let go
inline void DropTiles(Piece& p)
{
    for (Piece::Tile& t : p.tiles)
        if (t.shape)
        {
            if (void* parent = g::Parent(t.shape))
                hk::Detach(parent, t.shape);
            g::DecRef(t.shape);
        }
    p.tiles.clear();
    p.tiled = false;
    p.baseHash = 0;
}
inline void DropTiles(Obj& o)
{
    for (Piece& p : o.pieces)
        DropTiles(p);
}

// nv-visuals patch 12 (19 Dec, the creator: frame drops when shooting walls): a rebuild's cut ran inside the frame.
// Minigun fire into a fresh barricade: 49 rebuilds in 10.6 s, 12 ms each (up to 29), frames up to 50 ms; each of his
// grenades into a rock behind one froze the game 125-392 ms, 94% of it in the cutter. Now Apply only takes what the
// cut needs (copies of the record and outlines, each shape's caches, pointers to the model file's own meshes, which
// never change or go away) and hands it to one of two worker threads; the frame after it is done, FinishCut writes the
// shapes and does what follows a rebuild (falling pieces, standing boxes, wreck), on the main thread as before. The
// worker touches nothing of the game's. A job whose object was forgotten (a load, a cell reset) or whose 3D changed
// meanwhile is dropped; the object is cut again. INI [General] bBackgroundCuts=0: cut inside the frame, as before.
struct CutPart
{
    size_t i = 0;
    const nvd::Mesh* orig = nullptr;  // the model file's mesh (g_models): never freed or changed
    g::Xf toRoot;
    uint16_t flags = 0;
    bool strips = false, emptied = false;
    g::Prepared prep;  // the arrays to write (PrepareMesh), made on the worker too
    std::vector<nvd::Convex> mine;
    nvd::CutCache cache;
    nvd::LumpCache lump;
    std::vector<nvd::CutCache> sideCache;  // nv-visuals patch 13
    uint64_t bittenKey = 0;                // nv-visuals patch 19 (as Piece)
    std::vector<nvd::Mesh> bittenSides;
    nvd::Mesh bittenRest;
    bool defer = false, deferred = false;  // nv-visuals patch 19: new bites' walls may wait; some did
    nvd::Mesh out;
    double msCut = 0, msCav = 0;
    // nv-visuals patch 16: tiles. canTile: the shape may be split (no collision of its own, a panel or a vehicle);
    // tiled: it is split already; ranges: which record each run of out's triangles came from; prev: each tile's last
    // mesh (key 0: the base); tiles: the split, the ones to write prepared (write) and the ones gone (emptied)
    bool canTile = false, tiled = false, overflow = false;
    std::vector<nvd::TriRange> ranges;
    std::vector<std::pair<int64_t, uint64_t>> prev;
    struct TileOut
    {
        int64_t key = 0;
        uint64_t hash = 0;
        bool write = false;
        size_t tris = 0, verts = 0;
        g::Prepared prep;
    };
    std::vector<TileOut> tiles;
};

struct CutJob
{
    UInt32 id = 0, serial = 0, gen = 0;
    int version = 0;
    void* root = nullptr;
    size_t nshapes = 0;
    bool panel = true, rims = true, ragged = true;
    nvd::Record rec;  // panels: the record as cut (the strip limit prunes this copy)
    std::vector<nvd::Outline> outlines;
    std::vector<CutPart> parts;
    std::vector<std::vector<int>> fell;
    // nv-visuals patch 17: each fallen panel piece's meshes (per shape), cut on the worker (PanelPieceMeshes); models:
    // every shape's mesh from the model file (g_models: never freed)
    std::vector<const nvd::Mesh*> models;
    std::vector<std::vector<nvd::Mesh>> fellMeshes;
    size_t pruneTo = 0;
    unsigned prunes = 0;
    // nv-visuals patch 13: a vehicle's sides as cut (copies), their outlines and fallen pieces, and its shell meshes
    std::shared_ptr<const ShellMeshes> shell;
    std::vector<nvd::Record> sides;
    std::vector<std::vector<nvd::Outline>> sideOutlines;
    std::vector<std::vector<std::vector<int>>> sideFell;
    std::vector<size_t> sidePruneTo;
    // ... and each fallen side piece's meshes (per shape), cut on the worker too (SidePieceMeshes)
    struct PieceCut
    {
        int side = 0;
        size_t n = 0;  // which of sideFell[side]
        std::vector<nvd::Mesh> meshes;
    };
    std::vector<PieceCut> pieceCuts;
    bool crateDown = false;  // nv-visuals patch 14: the crate fell apart: its triangles of no face go too
    double begun = 0, ms = 0;  // NowMs when handed over; the worker's time
    bool failed = false;
};


// nv-visuals patch 13: one shape of a vehicle: the lump's bites first (when it has any: then its sides are split
// again from the bitten mesh, uncached), then each side cut along its own axis, then the parts joined again.
void CutShellPart(CutJob& j, CutPart& p)
{
    const ShellMeshes& sm = *j.shell;
    const bool bitten = !p.mine.empty();
    // nv-visuals patch 19: the bitten mesh and its split are kept while the bites that reach it are the same (and their
    // walls were all made); the sides' caches stay good with them
    if (bitten)
    {
        uint64_t key = 1469598103934665603ull ^ p.mine.size();
        for (const nvd::Convex& c : p.mine)
            key = nvd::SolidSig(c, key);
        if (key != p.bittenKey || p.bittenSides.size() != sm.sh.sides.size())
        {
            nvd::Mesh lumped = nvd::CutLump(*p.orig, p.mine, nvd::kCell * 1.5f, nullptr, &p.msCut, &p.msCav, &p.lump, p.defer,
                                            &p.deferred);
            p.bittenSides.clear(), p.bittenRest = nvd::Mesh();
            nvd::SplitShell(lumped, sm.sh, p.bittenSides, p.bittenRest);
            p.bittenKey = p.deferred ? 0 : key;
            for (nvd::CutCache& c : p.sideCache)
                c = nvd::CutCache();  // its triangles changed: the caches would name others
        }
    }
    else
        p.bittenKey = 0, p.bittenSides.clear(), p.bittenRest = nvd::Mesh();
    const std::vector<nvd::Mesh>& sideIn = p.bittenSides;
    const nvd::Mesh& rest = p.bittenRest;
    auto cut = [&]() {
        p.out = j.crateDown ? nvd::Mesh() : bitten ? rest : sm.rest[p.i];
        p.ranges.assign(1, nvd::TriRange{0, -1});  // nv-visuals patch 16: the triangles of no side first, then each side's
        for (size_t s = 0; s < j.sides.size(); ++s)
        {
            const nvd::Mesh& in = bitten ? sideIn[s] : sm.side[p.i][s];
            if (in.idx.empty())
                continue;
            const nvd::Record& r = j.sides[s];
            p.ranges.push_back(nvd::TriRange{p.out.Tris(), (int)s});
            if (r.holes.empty() && r.OpenCells() == 0)
            {
                nvd::AppendMesh(p.out, in);
                continue;
            }
            nvd::Grid grid = nvd::PanelGrid(r);
            nvd::AppendMesh(p.out, nvd::CutPanel(in, r.f, j.sideOutlines[s], nvd::kCell, j.rims, nullptr, &grid, &p.sideCache[s]));
        }
    };
    cut();
    if (p.strips && !p.canTile)  // nv-visuals patch 16: a shape that can be split into tiles is never pruned
    {
        std::vector<uint16_t> st, ln;
        for (int tries = 0; tries < 6 && g::Stitch(p.out.idx, st, ln) > g::kMaxStripTris; ++tries)
        {
            bool any = false;
            for (size_t s = 0; s < j.sides.size(); ++s)
                if (!j.sides[s].holes.empty())
                {
                    nvd::PruneHolesTo(j.sides[s], j.sides[s].holes.size() / 2);
                    j.sideOutlines[s] = nvd::PanelOutlines(j.sides[s], j.ragged);
                    p.sideCache[s] = nvd::CutCache();
                    j.sidePruneTo[s] = j.sides[s].holes.size();
                    any = true;
                }
            if (!any)
                break;
            cut();
            st.clear(), ln.clear();
            ++j.prunes;
        }
    }
}

// nv-visuals patch 13: a fallen side piece's meshes, one per shape: that side's triangles near it (CropMesh) cut down to
// the piece's squares (CropRecord: its corner of the grid; everything past it goes). Made on the worker: on the main
// thread, SpawnPiece's own cut of each piece took 30-80 ms frames when a trailer's side shed a dozen pieces.
void SidePieceMeshes(const CutJob& j, CutJob::PieceCut& pc)
{
    const ShellMeshes& sm = *j.shell;
    std::vector<int> cropped;
    nvd::Record local = nvd::CropRecord(j.sides[pc.side], j.sideFell[pc.side][pc.n], 2, cropped);
    nvd::Record only = nvd::PieceOnly(local, cropped);
    std::vector<nvd::Outline> outlines = nvd::PanelOutlines(only, j.ragged);
    // everything past the crop goes: four big rectangles reaching one square into its open margin (so their edges lie
    // inside openings and get no rims), for the triangles that cross its edge
    nvd::SquareSpan sp = nvd::SpanOf(only, cropped);
    const float B = 1e5f, ulo = only.u0 + std::min(1, sp.i0) * nvd::kCell;
    const float uhi = only.u0 + (only.nu - std::min(1, only.nu - 1 - sp.i1)) * nvd::kCell;
    const float vlo = only.v0 + std::min(1, sp.j0) * nvd::kCell, vhi = only.v0 + (only.nv - std::min(1, only.nv - 1 - sp.j1)) * nvd::kCell;
    outlines.push_back(nvd::Rect(-B, -B, ulo, B));
    outlines.push_back(nvd::Rect(uhi, -B, B, B));
    outlines.push_back(nvd::Rect(-B, -B, B, vlo));
    outlines.push_back(nvd::Rect(-B, vhi, B, B));
    nvd::Grid grid = nvd::PanelGrid(only);
    pc.meshes.resize(sm.side.size());
    for (size_t i = 0; i < sm.side.size(); ++i)
    {
        nvd::Mesh nearTris = nvd::CropMesh(sm.side[i][pc.side], only);
        if (!nearTris.idx.empty())
            pc.meshes[i] = nvd::CutPanel(nearTris, only.f, outlines, nvd::kCell, j.rims, nullptr, &grid, nullptr);
    }
}

// One zero-area triangle, for a shape or tile left with nothing (the renderer reads every vertex stream: an empty mesh
// faulted, lab 14 Dec)
inline nvd::Mesh Degenerate(const nvd::Mesh& like, const nvd::Vtx& at)
{
    nvd::Mesh m;
    m.v.assign(3, at);
    m.idx = {0, 1, 2};
    m.hasN = like.hasN, m.hasUV = like.hasUV, m.hasC = like.hasC, m.hasTB = like.hasTB;
    return m;
}

// nv-visuals patch 16: a part's cut split into tiles (core/tiles.h), on the worker. False: it stays one shape (small and
// never split). Tiles whose triangles are the same as last time aren't prepared or written; tiles that had triangles
// and have none now get a zero-area triangle.
bool SplitPart(CutJob& j, CutPart& p)
{
    auto stitch = [](const std::vector<uint32_t>& idx) {
        std::vector<uint16_t> st, ln;
        return (size_t)g::Stitch(idx, st, ln);
    };
    if (!p.tiled && p.out.Tris() < nvd::kTileAtTris && nvd::FitsShape(p.out, p.strips, stitch))
        return false;
    std::vector<const nvd::Record*> recs;
    std::vector<std::set<std::pair<int, int>>> touched;
    if (j.shell)
    {
        for (size_t s = 0; s < j.sides.size(); ++s)
        {
            recs.push_back(&j.sides[s]);
            touched.emplace_back();
            for (const nvd::Outline& o : j.sideOutlines[s])
                nvd::MarkTiles(j.sides[s], o, touched.back());
        }
    }
    else if (j.panel)
    {
        recs.push_back(&j.rec);
        touched.emplace_back();
        for (const nvd::Outline& o : j.outlines)
            nvd::MarkTiles(j.rec, o, touched.back());
    }
    std::vector<nvd::TileMesh> split = nvd::SplitTiles(p.out, p.ranges, recs, touched, p.strips, stitch, &p.overflow);
    std::map<int64_t, uint64_t> prev(p.prev.begin(), p.prev.end());
    const nvd::Vtx at = !p.out.v.empty() ? p.out.v[0] : !p.orig->v.empty() ? p.orig->v[0] : nvd::Vtx();
    p.tiles.clear();
    for (nvd::TileMesh& t : split)
    {
        CutPart::TileOut to;
        to.key = t.key, to.hash = t.hash, to.tris = t.m.Tris(), to.verts = t.m.v.size();
        auto pv = prev.find(t.key);
        to.write = pv == prev.end() || pv->second != t.hash || (t.key == 0 && !p.tiled);
        if (pv != prev.end())
            prev.erase(pv);
        if (to.write)
        {
            if (t.m.idx.empty())
                t.m = Degenerate(p.out, at);
            g::PrepareMesh(p.toRoot, t.m, p.flags, p.strips, to.prep);
        }
        p.tiles.push_back(std::move(to));
    }
    for (const auto& gone : prev)
        if (gone.first != 0 && gone.second != 0)
        {
            CutPart::TileOut to;
            to.key = gone.first, to.hash = 0, to.write = true;
            g::PrepareMesh(p.toRoot, Degenerate(p.out, at), p.flags, p.strips, to.prep);
            p.tiles.push_back(std::move(to));
        }
    p.tiled = true;
    p.out = nvd::Mesh();  // written by tile
    return true;
}

// nv-visuals patch 17: a fallen panel piece's meshes, one per shape, as SpawnPiece cut them on the game's thread (a
// fence section falling made a 44-46 ms frame there; the creator, 19 Dec: "a performance hit whenever you destroy
// fences")
void PanelPieceMeshes(CutJob& j)
{
    j.fellMeshes.assign(j.fell.size(), {});
    for (size_t n = 0; n < j.fell.size(); ++n)
    {
        nvd::Record only = nvd::PieceOnly(j.rec, j.fell[n]);
        std::vector<nvd::Outline> outlines = nvd::PanelOutlines(only, j.ragged);
        nvd::Grid grid = nvd::PanelGrid(only);
        for (const nvd::Mesh* m : j.models)
            j.fellMeshes[n].push_back(nvd::CutPanel(*m, only.f, outlines, nvd::kCell, j.rims, nullptr, &grid, nullptr));
    }
}

void RunCut(CutJob& j)
{
    const double t0 = NowMs();
    if (j.panel && !j.models.empty())
        PanelPieceMeshes(j);
    if (j.shell)
        for (CutJob::PieceCut& pc : j.pieceCuts)
            SidePieceMeshes(j, pc);
    for (CutPart& p : j.parts)
    {
        if (j.shell)
            CutShellPart(j, p);  // nv-visuals patch 13: a vehicle
        else
        {
        nvd::Grid grid = nvd::PanelGrid(j.rec);
        p.out = j.panel ? nvd::CutPanel(*p.orig, j.rec.f, j.outlines, nvd::kCell, j.rims, nullptr, &grid, &p.cache)
                        : nvd::CutLump(*p.orig, p.mine, nvd::kCell * 1.5f, nullptr, &p.msCut, &p.msCav, &p.lump, p.defer,
                                       &p.deferred);  // nv-visuals patch 19
        // nv-visuals patch 5: a strip shape whose cut won't fit the 16-bit strip triangle count keeps fewer round holes
        // (the oldest become squares, as past kMaxRoundHoles) and is cut again, instead of failing
        p.ranges.assign(1, nvd::TriRange{0, j.panel ? 0 : -1});  // nv-visuals patch 16: all the panel's own record's
        if (p.strips && j.panel && !p.canTile)  // nv-visuals patch 16: a shape that can be split into tiles is never pruned
        {
            std::vector<uint16_t> st, ln;
            for (int tries = 0; tries < 6 && g::Stitch(p.out.idx, st, ln) > g::kMaxStripTris && !j.rec.holes.empty(); ++tries)
            {
                nvd::PruneHolesTo(j.rec, j.rec.holes.size() / 2);
                j.outlines = nvd::PanelOutlines(j.rec, j.ragged);
                grid = nvd::PanelGrid(j.rec);
                p.cache = nvd::CutCache();
                p.out = nvd::CutPanel(*p.orig, j.rec.f, j.outlines, nvd::kCell, j.rims, nullptr, &grid, &p.cache);
                st.clear(), ln.clear();
                ++j.prunes;
                j.pruneTo = j.rec.holes.size();
            }
        }
        }
        // nv-visuals patch 16: big, or split before: split into tiles, each one prepared only when its triangles changed
        if (p.canTile && SplitPart(j, p))
            continue;
        if (p.out.idx.empty() && !p.orig->v.empty())
        {
            // nothing left: one zero-area triangle, not an empty mesh (the renderer reads every vertex stream:
            // ShaderPrepQ::PrepareShaderAndStreams 0x00E813E0 faulted on an empty one, lab 14 Dec). Hiding the shape
            // instead would hide copies cloned from it too.
            p.out.v.assign(3, p.orig->v[0]);
            p.out.idx = {0, 1, 2};
            p.out.hasN = p.orig->hasN, p.out.hasUV = p.orig->hasUV, p.out.hasC = p.orig->hasC, p.out.hasTB = p.orig->hasTB;
            p.emptied = true;
        }
        g::PrepareMesh(p.toRoot, p.out, p.flags, p.strips, p.prep);  // not ok: the main thread tries WriteMesh (and fails)
    }
    j.ms = NowMs() - t0;
}

namespace pool
{
CRITICAL_SECTION cs;
HANDLE work = nullptr;
std::vector<CutJob*> todo, done;
bool started = false;

DWORD WINAPI Worker(void*)
{
    for (;;)
    {
        WaitForSingleObject(work, INFINITE);
        CutJob* j = nullptr;
        EnterCriticalSection(&cs);
        if (!todo.empty())
            j = todo.front(), todo.erase(todo.begin());
        LeaveCriticalSection(&cs);
        if (!j)
            continue;
        try
        {
            RunCut(*j);
        }
        catch (...)
        {
            j->failed = true;
        }
        EnterCriticalSection(&cs);
        done.push_back(j);
        LeaveCriticalSection(&cs);
    }
    return 0;
}

bool Start()
{
    if (started)
        return true;
    InitializeCriticalSection(&cs);
    work = CreateSemaphoreA(nullptr, 0, 0x7FFFFFFF, nullptr);
    int n = 0;
    for (int k = 0; k < 2 && work; ++k)
        if (HANDLE h = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr))
        {
            SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL);
            CloseHandle(h), ++n;
        }
    started = n > 0;
    Log("background cuts: %d worker threads", n);
    return started;
}

void Queue(CutJob* j)
{
    EnterCriticalSection(&cs);
    todo.push_back(j);
    LeaveCriticalSection(&cs);
    ReleaseSemaphore(work, 1, nullptr);
}

std::vector<CutJob*> Take()
{
    std::vector<CutJob*> out;
    if (!started)
        return out;
    EnterCriticalSection(&cs);
    out.swap(done);
    LeaveCriticalSection(&cs);
    return out;
}
}  // namespace pool

void FinishCut(CutJob* j);

bool Apply(Obj& o, void* ref)
{
    void* root = g::Node(ref);
    if (!root)
        return false;
    std::vector<void*> shapes;
    g::ForGeometry(root, [&](void* s) { shapes.push_back(s); });
    if (shapes.size() != o.pieces.size())
    {
        if (!o.mismatchLogged)  // once per object (it was every frame: 521 lines in 5 s)
            Log("rebuild %08X: %u shapes now, %u read: left as it is", o.id, (unsigned)shapes.size(), (unsigned)o.pieces.size());
        o.mismatchLogged = true;
        return false;
    }
    const ModelShapes& ms = ModelOf(o.model);
    if (!ms.ok || ms.pieces.size() != o.pieces.size())
        return false;
    if (o.root && o.root != root)
        DropTiles(o);  // nv-visuals patch 16: its 3D was made again: the old tiles hang on the old 3D
    o.root = root;
    CutJob* j = new CutJob;
    j->id = o.id, j->serial = o.serial, j->gen = g_gen, j->root = root, j->nshapes = shapes.size();
    j->panel = o.rec.shape == nvd::Shape::Panel, j->rims = L.rims, j->ragged = L.ragged;
    if (j->panel)
    {
        nvd::PruneHoles(o.rec);  // first: past the cap, the oldest holes become open squares, which Collapse reads
        j->fell = nvd::Collapse(o.rec, L.ragged);
        for (auto& piece : j->fell)
            C.fallen += (UInt32)piece.size();
        j->rec = o.rec;
        j->outlines = nvd::PanelOutlines(o.rec, L.ragged);
        if (L.pieces && !j->fell.empty())
            for (const Piece& mp : ms.pieces)
                j->models.push_back(&mp.orig);
    }
    if (o.shell)
    {
        // nv-visuals patch 13: each side as a panel: past the cap, then what falls (held at its edges)
        bool changed = false;
        j->sideFell.resize(o.sides.size());
        // nv-visuals patch 17: a vehicle's chunks open its sides' squares too (OpenBitten): no outer skin left over a
        // chunk, drawn from outside only and still solid
        if (!o.shellOnly && L.vehicleOpenings && o.rec.bites.size() > o.sideBites)
        {
            int opened = 0;
            for (nvd::Record& r : o.sides)
                opened += nvd::OpenBitten(r, o.rec.bites, o.sideBites);
            o.sideBites = o.rec.bites.size();
            if (opened)
                Log("vehicle %08X: its chunks opened %d squares of its sides", o.id, opened);
        }
        for (size_t s = 0; s < o.sides.size(); ++s)
        {
            nvd::Record& r = o.sides[s];
            const int v0 = r.version;
            nvd::PruneHoles(r);
            j->sideFell[s] = nvd::Collapse(r, L.ragged);
            for (auto& piece : j->sideFell[s])
                C.fallen += (UInt32)piece.size();
            changed |= r.version != v0;
        }
        if (o.crate && !o.crateDown)
        {
            // nv-visuals patch 14 (the creator: "some damage threshold where a box falls apart entirely ... similar to
            // the breakable walls"): once fCrateBreak of its faces' wood or metal is gone, what's left of each face
            // falls (each connected part a piece) and the crate's collision goes (FinishCut)
            int mat = 0, gone = 0;
            float faceMax = 0;  // the most damaged face's share gone
            for (const nvd::Record& r : o.sides)
            {
                // a square counts as gone when it opened or fell, carries under half its wood (frail, patch 10), or
                // has a round hole in it or next to it (the splintered wood around a hole): a minigun's rounds mostly
                // leave round holes (18 Dec: 40 s into one face opened 4 squares; holes' own squares only, 60 s of
                // sweeping fire took the worst face to 15 %)
                std::vector<uint8_t> holesIn(r.state.size(), 0);
                for (const nvd::RoundHole& h : r.holes)
                {
                    int hi, hj;
                    if (r.CellAt(h.u, h.v, hi, hj))
                        for (int dj = -1; dj <= 1; ++dj)  // the hole's square and the splintered wood around it
                            for (int di = -1; di <= 1; ++di)
                                if (hi + di >= 0 && hi + di < r.nu && hj + dj >= 0 && hj + dj < r.nv)
                                {
                                    uint8_t& n = holesIn[r.Index(hi + di, hj + dj)];
                                    n = (uint8_t)std::min(255, n + 1);
                                }
                }
                int fm = 0, fg = 0;
                for (size_t c = 0; c < r.state.size(); ++c)
                    if (nvd::WoodBits(r, (int)c))
                        ++fm, fg += r.state[c] != nvd::kSolid || holesIn[c] >= kCrateRiddled ||
                                    (c < r.frail.size() && r.frail[c]);
                mat += fm, gone += fg;
                if (fm > 0)
                    faceMax = std::max(faceMax, (float)fg / (float)fm);
            }
            const int pct = mat > 0 ? 100 * gone / mat : 0, facePct = (int)(100.f * faceMax);
            if (pct / 5 != o.crateLogged / 5 || facePct / 10 != o.crateFaceLogged / 10)  // for tuning the two shares
                Log(o.post ? "post %08X: %d %% of its faces gone (%d of %d squares), worst face %d %%; falls apart at %.0f %% or a face at %.0f %%"
                       : "crate %08X: %d %% of its faces gone (%d of %d squares), worst face %d %%; falls apart at %.0f %% or "
                    "a face at %.0f %%", o.id, pct, gone, mat, facePct, 100.0 * L.crateBreak, 100.0 * L.crateFaceBreak),
                    o.crateLogged = pct, o.crateFaceLogged = facePct;
            if (mat > 0 && (gone >= L.crateBreak * (float)mat || faceMax >= L.crateFaceBreak))
            {
                o.crateDown = true;
                changed = true;
                size_t parts = 0;
                for (size_t s = 0; s < o.sides.size(); ++s)
                    for (std::vector<int>& piece : nvd::SolidParts(o.sides[s]))
                    {
                        for (int c : piece)
                            o.sides[s].state[c] = nvd::kFallen;
                        ++o.sides[s].version;
                        C.fallen += (UInt32)piece.size();
                        j->sideFell[s].push_back(std::move(piece));
                        ++parts;
                    }
                Log(o.post ? "post %08X falls apart: %d of %d squares of its faces gone (%.0f %%); %u pieces"
                           : "crate %08X falls apart: %d of %d squares of its faces gone (%.0f %%); %u pieces", o.id, gone, mat,
                    100.0 * gone / mat, (unsigned)parts);
            }
        }
        if (changed)
            ++o.rec.version;
        j->crateDown = o.crateDown;
        j->shell = o.shell;
        j->sides = o.sides;
        j->sidePruneTo.assign(o.sides.size(), (size_t)-1);
        if (L.pieces)
            for (size_t s = 0; s < j->sideFell.size(); ++s)
                for (size_t n = 0; n < j->sideFell[s].size(); ++n)
                {
                    CutJob::PieceCut pc;
                    pc.side = (int)s, pc.n = n;
                    j->pieceCuts.push_back(std::move(pc));
                }
        for (const nvd::Record& r : o.sides)
            j->sideOutlines.push_back(nvd::PanelOutlines(r, L.ragged));
    }
    j->version = o.rec.version;
    std::vector<nvd::Convex> bites;
    if (!j->panel)
        bites = nvd::LumpBites(o.rec);
    for (size_t i = 0; i < shapes.size(); ++i)
    {
        Piece& p = o.pieces[i];
        // NV Ballistics' patch (the creator, 14 Dec: Gauss into a car "lags heavily"; his game froze 1.3 s at the first
        // bite into the flatbed truck, 6 shapes): every rebuild cut every shape of a lump with every bite. A shape only
        // the bites whose box meets its own box can change; when no new one does, it keeps the mesh it has.
        std::vector<nvd::Convex> mine;
        if (!j->panel)
        {
            float a[3], b[3];
            nvd::Bounds(p.orig, a, b);
            for (const nvd::Convex& c : bites)
                if (c.lo[0] <= b[0] && c.hi[0] >= a[0] && c.lo[1] <= b[1] && c.hi[1] >= a[1] && c.lo[2] <= b[2] && c.hi[2] >= a[2])
                    mine.push_back(c);
            // nothing new reaches it and it still holds our last cut (a reloaded 3D has fresh data: cut it again)
            // nv-visuals patch 13: a shape with a damaged side's triangles is cut whenever the vehicle changed
            bool sideCut = o.crateDown;  // nv-visuals patch 14: all of a fallen-apart crate goes
            if (o.shell)
                for (size_t s = 0; s < o.sides.size(); ++s)
                    sideCut |= !o.shell->side[i][s].idx.empty() && (!o.sides[s].holes.empty() || o.sides[s].OpenCells() > 0);
            if (!sideCut && mine.size() == p.lumpBites && (mine.empty() || (p.written && p.written == g::GeomData(shapes[i]))))
                continue;
            p.lumpBites = mine.size();
        }
        CutPart part;
        part.i = i;
        part.orig = &ms.pieces[i].orig;
        part.strips = p.strips;
        part.toRoot = p.toRoot;
        part.flags = p.flags;
        part.mine = std::move(mine);
        part.cache = std::move(p.cache);
        part.lump = std::move(p.lump);
        part.sideCache = std::move(p.sideCache);
        part.sideCache.resize(o.sides.size());
        part.bittenKey = p.bittenKey, part.bittenSides = std::move(p.bittenSides), part.bittenRest = std::move(p.bittenRest);
        part.defer = L.cavitiesAfter && !o.wallsDue;  // patch 19: the walls a cut left wait no longer
        // nv-visuals patch 16: tiles for panels and vehicles whose shape has no collision of its own
        part.canTile = L.tiles && L.newShape && (j->panel || o.shell) && !g::Collision(shapes[i]) && g::Parent(shapes[i]);
        part.tiled = p.tiled;
        if (p.tiled)
        {
            part.prev.push_back({0, p.baseHash});
            for (const Piece::Tile& t : p.tiles)
                part.prev.push_back({t.key, t.hash});
        }
        j->parts.push_back(std::move(part));
    }
    o.busy = true;
    o.wallsDue = false;  // nv-visuals patch 19: this cut makes them (FinishCut sets it again if it left more)
    ++g_inFlight;
    j->begun = NowMs();
    if (L.backgroundCuts && !j->parts.empty() && pool::Start())
        pool::Queue(j);
    else
    {
        RunCut(*j);
        FinishCut(j);
    }
    return true;
}

// The frame after a job is done: its shapes go on the 3D (main thread), then what follows a rebuild.
void FinishCut(CutJob* j)
{
    --g_inFlight;
    std::unique_ptr<CutJob> own(j);
    auto it = g_objs.find(j->id);
    if (j->gen != g_gen || it == g_objs.end() || it->second.serial != j->serial)
        return;  // forgotten meanwhile (a load, a cell reset)
    Obj& o = it->second;
    o.busy = false;
    for (CutPart& part : j->parts)
    {
        o.pieces[part.i].cache = std::move(part.cache);
        o.pieces[part.i].lump = std::move(part.lump);
        o.pieces[part.i].sideCache = std::move(part.sideCache);
        Piece& bp = o.pieces[part.i];  // nv-visuals patch 19
        bp.bittenKey = part.bittenKey, bp.bittenSides = std::move(part.bittenSides), bp.bittenRest = std::move(part.bittenRest);
        if (part.deferred)
            o.wallsDue = true, bp.lumpBites = (size_t)-1;  // cut again for the walls, a rebuild interval from now
    }
    void* ref = g::Form(o.id);
    void* root = ref ? g::Node(ref) : nullptr;
    std::vector<void*> shapes;
    if (root == j->root)
        g::ForGeometry(root, [&](void* s) { shapes.push_back(s); });
    if (!root || root != j->root || shapes.size() != j->nshapes || j->failed)
    {
        // its 3D went or was made again meanwhile: the next frame sees it and cuts again
        for (CutPart& part : j->parts)
            o.pieces[part.i].lumpBites = (size_t)-1;
        if (j->failed)
            ++C.rebuildFails, Log("rebuild %08X: the cut failed on its worker", o.id);
        return;
    }
    const double tw0 = NowMs();
    bool ok = true;
    for (CutPart& part : j->parts)
    {
        Piece& p = o.pieces[part.i];
        nvd::Mesh& m = part.out;
        const size_t i = part.i;
        if (part.tiled)
        {
            // nv-visuals patch 16: the tiles whose triangles changed, the base on the shape itself
            double tw = NowMs();
            UInt32 tris = 0, verts = 0, written = 0, made = 0;
            void* now = g::GeomData(shapes[i]);
            if (!p.original || (p.written != now && !g_cutData.count(now)))
            {
                if (p.original)
                    g::DecRef(p.original);
                p.original = now;
                g::IncRef(p.original);
            }
            for (CutPart::TileOut& t : part.tiles)
            {
                tris += (UInt32)t.tris, verts += (UInt32)t.verts;
                if (!t.write)
                    continue;
                if (!t.prep.ok)
                {
                    ok = false;
                    continue;
                }
                ++written;
                if (t.key == 0)
                {
                    void* d = NewShape(shapes[i], p.toRoot, m, p.flags, &t.prep);
                    if (!d)
                    {
                        ok = false;
                        continue;
                    }
                    if (p.written && g_cutData.erase(p.written))
                        g::DecRef(p.written);
                    p.written = d;
                    g::IncRef(d);
                    g_cutData[d] = p.original;
                    p.baseHash = t.hash;
                    continue;
                }
                auto have = std::find_if(p.tiles.begin(), p.tiles.end(), [&](const Piece::Tile& x) { return x.key == t.key; });
                if (have != p.tiles.end() && have->shape && g::Parent(have->shape))
                {
                    void* before = have->shape;
                    void* sh = before;
                    if (!NewShape(sh, p.toRoot, m, p.flags, &t.prep))
                    {
                        ok = false;
                        continue;
                    }
                    if (sh != before)
                        g::IncRef(sh), g::DecRef(before);  // our reference moves to the new shape
                    have->shape = sh, have->hash = t.hash;
                }
                else if (t.hash != 0)
                {
                    void* sh = NewTile(shapes[i], t.prep);
                    if (!sh)
                    {
                        ok = false;
                        continue;
                    }
                    ++made;
                    if (have != p.tiles.end())
                    {
                        if (have->shape)
                            g::DecRef(have->shape);
                        have->shape = sh, have->hash = t.hash;
                    }
                    else
                        p.tiles.push_back(Piece::Tile{t.key, sh, t.hash});
                }
            }
            // tiles gone from the split (emptied: hash 0) keep their shape, with nothing on it
            if (!p.tiled)
                Log("rebuild %08X: shape %u split into %u tiles (%u triangles, %u vertices)", o.id, (unsigned)i,
                    (unsigned)part.tiles.size(), tris, verts);
            p.tiled = true;
            p.tris = tris, p.verts = verts;
            C.tileWrites += written;
            if (part.overflow)
                ++C.tileOverflows, Log("rebuild %08X: shape %u: a tile still too big for one shape", o.id, (unsigned)i);
            C.writeMs += NowMs() - tw;
            if (L.logHits || NowMs() - tw > 8)
                Log("  shape %u: %u tiles, %u written (%u new), %u tris; write %.1f ms", (unsigned)i,
                    (unsigned)part.tiles.size(), written, made, tris, NowMs() - tw);
            continue;
        }
        p.tris = (UInt32)m.Tris(), p.verts = (UInt32)m.v.size();
        if (part.emptied)
            ++C.emptied;
        if (p.strips)
            ++C.strips;
        double tw = NowMs();
        void* now = g::GeomData(shapes[i]);
        if (!p.original || (p.written != now && !g_cutData.count(now)))
        {
            // first cut, or the 3D was reloaded with fresh data: that is the original now
            if (p.original)
                g::DecRef(p.original);
            p.original = now;
            g::IncRef(p.original);
        }
        void* d = L.newShape ? NewShape(shapes[i], p.toRoot, m, p.flags, &part.prep, part.emptied)
                             : (part.prep.ok ? g::WritePrepared(shapes[i], part.prep) : g::WriteMesh(shapes[i], p.toRoot, m, p.flags));
        C.writeMs += NowMs() - tw;
        if (!j->panel && (L.logHits || part.msCav > 20))  // patch: where a lump's rebuild time goes
            Log("  shape %u: %zu tris, %zu verts in; %zu bites; cut %.0f ms, cavities %.0f ms, write %.0f ms; %zu tris out; "
                "cavities made %zu, judged again %zu, kept %zu",
                (unsigned)i, part.orig->idx.size() / 3, part.orig->v.size(), part.mine.size(), part.msCut, part.msCav,
                NowMs() - tw, m.idx.size() / 3, p.lump.made, p.lump.rejudged, p.lump.reused);
        if (!d)
        {
            ok = false;
            continue;
        }
        if (p.written && g_cutData.erase(p.written))
            g::DecRef(p.written);  // nv-visuals patch 2: the map's reference (below)
        p.written = d;
        g::IncRef(d);
        g_cutData[d] = p.original;
    }
    o.tris = o.verts = 0;
    for (Piece& p : o.pieces)
        o.tris += p.tris ? p.tris : (UInt32)p.orig.Tris(), o.verts += p.verts ? p.verts : (UInt32)p.orig.v.size();
    if (j->prunes && j->shell)
    {
        // nv-visuals patch 13: the sides' round holes as the strip limit left them
        for (size_t s = 0; s < j->sidePruneTo.size() && s < o.sides.size(); ++s)
            if (j->sidePruneTo[s] != (size_t)-1)
                nvd::PruneHolesTo(o.sides[s], j->sidePruneTo[s]);
        C.stripPrunes += j->prunes;
        Log("rebuild %08X: strip cut over %u triangles: its sides' round holes halved %u times", o.id, g::kMaxStripTris, j->prunes);
    }
    else if (j->prunes)
    {
        nvd::PruneHolesTo(o.rec, j->pruneTo);
        C.stripPrunes += j->prunes;
        Log("rebuild %08X: strip cut over %u triangles: round holes pruned to %u", o.id, g::kMaxStripTris, (unsigned)j->pruneTo);
    }
    const double write = NowMs() - tw0, wait = NowMs() - j->begun;
    C.cutMs += j->ms;
    C.rebuildMs += j->ms + write;
    if (!j->panel || j->ms + write > 20 || L.logHits)
        Log("rebuild %08X: %u of %u shapes cut, %.0f ms (cut %.0f on a %s, write %.0f; shown after %.0f ms) (new shapes so far %u, in place %u)%s",
            o.id, (unsigned)j->parts.size(), (unsigned)j->nshapes, j->ms + write, j->ms,
            L.backgroundCuts && pool::started ? "worker" : "frame", write, wait, C.newShapes, C.inPlace,
            o.wallsDue ? "; new bites' walls next" : "");
    ++C.rebuilds;
    if (!ok)
        ++C.rebuildFails;
    o.applied = j->version;
    std::vector<std::vector<int>>& fell = j->fell;
    // falling pieces (audit/FALLING.md): each loose piece becomes a body; once anything has fallen, the part left
    // standing has collision of its own (boxes over its solid squares), rebuilt with every change
    bool anyFallen = false;
    for (uint8_t st : o.rec.state)
        anyFallen |= st == nvd::kFallen;
    if (j->crateDown && o.collisionOut != root)
    {
        // nv-visuals patch 14: the crate fell apart: its collision leaves the world first, as a
        // wrecked wall's does before its pieces spawn (StandingCollision)
        ((bool(__cdecl*)(void*, bool, bool))0x00C69EE0)(root, true, true);
        o.collisionOut = root;
        ++C.wrecked;
        Log("crate %08X: collision out", o.id);
    }
    // nv-visuals patch 13: a vehicle's cut-free side pieces fall as bodies; the vehicle keeps its own collision
    if (L.pieces && j->shell)
        for (CutJob::PieceCut& pc : j->pieceCuts)
            if (pc.side < (int)o.sides.size() &&
                !SpawnPiece(o, ref, root, j->sideFell[pc.side][pc.n], pc.side, &pc.meshes, j->crateDown))
                ++C.pieceFails;
    // nv-visuals patch 17: a vehicle side with an opening a person fits through: the vehicle's collision becomes boxes
    // over what stands (core/openings.h), rebuilt with every change from then on
    if (L.vehicleOpenings && L.pieces && !o.sides.empty() && !o.shellOnly)
    {
        if (!o.vehicleOpen)
            for (size_t s = 0; s < o.sides.size(); ++s)
                if (nvd::HasOpening(o.sides[s]))
                {
                    o.vehicleOpen = true;
                    Log("vehicle %08X: side %u has an opening a person fits through: collision follows its holes", o.id,
                        (unsigned)s);
                    break;
                }
        UInt32 sig = 0;
        for (size_t s = 0; s < o.sides.size(); ++s)
            sig = sig * 31u + (UInt32)o.sides[s].version;
        if (o.vehicleOpen && (sig != o.vehicleSig || !o.standing || o.standingParent != root))
        {
            const double t0 = NowMs();
            VehicleCollision(o, ref, root);
            o.vehicleSig = sig;
            const double ms = NowMs() - t0;
            if (ms >= 2.0)
                Log("vehicle %08X: its collision took %.1f ms on the game's thread", o.id, ms);
        }
    }
    // nv-visuals patch 17: a panel with an opening a person fits through gets its standing boxes too, so the hole can be
    // walked through before anything has fallen (before, the model's collision stayed until fWrecked of it was gone)
    if (o.rec.shape == nvd::Shape::Panel && L.pieces && !anyFallen && L.vehicleOpenings && o.collisionOut != root &&
        nvd::HasOpening(o.rec))
    {
        Log("panel %08X: an opening a person fits through: collision follows its holes", o.id);
        anyFallen = true;
    }
    else if (o.rec.shape == nvd::Shape::Panel && L.pieces && !anyFallen && o.standing && o.standingParent == root)
        anyFallen = true;  // patch 17: its boxes, once made for an opening, follow every change
    if (o.rec.shape == nvd::Shape::Panel && anyFallen && L.pieces)
    {
        StandingCollision(o, ref, root);
        for (size_t n = 0; n < fell.size(); ++n)
            if (!SpawnPiece(o, ref, root, fell[n], -1,
                            j->fellMeshes.size() == fell.size() && j->fellMeshes[n].size() == o.pieces.size() ? &j->fellMeshes[n] : nullptr))
                ++C.pieceFails;
    }
    else if (o.rec.shape == nvd::Shape::Panel && o.collisionOut != root)
    {
        int gone = 0;
        for (uint8_t st : o.rec.state)
            gone += st != nvd::kSolid;
        if (gone >= L.wreck * (float)o.rec.state.size())
        {
            // wrecked: its collision leaves the Havok world (0x00C69EE0(node, recurse, force), as debris and
            // dismemberment do it): people, grenades and rounds pass what's left
            ((bool(__cdecl*)(void*, bool, bool))0x00C69EE0)(root, true, true);
            o.collisionOut = root;
            ++C.wrecked;
            Log("wrecked %08X: %d of %u squares gone, collision out", o.id, gone, (unsigned)o.rec.state.size());
        }
    }
    (void)ok;
}

// Jobs the workers are done with (main thread, each frame).
void FinishCuts()
{
    for (CutJob* j : pool::Take())
    {
        // nv-visuals patch 17: a finished cut's time on the game's thread (its writes, pieces, collision), logged when
        // it is 3 ms or more
        const UInt32 id = j->id;
        const double t0 = NowMs();
        FinishCut(j);
        const double ms = NowMs() - t0;
        if (ms >= 3.0)
            Log("finish %08X: %.1f ms on the game's thread", (unsigned)id, ms);
    }
}

// Every job handed over, finished now (the lab's rebuild verb: its tests read the 3D right after). 10 s at most.
void FlushCuts()
{
    const double until = NowMs() + 10000;
    while (g_inFlight > 0 && NowMs() < until)
    {
        FinishCuts();
        if (g_inFlight > 0)
            Sleep(1);
    }
}

// A reference's 3D was set (xNVSE's message, sent before the 3D is attached: lab 13 Dec): checked at the next frame.
// Shapes cloned from a cut master get their original data back.
UInt32 g_restored = 0;
std::vector<UInt32> g_set3d;
void OnSet3D(void* ref)
{
    if (!g_cutData.empty() && ref && g::Type(ref) != g::kCharacter && g::Type(ref) != g::kCreature)
        g_set3d.push_back(g::Id(ref));
}

void Restore(void* ref)
{
    void* root = g::Node(ref);
    if (!root)
        return;
    auto own = g_objs.find(g::Id(ref));
    g::ForGeometry(root, [&](void* shape) {
        void* d = g::GeomData(shape);
        auto it = g_cutData.find(d);
        if (it == g_cutData.end())
            return;
        if (own != g_objs.end())
            for (Piece& p : own->second.pieces)
                if (p.written == d)
                    return;  // its own cut
        g::SetData(shape, it->second);
        ++g_restored;
        if (L.logHits)
            Log("restored %08X: its shape had another object's cut", g::Id(ref));
    });
    // nv-visuals patch 11: since patch 6 the standing boxes hang under the root, and a model's first object is the
    // master later ones are cloned from, children and all: a barricade placed or loaded after another one had fallen
    // pieces came with that one's boxes, invisible, where its wood had been. They come out here (never our own current
    // holder).
    // nv-visuals patch 16: tile shapes that came with a clone of a cut master (never this object's own)
    std::vector<void*> tiles;
    g::ForTiles(root, [&](void* t) {
        bool mine = false;
        if (own != g_objs.end())
            for (const Piece& p : own->second.pieces)
                for (const Piece::Tile& x : p.tiles)
                    mine |= x.shape == t;
        if (!mine)
            tiles.push_back(t);
    });
    for (void* t : tiles)
        if (void* parent = g::Parent(t))
            hk::Detach(parent, t), Log("restored %08X: another object's tile shape taken off its 3D", g::Id(ref));
    std::vector<void*> foreign;
    g::ForChildren(root, [&](void* c) {
        if (LooksLikeStanding(c) && (own == g_objs.end() || own->second.standing != c))
            foreign.push_back(c);
    });
    for (void* c : foreign)
    {
        hk::CollisionOut(c, true);
        hk::Detach(root, c);
        ++C.foreignStanding;
        Log("restored %08X: another object's standing boxes taken off its 3D", g::Id(ref));
    }
}

// A save is loaded, a new game started or the game left for the menu: damage doesn't carry over (D3: it lasts while the
// area is loaded). The cut-data map stays, so shapes still holding a cut (a cached master) get their original back.
void Reset()
{
    Log("reset: %u damaged objects forgotten, %u pieces", (unsigned)g_objs.size(), (unsigned)g_live.size());
    ++g_gen;  // nv-visuals patch 12: cuts still on a worker are dropped when they come back
    // NV Ballistics' patch (the creator, 14 Dec: after loading a save the holes stayed until the next shot, which then
    // undid them all): before the load, every damaged object still in the world gets its original shapes back, so the
    // loaded game shows them whole (D3: damage doesn't carry over a load)
    unsigned whole = 0, solid = 0;
    for (auto& kv : g_objs)
        if (void* ref = g::Form(kv.first))
            if (void* root = g::Node(ref))
            {
                g::ForGeometry(root, [&](void* shape) {
                    auto it = g_cutData.find(g::GeomData(shape));
                    if (it != g_cutData.end())
                        g::SetData(shape, it->second), ++whole;
                });
                // patch (the creator, 14 Dec: after a load, a Thump-Thump grenade flew through the billboard and a
                // missile didn't blow up a barrier): a wrecked panel, or one with fallen pieces, had its own collision
                // taken out of the world (0x00C69EE0); whole again, it gets it back (0x00C69F50, the same visitor the
                // game's add-to-world uses), else it stays a ghost nothing hits
                // nv-visuals patch 18 (the creator, 19 Dec: after a load he walked through a plank and rounds passed
                // it and five trailers): 0x00C69F50 alone is only the node visitor, the body stayed out of the world
                // (hkpWorldObject +0x08 null, collision-object flag 0x40 set). Back in the way pieces and standing
                // boxes go in: the visitor, the update, then bhkWorld's add (vtable +0xD0)
                if (kv.second.collisionOut == root)
                {
                    if (!hk::AddToWorld(ref, root))
                        ((bool(__cdecl*)(void*, int, int))0x00C69F50)(root, 1, 1);
                    kv.second.collisionOut = nullptr;
                    ++solid;
                }
            }
    unsigned dropped = 0;
    for (auto it = g_cutData.begin(); it != g_cutData.end();)
        if (*(volatile LONG*)((char*)it->first + 4) <= 1)
        {
            void* d = it->first;
            it = g_cutData.erase(it);
            for (auto& kv : g_objs)
                for (Piece& p : kv.second.pieces)
                    if (p.written == d)
                        p.written = nullptr;
            g::DecRef(d);
            ++dropped;
        }
        else
            ++it;
    Log("reset: %u cut shapes put back whole, %u objects' collision put back; %u cuts dropped, %u still on shapes", whole,
        solid, dropped, (unsigned)g_cutData.size());
    ClearPieces();
    ReleaseOldShapes(true);
    for (auto& kv : g_objs)
        DropStanding(kv.second), DropTiles(kv.second);  // nv-visuals patch 16: the tiles off too
    g_objs.clear();
    g_skipped.clear();
    g_skippedMat.clear();
    g_blastSeen.clear();
}

// Game hours since the start: the GameDaysPassed global (form 0x39; TESGlobal value at +0x24, as
// Calendar::GetGameDaysPassed 0x00867DE0 reads it through 0x00526AC0) times 24.
inline float GameHours()
{
    void* gl = g::Form(0x39);
    return gl ? *(float*)((char*)gl + 0x24) * 24.f : 0.f;
}

// The game's cell reset time: iHoursToRespawnCell (setting 0x011CA160, value at +4; 72 in the exe and not overridden
// by FalloutNV.esm). BGSEncounterZone 0x005260A0 resets a zone when the hours since it was detached exceed it.
inline float ResetHours()
{
    int h = *(int*)(0x011CA160 + 4);
    return h > 0 ? (float)h : 72.f;
}

void Restore(void* ref);

void Frame()
{
    ++g_frame;
    FinishCuts();  // nv-visuals patch 12: cuts the workers finished go on the 3D first
    if (!g_oldShapes.empty())
        ReleaseOldShapes(false);
    SyncPieces();
    if (!g_blastSeen.empty())  // explosions last a few seconds at most
        g_blastSeen.erase(std::remove_if(g_blastSeen.begin(), g_blastSeen.end(),
                                         [](const BlastSeen& b) { return g_frame - b.frame > 600; }),
                          g_blastSeen.end());
    if (!g_set3d.empty())
    {
        std::vector<UInt32> ids;
        ids.swap(g_set3d);
        for (UInt32 id : ids)
            if (void* r = g::Form(id))
                Restore(r);
    }
    int n = 0;
    float hours = GameHours();
    std::vector<UInt32> reset;
    for (auto& kv : g_objs)
    {
        Obj& o = kv.second;
        void* ref = g::Form(o.id);
        if (!ref || (g::Flags(ref) & (0x20u | 0x800u)))  // patch 18: a disabled or deleted ref waits (as Find)
            continue;
        void* root = g::Node(ref);
        if (!root)
        {
            o.root = nullptr;  // unloaded: the next 3D is a reload even at the same address (the heap reuses it, lab 14 Dec)
            continue;
        }
        bool reloaded = root != o.root;
        if (reloaded && L.logHits)
            Log("reloaded %08X: root %p (was %p), seen at %.1f h, now %.1f h", o.id, root, o.root, o.seenHour, hours);
        // D3: damage lasts while the area is loaded and resets with the cell, by the game's own rule
        if (reloaded && o.seenHour >= 0 && hours - o.seenHour > ResetHours())
        {
            reset.push_back(o.id);
            continue;
        }
        o.seenHour = hours;
        if (!o.busy && (o.applied != o.rec.version || o.wallsDue || (reloaded && o.rec.version > 0)) && n < L.perFrame &&
            (reloaded || NowMs() - o.lastRebuild >= L.minInterval))
        {
            o.lastRebuild = NowMs();
            Apply(o, ref);
            ++n;
        }
    }
    for (UInt32 id : reset)
    {
        Log("cell reset %08X: away more than %.0f game hours, damage forgotten", id, ResetHours());
        for (auto it = g_live.begin(); it != g_live.end();)
            if (it->id == id)
                RemovePiece(*it), it = g_live.erase(it);
            else
                ++it;
        DropStanding(g_objs[id]);
        DropTiles(g_objs[id]);  // nv-visuals patch 16
        g_objs.erase(id);
        ++C.cellResets;
        if (void* r = g::Form(id))
            Restore(r);  // a reloaded copy of a cut master gets the original data back
    }
}

}  // namespace dmg
