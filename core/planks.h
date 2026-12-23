// v2 (20 Dec 2026, research/MESH_OUTLINES.md, QUESTIONS.md Q17-Q18): a panel built of separate boards, read from its own
// mesh. The boards are the mesh's connected pieces that are closed boxes long for their section; the small pieces (the
// barricade's nail cards) are decoration that goes with the board under them.
//
// What holds is what the player sees (the creator, 20 Dec: the nails are the artists' decoration and the boards weren't
// laid out to stand up for real): seen face on, boards that touch or overlap hold each other up, whichever layer they
// are in; a board stays up while a chain of touching boards leads from it to the ground; the sides hold nothing. On the
// ground (Q17, may change): the bottom row, a board whose lowest point is within about a board's width of the panel's
// bottom edge.
//
// How a board breaks (Q18, the creator, 20 Dec: "a hybrid. Enough holes and chunks can cut something apart but a board
// also has a health bar before it's blown off the wall"; Q18g: "each board own damage grid"):
//   - Each board keeps 1.0's damage record of its own, in its own space (long, across, thin), scaled kBoardScale times so
//     1.0's 10 cm squares are 5 cm on a board: energy builds up per square, a square past its strength opens ragged,
//     round holes, Gauss discs, swings and blasts as on any plank wall. A hole stays on the board hit; a round that goes
//     through goes on to the board behind, which takes it where the line comes out.
//   - Cut apart: once openings cut a board's squares into separate parts, it snaps there; each part is a piece of its own
//     (with its share of the board's health, by size), judged by the support rule; parts too small to matter are
//     splinters and go.
//   - Health: every hit takes some of the piece's health, seen or not; empty, the piece is blown off whole, pushed the
//     way the last hit went. Damage is on the game's own scale: a round 0.85 sqrt(J) per pellet where it lands (9mm
//     about 20, 5.56 36, .308 50, .50 110), a swing its weapon's base damage times kMeleeDamageMul (a power attack 1.5
//     times), a blast kBlastDamagePerKg x kg TNT over the metres to the board squared.
//
// Example, the vanilla DoorBarricade: 14 boards (261 x 21 x 2.8 cm, eight at the back and six in front), three on the
// ground; break board 3 (a back board at mid-height) and the six above it fall. Plain C++, host-tested.
#pragma once
#include "cut.h"
#include "pieces.h"
#include "record.h"
#include "rules.h"
#include <algorithm>
#include "dents.h"
#include "lips.h"
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

namespace nvd
{

// ---- Q18's numbers (the creator, 20 Dec: "come up with your own numbers as needed and make sure we can just tune it
// later": each has an INI line under [Planks]). Hits to blow a 2.6 m board off (health 300) when they are spread out
// (hits in one spot cut it sooner): 9mm 16, 10mm 13, 5.56 9, .308 7, .50 3, 12 gauge buckshot 3 shells; a sledgehammer
// 4 swings (3 power attacks), a super sledge 2 (1); a frag grenade 0.8 m off breaks it, 1.5 m off takes a third.
constexpr float kBoardScale = 2.f;          // board space: game units times this (10 cm squares become 5 cm)
constexpr float kBoardHealth = 300.f;       // a 2.6 m board's health; shorter boards less, by length ([Planks] fBoardHealth)
constexpr float kBoardRefCm = 260.f;
constexpr float kRoundDamage = 0.85f;       // a round's damage per pellet: this x sqrt(J) where it lands ([Planks] fRoundDamage)
constexpr float kMeleeDamageMul = 3.5f;     // a swing's: its weapon's base damage x this ([Planks] fMeleeDamage)
constexpr float kBlastDamagePerKg = 800.f;  // a blast's: this x kg TNT / m^2 to the board, from 0.5 m in ([Planks] fBlastDamage)
constexpr int kSplinterSquares = 8;         // a cut-off part under this many squares (8 x 25 cm^2) is splinters: it goes
constexpr float kCutCover = 0.5f;           // a square at least this much in openings is cut through
constexpr float kBlowSpeed = 2.5f;          // m/s a piece blown off leaves with, along the last hit ([Planks] fBlowSpeed)
// A piece knocked off by a swing or a blast leaves as hard as it was hit (21 Dec, the creator: "you break off a panel and
// it just floats there ... When I break something, the thing should kind of fly off"): a swing gives it
// kSwingKgMsPerHp kg m/s per health point it took (a sledgehammer's 87 on a 35 kg sheet: 4.5 m/s), a blast its push
// (as fallen pieces get it: kBlastKgMs per kg of charge at 1 m, over the distance squared), at most kThrowMax.
constexpr float kSwingKgMsPerHp = 1.8f;
constexpr float kBlastKgMs = 1200.f;
constexpr float kSwingThrowMax = 9.f;       // m/s
// Q29: a sheet of a shack or an RV (20 to 75 kg) takes less of it: a super sledge's 245 on a 44 kg sheet 4.5 m/s (it was 9,
// and the sheet sailed 10 m)
constexpr float kSheetKgMsPerHp = 0.8f;
constexpr float kSheetThrowMax = 5.f;       // m/s
constexpr float kBurstShare = 0.5f, kBurstMax = 3.f;  // Q36: what a crate's other boards get of the blow that broke it, m/s at most
constexpr float kBlastThrowMax = 15.f;      // m/s
// What a square past its strength passes on: a quarter of the rest to each of its four neighbours (1.0's panels pass
// half to each, which doubles the energy at every ring: on 5 cm squares one .50 round would open 30 cm). With a
// quarter, a .50 round (5,500 J into the wood) opens five squares, a ragged hole about 12 cm across; a 5.56 round one.
constexpr float kBoardSpill = 0.25f;

// The follow-through (the creator, 20 Dec, night: "with a super sledge we make it so that the hit follows through and
// hits ... just 2 extra boards aside from the initial one it hit"; a sledgehammer breaks the single board it hits): a
// two-handed melee weapon whose record's damage is at least kFollowDamage (the super sledge's 70; also the Mean Super
// Sledge, Chainsaw, Oh, Baby! and Thermic Lance) also takes the same bite and damage from the kFollowBoards standing
// boards nearest the hit, within kFollowCm of it. The game's own swing at objects (0x008AE660) plays no animation: the
// attack animation is the same on a wall and in the air, so the follow-through shows in what breaks.
constexpr int kFollowBoards = 2;
constexpr float kFollowDamage = 70.f, kFollowCm = 60.f;

struct BoardRules
{
    float tough = 1.f;  // [Toughness]: times its health and its squares' strength (Record::tough)
    float health = kBoardHealth, roundDamage = kRoundDamage, meleeMul = kMeleeDamageMul, blastPerKg = kBlastDamagePerKg;
    int followBoards = kFollowBoards;
    float followDamage = kFollowDamage, followCm = kFollowCm;
    // Q19 (the creator, 21 Dec): the barricade boards a door closed, nobody hides behind it: its boards don't pull each
    // other down. Each keeps its health bar and is knocked off by enough rounds or swings. false: no support chain
    // (pieces go only when their health runs out or as splinters); true: the "held up as seen" rule (Q17)
    bool collapse = true;
    // Q23 (21 Dec, the Violet's camp shacks, core/shack.h): rounds through sheet metal take this share of a round's
    // damage from a sheet (they hole it, they don't knock it off); once this share of a shack's mass is down, the rest
    // falls with it ("propped together"; 0 never)
    float sheetRoundMul = 1.f, collapseShare = 0.f;
    float rvCollapse = 0.f;  // Q30: an RV with this share of its metal down comes down whole (0: off)
    // Q26 (core/rv.h): a blast with this pressure (kPa) on a piece obliterates it (its squares open, no body; 0 never)
    float obliterateKPa = 0.f;
    float keepShare = 0.f;  // Q36: a blast that would open more than the rest of a piece tears it off, this share of it whole
    // Q26 stretch (core/dents.h): a swing at a sheet of a solid model (a shack's, an RV's) dents it: radius dentCm +
    // dentCmPerDamage x the weapon's damage, depth stepCm + stepCmPerDamage x damage a swing, at most maxDentCm
    bool dents = false;
    float dentCm = 18.f, dentCmPerDamage = 0.3f, stepCm = 4.f, stepCmPerDamage = 0.12f, maxDentCm = 22.f;
};

// How many boards past the first a swing goes through (weaponType: the game's, 2 two-handed melee; damage: the record's).
inline int SwingFollow(const BoardRules& r, int weaponType, float damage)
{
    return weaponType == 2 && damage >= r.followDamage ? std::max(0, r.followBoards) : 0;
}

// 1.0's thin wood with the squares' strength for their area in board space (a quarter: 562 J a 5 cm square).
inline const Material* BoardWood()
{
    static const Material m = {"thin wood", 2, 2250.f / (kBoardScale * kBoardScale), 280.f, 99, 1e30f, true, false};
    return &m;
}

// Sheet metal for a shack's sheets (Q23), board space as BoardWood: rounds of class 3 and up go through.
inline const Material* BoardSheet()
{
    static const Material m = {"sheet metal", 3, 3000.f / (kBoardScale * kBoardScale), 350.f, 99, 1e30f, true, false};
    return &m;
}

// An oriented box in object space: axes long, across, thin (unit), half sizes along them.
struct OBox
{
    float c[3] = {0, 0, 0};
    float a[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float h[3] = {0, 0, 0};
    float Along(const float* p, int ax) const
    {
        return (p[0] - c[0]) * a[ax][0] + (p[1] - c[1]) * a[ax][1] + (p[2] - c[2]) * a[ax][2];
    }
    // its lowest point along a direction (object space, unit): the shacks' world up
    float Lowest3(const float* up) const
    {
        float l = c[0] * up[0] + c[1] * up[1] + c[2] * up[2];
        for (int ax = 0; ax < 3; ++ax)
            l -= h[ax] * std::fabs(a[ax][0] * up[0] + a[ax][1] * up[1] + a[ax][2] * up[2]);
        return l;
    }
    // its lowest point along the panel's up (u, v components of world up)
    float Lowest(const Frame& f, float upU, float upV) const
    {
        const float d0 = a[0][f.u] * upU + a[0][f.v] * upV, d1 = a[1][f.u] * upU + a[1][f.v] * upV;
        return c[f.u] * upU + c[f.v] * upV - h[0] * std::fabs(d0) - h[1] * std::fabs(d1);
    }
};

struct Board : OBox
{
    int unit = 0;   // Q36: which crate or barrel of a small thing's model it belongs to (core/small.h)
    float lip = 0;  // Q34: how wide a lip its open edges get (core/lips.h), units; 0: none
    float kg = 0;
    int tris = 0;
    bool fallen = false;  // nothing of it stands
    bool ground = false;  // in the bottom row (whole, at the start)
    bool sheet = false;   // sheet metal (a shack's corrugated sheets, Q23), not a board
    Record rec;           // its damage, in board space (u long, v across, k thin; kBoardScale per unit)
    int splitAt = -1;     // rec.version when its parts were last found
    std::vector<Dent> dents;  // Q26 stretch: its dents (board space)
    // Q26: an RV panel's box is grown through its thickness to hold its inside face (rounds find it); its metal itself
    // (the standing collision, the body it falls as) is the slab skinH thick (half) at skinK along a[2] from c. <= 0:
    // the box is the metal
    float skinK = 0, skinH = 0;
    bool scraps = false;  // Q29: torn bits of it hang on along its edges (its solid squares) though it is down
    Bend bend;            // Q29: a fallen piece's fold (core/loose.h: the piece's own copy; never a standing board's)
    bool frame = false;   // Q32: a section of an RV's frame (rails, axles, wheels): a box, no sheet (no dents, folds or torn bits)
    void ToLocal(const float* p, float* q) const
    {
        for (int ax = 0; ax < 3; ++ax)
            q[ax] = kBoardScale * Along(p, ax);
    }
    void FromLocal(const float* q, float* p) const
    {
        for (int i = 0; i < 3; ++i)
            p[i] = c[i] + (a[0][i] * q[0] + a[1][i] * q[1] + a[2][i] * q[2]) / kBoardScale;
    }
    void DirToLocal(const float* d, float* q) const
    {
        for (int ax = 0; ax < 3; ++ax)
            q[ax] = a[ax][0] * d[0] + a[ax][1] * d[1] + a[ax][2] * d[2];
    }
    void DirFromLocal(const float* q, float* d) const
    {
        for (int i = 0; i < 3; ++i)
            d[i] = a[0][i] * q[0] + a[1][i] * q[1] + a[2][i] * q[2];
    }
};

// A piece of a board: the whole board at first, then each part it is cut into. Pieces hold each other up.
struct BoardPiece
{
    int board = -1;
    std::vector<int> cells;  // its squares in the board's grid
    float x0 = 0, x1 = 0;    // its span along the board (units from the board's centre)
    float hp = 0, hpMax = 0;
    bool fallen = false, ground = false;
    bool broken = false;     // blown off: its health ran out
    bool shoved = false;     // Q36: let go with its crate or barrel, thrown by part of the blow that broke it (push, throwV)
    bool splinters = false;  // gone as splinters (no body)
    float push[3] = {0, 0, 0};  // the last hit's direction (object space, unit)
    float hitU = 0, hitV = 0;   // where the last hit struck it (board space)
    Bend bend;                  // Q29: how it was folded as it came off (sheets)
    float throwV = 0;           // m/s the last hit throws it at once blown off (0: [Planks] fBlowSpeed)
};

// A nail site: decoration only (the cards go with the board they sit on)
struct Nail
{
    float p[3] = {0, 0, 0};  // the site's centre (object space; its depth is the card's)
    int board = -1;          // the board its cards go with
    int cards = 0;           // detail pieces at the site
};

// What never changes once the boards are found (shared with the cut jobs): per shape, per triangle, the board it
// belongs to (its own triangles, or a card on it; -1 none), and per board, per shape, its triangles in board space.
struct BoardMeshes
{
    std::vector<std::vector<int>> owner;
    std::vector<std::vector<Mesh>> local;
    // Q29: the shapes with an RV's overlays and long trims cut along its seams (owner is per triangle of these); empty:
    // the model's own
    std::vector<Mesh> cut;
};

// Q29: torn bits of a panel that stay on what still stands beside it (its board's squares; the board holding them)
struct Scrap
{
    int board = -1, holder = -1;
    std::vector<int> cells;
};

constexpr float kFrameTough = 3.f;  // Q32: a frame section takes this many times the blast that obliterates a panel

struct Planks
{
    Frame f;
    std::vector<Board> planks;
    std::vector<BoardPiece> pieces;
    std::vector<Nail> nails;
    std::vector<std::vector<int>> touch;  // per piece: the standing pieces it touches or overlaps, seen face on
    std::shared_ptr<const BoardMeshes> mesh;
    BoardRules rules;
    int details = 0, contacts = 0;  // contacts: touching pairs (standing pieces)
    float upU = 0, upV = 1, bottom = 0, groundUnits = 0;  // the bottom row (SetGround)
    // Q23: a shack is solid, not a panel: what touches is found in 3D, a piece is held by the pieces it touches that
    // reach lower (or as low), and its ground is the lowest along up (object space)
    bool solid = false;
    float up[3] = {0, 0, 1};
    float kgStart = 0;  // the standing mass at the start (collapseShare)
    // Q26 (core/rv.h): an RV's panels; the chassis (the triangles of no panel) stands in restBox until a blast wipes the
    // RV out (restGone); pieces obliterated by blasts so far
    bool rv = false, restGone = false;
    float floor = 0;
    int chassisParts = 0, obliterated = 0;
    OBox restBox;
    // Q29: per RV panel: the panels its metal meets; a trim (narrow) holds on to a panel, never to another trim; based:
    // it stands on the floor or the chassis
    std::vector<std::vector<int>> meets;
    std::vector<uint8_t> trim, based;
    std::vector<std::vector<int>> on;  // Q32: per based panel: the frame sections under it (one of them must stand)
    int frames = 0;                    // Q32: frame sections (the last boards)
    // Q32: metal shelves and ramps (core/shack.h SheetKind): its ground is whatever reaches as low as its lowest point;
    // release: what held it up is gone, all of it comes down at the next step; least: pieces it takes to be one
    bool standing = false, release = false;
    size_t least = 3;
    // Q36 (core/small.h): each crate's or barrel's weight whole; once unitShare of it is off, the rest comes apart; the
    // ground of a barrel pile, as boxes
    std::vector<float> unitKg;
    float unitShare = 0;
    std::vector<OBox> restBoxes;
    std::vector<std::vector<std::vector<int>>> backing;  // per trim: along its length, the panels behind each spot
    std::vector<Scrap> scraps;
    // per board, per square: its panel's own mesh covers it (1), or it lies in a doorway or other opening the model has
    // (0); the standing collision covers only what's covered (RVPieceBoxes). Empty: all covered.
    std::vector<std::vector<uint8_t>> cover;
    bool Ok() const { return planks.size() >= least; }
    int Standing() const
    {
        int n = 0;
        for (const BoardPiece& p : pieces)
            n += !p.fallen;
        return n;
    }
    int Ground() const
    {
        int n = 0;
        for (const BoardPiece& p : pieces)
            n += p.ground && !p.fallen;
        return n;
    }
    int BoardsStanding() const
    {
        int n = 0;
        for (const Board& b : planks)
            n += !b.fallen;
        return n;
    }
};

// What counts as a board (the research's rule, in cm): at least 30 long, at most 12 thick and 32 across, three times as
// long as it is across, and a closed shape filling over half its box.
constexpr float kBoardMinLongCm = 30.f, kBoardMaxThickCm = 12.f, kBoardMaxAcrossCm = 32.f, kBoardFill = 0.5f;
constexpr float kSiteCm = 3.f;       // detail pieces this close (seen face on) are one nail site
constexpr float kFaceTouchCm = 1.5f; // two boards' outlines this close, seen face on, touch
constexpr float kFootCm = 1.f;       // a nail this far outside a board's outline still counts as on it
constexpr float kGroundCm = 24.f;    // the bottom row: lowest point within this of the panel's bottom (Q17; one width)
constexpr float kShackTouchCm = 4.f; // Q23: a shack's pieces this close in 3D touch
constexpr float kShackLevelCm = 3.f; // ... and reaching this nearly as low, each holds the other

inline float Cm(float units) { return units / kUnitsPerM * 100.f; }
inline float Units(float cm) { return cm / 100.f * kUnitsPerM; }

namespace planks_detail
{
struct UF
{
    std::vector<int> p;
    explicit UF(size_t n) : p(n) { for (size_t i = 0; i < n; ++i) p[i] = (int)i; }
    int F(int x) { while (p[x] != x) x = p[x] = p[p[x]]; return x; }
    void U(int a, int b) { a = F(a), b = F(b); if (a != b) p[a] = b; }
};

// The smallest rectangle round 2D points, turned about the panel's thin axis: angle search, 1 degree, then 0.05.
inline void MinRect(const std::vector<std::pair<float, float>>& q, float& ang, float lo[2], float hi[2])
{
    auto area = [&](float t, float* l, float* h) {
        const float cs = std::cos(t), sn = std::sin(t);
        l[0] = l[1] = 1e30f, h[0] = h[1] = -1e30f;
        for (const auto& p : q)
        {
            const float x = p.first * cs + p.second * sn, y = -p.first * sn + p.second * cs;
            l[0] = std::min(l[0], x), h[0] = std::max(h[0], x), l[1] = std::min(l[1], y), h[1] = std::max(h[1], y);
        }
        return (h[0] - l[0]) * (h[1] - l[1]);
    };
    const float d2r = 3.14159265f / 180.f;
    float best = 1e30f, bt = 0, l[2], h[2];
    for (int deg = 0; deg < 180; ++deg)
    {
        const float a = area(deg * d2r, l, h);
        if (a < best)
            best = a, bt = deg * d2r;
    }
    const float t0 = bt;
    for (float dd = -1.f; dd <= 1.f; dd += 0.05f)
    {
        const float a = area(t0 + dd * d2r, l, h);
        if (a < best)
            best = a, bt = t0 + dd * d2r;
    }
    area(bt, lo, hi);
    ang = bt;
}

// Volume of a closed triangle set (divergence theorem), absolute.
inline float Volume(const Mesh& m, const std::vector<int>& tris)
{
    double v = 0;
    for (int t : tris)
    {
        const float *A = m.v[m.idx[3 * t]].p, *B = m.v[m.idx[3 * t + 1]].p, *C = m.v[m.idx[3 * t + 2]].p;
        v += A[0] * (B[1] * C[2] - B[2] * C[1]) - A[1] * (B[0] * C[2] - B[2] * C[0]) + A[2] * (B[0] * C[1] - B[1] * C[0]);
    }
    return (float)std::fabs(v / 6.0);
}

// Is a point (seen face on: its u and v) inside a box's outline, grown by g units?
inline bool InFoot(const OBox& b, const Frame& f, float u, float v, float g)
{
    float p[3] = {b.c[0], b.c[1], b.c[2]};
    p[f.u] = u, p[f.v] = v;
    return std::fabs(b.Along(p, 0)) <= b.h[0] + g && std::fabs(b.Along(p, 1)) <= b.h[1] + g;
}

// Where a line from p along d enters and leaves a box (grown); false: it misses or the box is behind.
inline bool RayBox(const OBox& P, const float* p, const float* d, float grow, float& t0, float& t1)
{
    t0 = -1e30f, t1 = 1e30f;
    for (int ax = 0; ax < 3; ++ax)
    {
        const float o = P.Along(p, ax);
        const float dd = d[0] * P.a[ax][0] + d[1] * P.a[ax][1] + d[2] * P.a[ax][2];
        const float h = P.h[ax] + grow;
        if (std::fabs(dd) < 1e-8f)
        {
            if (std::fabs(o) > h)
                return false;
        }
        else
        {
            float ta = (-h - o) / dd, tb = (h - o) / dd;
            if (ta > tb)
                std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1)
                return false;
        }
    }
    return t1 >= 0;
}

// The connected pieces of each shape after welding equal positions (0.05 units): (shape, its triangles), in shape
// order then first triangle order.
inline std::vector<std::pair<int, std::vector<int>>> ConnectedParts(const std::vector<const Mesh*>& shapes)
{
    std::vector<std::pair<int, std::vector<int>>> parts;
    for (size_t s = 0; s < shapes.size(); ++s)
    {
        const Mesh& m = *shapes[s];
        const size_t nt = m.Tris();
        // weld equal positions (0.05 units), then triangles sharing a welded vertex are one part
        std::unordered_map<int64_t, int> ids;
        std::vector<int> vid(m.v.size());
        for (size_t i = 0; i < m.v.size(); ++i)
        {
            const int64_t x = (int64_t)std::llround(m.v[i].p[0] / 0.05f), y = (int64_t)std::llround(m.v[i].p[1] / 0.05f),
                          z = (int64_t)std::llround(m.v[i].p[2] / 0.05f);
            const int64_t key = (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL);
            // a hash of the three; collisions only join far-apart vertices, so check and fall back to a new id
            auto it = ids.find(key);
            if (it != ids.end())
            {
                const Vtx& o = m.v[(size_t)it->second];
                if (std::fabs(o.p[0] - m.v[i].p[0]) < 0.1f && std::fabs(o.p[1] - m.v[i].p[1]) < 0.1f &&
                    std::fabs(o.p[2] - m.v[i].p[2]) < 0.1f)
                {
                    vid[i] = vid[(size_t)it->second];
                    continue;
                }
            }
            ids[key] = (int)i;
            vid[i] = (int)i;
        }
        UF uf(m.v.size());
        for (size_t t = 0; t < nt; ++t)
        {
            uf.U(vid[m.idx[3 * t]], vid[m.idx[3 * t + 1]]);
            uf.U(vid[m.idx[3 * t]], vid[m.idx[3 * t + 2]]);
        }
        std::unordered_map<int, int> part;
        for (size_t t = 0; t < nt; ++t)
        {
            const int r = uf.F(vid[m.idx[3 * t]]);
            auto it = part.find(r);
            if (it == part.end())
            {
                it = part.emplace(r, (int)parts.size()).first;
                parts.push_back({(int)s, {}});
            }
            parts[(size_t)it->second].second.push_back((int)t);
        }
    }
    return parts;
}

inline void Append(Mesh& dst, const Mesh& src)
{
    if (src.idx.empty())
        return;
    if (dst.idx.empty() && dst.v.empty())
        dst.hasN = src.hasN, dst.hasUV = src.hasUV, dst.hasC = src.hasC, dst.hasTB = src.hasTB;
    const uint32_t base = (uint32_t)dst.v.size();
    dst.v.insert(dst.v.end(), src.v.begin(), src.v.end());
    for (uint32_t i : src.idx)
        dst.idx.push_back(base + i);
}
}  // namespace planks_detail

// Do two boxes' outlines (grown by g units) overlap, seen face on? (separating axes in 2D, the four in-plane axes)
inline bool FootsOverlap(const OBox& A, const OBox& B, const Frame& f, float g = 0.f)
{
    const OBox* P[2] = {&A, &B};
    for (int s = 0; s < 2; ++s)
        for (int ax = 0; ax < 2; ++ax)
        {
            const float L[2] = {P[s]->a[ax][f.u], P[s]->a[ax][f.v]};
            const float d = (B.c[f.u] - A.c[f.u]) * L[0] + (B.c[f.v] - A.c[f.v]) * L[1];
            float r = 0;
            for (int q = 0; q < 2; ++q)
                for (int bx = 0; bx < 2; ++bx)
                    r += (P[q]->h[bx] + 0.5f * g) * std::fabs(P[q]->a[bx][f.u] * L[0] + P[q]->a[bx][f.v] * L[1]);
            if (std::fabs(d) > r)
                return false;
        }
    return true;
}

// Do two boxes (grown by g units) overlap in 3D? (separating axes: 3 + 3 face axes, 9 edge crosses)
inline bool BoxesOverlap(const OBox& A, const OBox& B, float g = 0.f)
{
    const float d[3] = {B.c[0] - A.c[0], B.c[1] - A.c[1], B.c[2] - A.c[2]};
    auto sep = [&](const float* L) {
        const float ll = L[0] * L[0] + L[1] * L[1] + L[2] * L[2];
        if (ll < 1e-10f)
            return false;
        float ra = 0, rb = 0;
        for (int i = 0; i < 3; ++i)
        {
            ra += (A.h[i] + 0.5f * g) * std::fabs(A.a[i][0] * L[0] + A.a[i][1] * L[1] + A.a[i][2] * L[2]);
            rb += (B.h[i] + 0.5f * g) * std::fabs(B.a[i][0] * L[0] + B.a[i][1] * L[1] + B.a[i][2] * L[2]);
        }
        return std::fabs(d[0] * L[0] + d[1] * L[1] + d[2] * L[2]) > ra + rb;
    };
    for (int i = 0; i < 3; ++i)
        if (sep(A.a[i]) || sep(B.a[i]))
            return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            const float* x = A.a[i];
            const float* y = B.a[j];
            const float L[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
            if (sep(L))
                return false;
        }
    return true;
}

// How much a piece weighs (its board's mass by its share of the board's length).
inline float PieceKg(const Board& b, const OBox& p) { return b.kg * p.h[0] / std::max(1e-3f, b.h[0]); }

// The triangles of a mesh whose owner passes keep(owner), vertices compacted.
template <class Keep>
inline Mesh Filter(const Mesh& m, const std::vector<int>& owner, Keep keep)
{
    Mesh o;
    o.hasN = m.hasN, o.hasUV = m.hasUV, o.hasC = m.hasC, o.hasTB = m.hasTB;
    std::vector<int> map(m.v.size(), -1);
    for (size_t t = 0; t < m.Tris(); ++t)
    {
        if (!keep(t < owner.size() ? owner[t] : -1))
            continue;
        for (int c = 0; c < 3; ++c)
        {
            const uint32_t i = m.idx[3 * t + (size_t)c];
            if (map[i] < 0)
                map[i] = (int)o.v.size(), o.v.push_back(m.v[i]);
            o.idx.push_back((uint32_t)map[i]);
        }
    }
    return o;
}

// A mesh into a board's space and back (positions, normals, tangents; UVs and colours as they are).
inline Mesh MeshToBoard(const Board& b, const Mesh& m)
{
    Mesh o = m;
    for (Vtx& v : o.v)
    {
        float q[3];
        b.ToLocal(v.p, q), std::copy(q, q + 3, v.p);
        b.DirToLocal(v.n, q), std::copy(q, q + 3, v.n);
        b.DirToLocal(v.t, q), std::copy(q, q + 3, v.t);
        b.DirToLocal(v.b, q), std::copy(q, q + 3, v.b);
    }
    return o;
}
inline Mesh MeshFromBoard(const Board& b, const Mesh& m)
{
    Mesh o = m;
    for (Vtx& v : o.v)
    {
        float q[3];
        b.FromLocal(v.p, q), std::copy(q, q + 3, v.p);
        b.DirFromLocal(v.n, q), std::copy(q, q + 3, v.n);
        b.DirFromLocal(v.t, q), std::copy(q, q + 3, v.t);
        b.DirFromLocal(v.b, q), std::copy(q, q + 3, v.b);
    }
    return o;
}

// A piece's box: the board's, over the piece's span along it.
// A box's metal only (Board::skinK/skinH): an RV panel's slab, not its grown box.
inline OBox SkinOf(const Board& b, OBox q)
{
    if (b.skinH <= 0)
        return q;
    for (int i = 0; i < 3; ++i)
        q.c[i] += b.a[2][i] * b.skinK;
    q.h[2] = b.skinH;
    return q;
}

// A piece's mass: its board's over its share of the length.
inline float PieceKg(const Board& b, const BoardPiece& p)
{
    return std::max(1.f, b.kg * (p.x1 - p.x0) / std::max(1e-3f, 2.f * b.h[0]));
}

inline OBox PieceBounds(const Board& b, const BoardPiece& p)
{
    OBox q;
    std::copy(&b.a[0][0], &b.a[0][0] + 9, &q.a[0][0]);
    q.h[0] = std::max(0.1f, 0.5f * (p.x1 - p.x0)), q.h[1] = b.h[1], q.h[2] = b.h[2];
    const float m = 0.5f * (p.x0 + p.x1);
    for (int i = 0; i < 3; ++i)
        q.c[i] = b.c[i] + b.a[0][i] * m;
    return q;
}

// A piece's span along its board, from its squares (units from the board's centre, within the board).
inline void PieceSpan(const Board& b, BoardPiece& p)
{
    const Record& r = b.rec;
    int i0 = r.nu, i1 = -1;
    for (int c : p.cells)
        i0 = std::min(i0, c % r.nu), i1 = std::max(i1, c % r.nu);
    if (i1 < 0)
    {
        p.x0 = p.x1 = 0;
        return;
    }
    p.x0 = std::max(-b.h[0], (r.u0 + i0 * kCell) / kBoardScale);
    p.x1 = std::min(b.h[0], (r.u0 + (i1 + 1) * kCell) / kBoardScale);
}

// Which standing pieces touch, seen face on (outlines within kFaceTouchCm; pieces of one board never: a cut is between
// them).
inline void BuildTouch(Planks& pl)
{
    const size_t n = pl.pieces.size();
    pl.touch.assign(n, {});
    pl.contacts = 0;
    std::vector<OBox> box(n);
    for (size_t i = 0; i < n; ++i)
        box[i] = PieceBounds(pl.planks[(size_t)pl.pieces[i].board], pl.pieces[i]);
    if (pl.solid)
    {
        // Q23: in 3D, within kShackTouchCm; the lower one holds the higher (within kShackLevelCm of each other: each
        // holds the other, side by side)
        std::vector<float> low(n);
        for (size_t i = 0; i < n; ++i)
            low[i] = box[i].Lowest3(pl.up);
        const float g = Units(kShackTouchCm), lev = Units(kShackLevelCm);
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j)
            {
                if (pl.pieces[i].fallen || pl.pieces[j].fallen || pl.pieces[i].board == pl.pieces[j].board ||
                    !BoxesOverlap(box[i], box[j], g))
                    continue;
                ++pl.contacts;
                if (low[i] <= low[j] + lev)
                    pl.touch[i].push_back((int)j);
                if (low[j] <= low[i] + lev)
                    pl.touch[j].push_back((int)i);
            }
        return;
    }
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            if (!pl.pieces[i].fallen && !pl.pieces[j].fallen && pl.pieces[i].board != pl.pieces[j].board &&
                FootsOverlap(box[i], box[j], pl.f, Units(kFaceTouchCm)))
                pl.touch[i].push_back((int)j), pl.touch[j].push_back((int)i), ++pl.contacts;
}

// The boards, what touches what and the nail sites of a panel (meshes in object space, one per shape; f the panel's
// frame). density: kg per m^3. Each board gets its damage record and one piece with its full health.
inline Planks FindPlanks(const std::vector<const Mesh*>& shapes, const Frame& f, float density = 500.f, uint32_t seed = 1,
                         const BoardRules& rules = BoardRules())
{
    using namespace planks_detail;
    Planks out;
    out.f = f;
    out.rules = rules;
    auto bm = std::make_shared<BoardMeshes>();
    struct Part
    {
        int shape;
        std::vector<int> tris;
        Board box;
        float fill = 0, depth = 0, cu = 0, cv = 0;
        bool board = false;
    };
    std::vector<Part> parts;
    bm->owner.resize(shapes.size());
    for (size_t s = 0; s < shapes.size(); ++s)
        bm->owner[s].assign(shapes[s]->Tris(), -1);
    for (auto& cp : planks_detail::ConnectedParts(shapes))
    {
        parts.push_back(Part());
        parts.back().shape = cp.first;
        parts.back().tris = std::move(cp.second);
    }
    // each part's box: its thin axis the panel's, its long axis the smallest rectangle's seen face on
    for (Part& P : parts)
    {
        const Mesh& m = *shapes[(size_t)P.shape];
        std::vector<std::pair<float, float>> q;
        float klo = 1e30f, khi = -1e30f, su = 0, sv = 0;
        for (int t : P.tris)
            for (int c = 0; c < 3; ++c)
            {
                const float* p = m.v[m.idx[3 * t + c]].p;
                q.push_back({p[f.u], p[f.v]});
                klo = std::min(klo, p[f.k]), khi = std::max(khi, p[f.k]);
                su += p[f.u], sv += p[f.v];
            }
        P.cu = su / q.size(), P.cv = sv / q.size(), P.depth = 0.5f * (klo + khi);
        float ang, lo[2], hi[2];
        MinRect(q, ang, lo, hi);
        const float cs = std::cos(ang), sn = std::sin(ang);
        float ax0[3] = {0, 0, 0}, ax1[3] = {0, 0, 0}, ax2[3] = {0, 0, 0};
        ax0[f.u] = cs, ax0[f.v] = sn, ax1[f.u] = -sn, ax1[f.v] = cs, ax2[f.k] = 1;
        float h0 = 0.5f * (hi[0] - lo[0]), h1 = 0.5f * (hi[1] - lo[1]);
        float m0 = 0.5f * (lo[0] + hi[0]), m1 = 0.5f * (lo[1] + hi[1]);
        if (h1 > h0)  // long axis first
        {
            std::swap(h0, h1);
            std::swap(m0, m1);
            for (int i = 0; i < 3; ++i)
                std::swap(ax0[i], ax1[i]);
            for (int i = 0; i < 3; ++i)
                ax1[i] = -ax1[i];
            m1 = -m1;
        }
        Board& b = P.box;
        for (int i = 0; i < 3; ++i)
            b.c[i] = ax0[i] * m0 + ax1[i] * m1;
        b.c[f.k] = P.depth;
        // right-handed (a turn, never a mirror, so board space keeps the triangles' winding): flip the across axis
        const float det = ax0[0] * (ax1[1] * ax2[2] - ax1[2] * ax2[1]) - ax0[1] * (ax1[0] * ax2[2] - ax1[2] * ax2[0]) +
                          ax0[2] * (ax1[0] * ax2[1] - ax1[1] * ax2[0]);
        if (det < 0)
            for (int i = 0; i < 3; ++i)
                ax1[i] = -ax1[i];
        for (int i = 0; i < 3; ++i)
            b.a[0][i] = ax0[i], b.a[1][i] = ax1[i], b.a[2][i] = ax2[i];
        b.h[0] = h0, b.h[1] = h1, b.h[2] = 0.5f * (khi - klo);
        b.tris = (int)P.tris.size();
        const float boxV = 8.f * b.h[0] * b.h[1] * std::max(1e-3f, b.h[2]);
        P.fill = Volume(m, P.tris) / boxV;
        const float L = Cm(2 * b.h[0]), W = Cm(2 * b.h[1]), T = Cm(2 * b.h[2]);
        P.board = L >= kBoardMinLongCm && T <= kBoardMaxThickCm && W <= kBoardMaxAcrossCm && L >= 3 * W && P.fill > kBoardFill;
        if (P.board)
        {
            const float m3 = (2 * b.h[0] / kUnitsPerM) * (2 * b.h[1] / kUnitsPerM) * (2 * b.h[2] / kUnitsPerM);
            b.kg = m3 * density;
        }
    }
    std::vector<int> boardOf(parts.size(), -1);
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].board)
        {
            boardOf[i] = (int)out.planks.size();
            out.planks.push_back(parts[i].box);
            for (int t : parts[i].tris)
                bm->owner[(size_t)parts[i].shape][(size_t)t] = boardOf[i];
        }
    if (out.planks.size() < 3)
    {
        out.mesh = bm;
        return out;
    }
    const size_t nb = out.planks.size();
    // details into sites (kSiteCm apart seen face on), each detail's triangles given to the board it sits on
    std::vector<int> det;
    for (size_t i = 0; i < parts.size(); ++i)
        if (!parts[i].board)
            det.push_back((int)i);
    out.details = (int)det.size();
    std::vector<uint8_t> used(det.size(), 0);
    const float g = Units(kFootCm);
    for (size_t i = 0; i < det.size(); ++i)
    {
        if (used[i])
            continue;
        std::vector<int> grp = {(int)i};
        used[i] = 1;
        const Part& Pi = parts[(size_t)det[i]];
        for (size_t j = i + 1; j < det.size(); ++j)
        {
            const Part& Pj = parts[(size_t)det[j]];
            if (!used[j] && std::hypot(Cm(Pj.cu - Pi.cu), Cm(Pj.cv - Pi.cv)) < kSiteCm)
                grp.push_back((int)j), used[j] = 1;
        }
        Nail n;
        float su = 0, sv = 0, sk = 0;
        for (int q : grp)
            su += parts[(size_t)det[(size_t)q]].cu, sv += parts[(size_t)det[(size_t)q]].cv, sk += parts[(size_t)det[(size_t)q]].depth;
        su /= grp.size(), sv /= grp.size(), sk /= grp.size();
        n.p[f.u] = su, n.p[f.v] = sv, n.p[f.k] = sk;
        n.cards = (int)grp.size();
        std::vector<int> on;
        for (size_t b = 0; b < nb; ++b)
            if (InFoot(out.planks[b], f, su, sv, g))
                on.push_back((int)b);
        // the board its cards go with: of the boards under it, the nearest in depth (its head sits on that face);
        // none under it: the nearest board
        int own = -1;
        float bestD = 1e30f;
        for (int b : on)
        {
            const float d = std::fabs(out.planks[(size_t)b].c[f.k] - sk);
            if (d < bestD)
                bestD = d, own = b;
        }
        if (own < 0)
            for (size_t b = 0; b < nb; ++b)
            {
                const float d = std::hypot(out.planks[b].c[f.u] - su, out.planks[b].c[f.v] - sv);
                if (d < bestD)
                    bestD = d, own = (int)b;
            }
        for (int q : grp)
        {
            const Part& P = parts[(size_t)det[(size_t)q]];
            for (int t : P.tris)
                bm->owner[(size_t)P.shape][(size_t)t] = own;
        }
        n.board = own;
        out.nails.push_back(n);
    }
    // each board's damage record in its own space, its triangles there, and its one piece
    bm->local.assign(nb, std::vector<Mesh>(shapes.size()));
    for (size_t b = 0; b < nb; ++b)
    {
        Board& B = out.planks[b];
        Frame bf;
        bf.k = 2, bf.u = 0, bf.v = 1;
        for (int ax = 0; ax < 3; ++ax)
            bf.lo[ax] = -kBoardScale * B.h[ax], bf.hi[ax] = kBoardScale * B.h[ax];
        InitPanel(B.rec, bf, BoardWood(), seed * 2654435761u + (uint32_t)b * 40503u + 1u);
        B.rec.tough = rules.tough;
        for (size_t s = 0; s < shapes.size(); ++s)
        {
            Mesh own = Filter(*shapes[s], bm->owner[s], [&](int w) { return w == (int)b; });
            if (!own.idx.empty())
                bm->local[b][s] = MeshToBoard(B, own);
        }
        BoardPiece p;
        p.board = (int)b;
        for (int c = 0; c < (int)B.rec.state.size(); ++c)
            p.cells.push_back(c);
        PieceSpan(B, p);
        p.hp = p.hpMax = rules.tough * rules.health * Cm(2 * B.h[0]) / kBoardRefCm;
        out.pieces.push_back(p);
        B.splitAt = B.rec.version;
    }
    out.mesh = bm;
    BuildTouch(out);
    return out;
}

// On a shack's ground (Q23): lying flat (its thin axis near up) with its lowest point within groundUnits of the deck's,
// or reaching below the deck (a sheet hanging down a trailer's side). A wall or post standing on the deck is held by
// the deck, not the ground.
inline bool OnShackGround(const Planks& pl, const OBox& b)
{
    const float low = b.Lowest3(pl.up);
    if (pl.standing)
        return low - pl.bottom <= pl.groundUnits;
    if (low < pl.bottom - Units(kShackLevelCm))
        return true;
    const float lying = std::fabs(b.a[2][0] * pl.up[0] + b.a[2][1] * pl.up[1] + b.a[2][2] * pl.up[2]);
    return lying > 0.8f && low - pl.bottom <= pl.groundUnits;
}

// A shack's ground (Q23): pieces whose lowest point along up (object space, unit) is within `units` of the lowest
// wood's (its deck, lying on the trailers). Returns how many; sets the start mass of what stands on it.
inline int SetGround3(Planks& pl, const float* up, float units)
{
    const float l = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    for (int k = 0; k < 3; ++k)
        pl.up[k] = l > 1e-3f ? up[k] / l : (k == 2 ? 1.f : 0.f);
    // the deck: the lowest wood (a sheet may hang lower down a trailer's side; it stands on the ground too)
    float bottom = 1e30f;
    for (const Board& b : pl.planks)
        if (!b.sheet && !pl.standing)
            bottom = std::min(bottom, b.Lowest3(pl.up));
    if (bottom > 1e29f)
        for (const Board& b : pl.planks)
            bottom = std::min(bottom, b.Lowest3(pl.up));
    pl.bottom = bottom, pl.groundUnits = units;
    for (Board& b : pl.planks)
        b.ground = OnShackGround(pl, b);
    int n = 0;
    pl.kgStart = 0;
    for (BoardPiece& p : pl.pieces)
    {
        const OBox bx = PieceBounds(pl.planks[(size_t)p.board], p);
        n += (p.ground = !p.fallen && OnShackGround(pl, bx));
        if (!p.fallen && !p.ground)
            pl.kgStart += PieceKg(pl.planks[(size_t)p.board], bx);
    }
    BuildTouch(pl);
    return n;
}

// The bottom row (Q17): pieces whose lowest point, along the panel's up (upU, upV: world up in its plane), is within
// `units` of the lowest board's (whole boards, at the start; kept for the pieces cut later). Returns how many.
inline int SetGround(Planks& pl, float upU, float upV, float units)
{
    const Frame& f = pl.f;
    const float l = std::hypot(upU, upV);
    if (l < 1e-3f)
        upU = 0, upV = 1;
    else
        upU /= l, upV /= l;
    float bottom = 1e30f;
    for (const Board& b : pl.planks)
        bottom = std::min(bottom, b.Lowest(f, upU, upV));
    pl.upU = upU, pl.upV = upV, pl.bottom = bottom, pl.groundUnits = units;
    for (Board& b : pl.planks)
        b.ground = b.Lowest(f, upU, upV) - bottom <= units;
    int n = 0;
    for (BoardPiece& p : pl.pieces)
        n += (p.ground = !p.fallen && PieceBounds(pl.planks[(size_t)p.board], p).Lowest(f, upU, upV) - bottom <= units);
    return n;
}

// ---- a board's record

// Is (u, v) in board space open: an open or fallen square, a ragged edge's reach, a round hole?
inline bool OpenAt(const Record& r, float u, float v, bool ragged = true)
{
    int i, j;
    if (r.CellAt(u, v, i, j) && r.state[r.Index(i, j)] != kSolid)
        return true;
    if (ragged && InRagged(r, u, v))
        return true;
    for (const RoundHole& h : r.holes)
        if ((h.u - u) * (h.u - u) + (h.v - v) * (h.v - v) <= h.r * h.r)
            return true;
    return false;
}

// Energy into a board's square: past its strength it opens and a quarter of the rest goes to each of its four
// neighbours (kBoardSpill), and on from any that open. Returns how many opened.
inline int BoardDeposit(Record& r, int i, int j, float joules)
{
    if (!r.mat || i < 0 || j < 0 || i >= r.nu || j >= r.nv)
        return 0;
    const float strength = r.CellJ();
    int opened = 0, guard = 0;
    std::deque<std::pair<int, float>> q;
    q.push_back({r.Index(i, j), joules});
    while (!q.empty() && guard++ < 100000)
    {
        const int c = q.front().first;
        const float e = q.front().second;
        q.pop_front();
        if (r.state[(size_t)c] != kSolid)
            continue;
        r.energy[(size_t)c] += e;
        if ((size_t)c < r.hitJ.size())
            r.hitJ[(size_t)c] += e;
        if (r.energy[(size_t)c] < strength)
            continue;
        const float over = r.energy[(size_t)c] - strength;
        r.state[(size_t)c] = kOpen;
        ++opened;
        if (over <= 0)
            continue;
        const int ci = c % r.nu, cj = c / r.nu;
        const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; ++k)
        {
            const int ni = ci + di[k], nj = cj + dj[k];
            if (ni >= 0 && nj >= 0 && ni < r.nu && nj < r.nv && r.state[(size_t)r.Index(ni, nj)] == kSolid)
                q.push_back({r.Index(ni, nj), over * kBoardSpill});
        }
    }
    if (opened)
        ++r.version;
    return opened;
}

// One round on a board at (u, v) in board space: 1.0's panel rule (HitPanel) with the board's squares (BoardDeposit) and
// round holes their own size in board space.
inline PanelHit BoardHit(Record& r, float u, float v, const Round& rd, int passed = -1)
{
    PanelHit h;
    if (!r.mat)
        return h;
    for (int p = 0; p < std::max(1, rd.pellets); ++p)
    {
        const bool through = passed >= 0 ? passed != 0 : rd.cls >= r.mat->holeClass;
        const float taken = through ? rd.energy * (1.f - kThroughKept) : rd.energy;
        h.through |= through;
        h.taken += taken;
        if (through)
        {
            h.holeR = HoleRadius(rd) * kBoardScale;
            r.holes.push_back({u, v, h.holeR});
            ++r.version;
        }
        int i, j;
        if (r.CellAt(u, v, i, j))
            h.opened += BoardDeposit(r, i, j, taken);
        else
            h.offGrid = true;
    }
    return h;
}

// A square cut through: open, or at least kCutCover of it in openings (3 x 3 samples).
inline bool SquareCut(const Record& r, int c, bool ragged = true)
{
    if (r.state[(size_t)c] != kSolid)
        return true;
    const int i = c % r.nu, j = c / r.nu;
    int n = 0;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b)
            n += OpenAt(r, r.u0 + (i + (a + 0.5f) / 3.f) * kCell, r.v0 + (j + (b + 0.5f) / 3.f) * kCell, ragged);
    return n >= kCutCover * 9.f;
}

// The same for a solid square of many, the ragged shapes of the open ones round it kept from one to the next.
inline bool SolidCut(const Record& r, int c, bool ragged, std::unordered_map<int, Outline>& shapes)
{
    const int i = c % r.nu, j = c / r.nu;
    const Outline* by[8];
    int nb = 0;
    for (int a = -1; ragged && a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
        {
            const int ni = i + a, nj = j + b;
            if (!(a || b) || ni < 0 || nj < 0 || ni >= r.nu || nj >= r.nv || r.state[(size_t)r.Index(ni, nj)] == kSolid)
                continue;
            const auto it = shapes.emplace(r.Index(ni, nj), Outline());
            if (it.second)
                it.first->second = RaggedSquare(r, ni, nj);
            if (it.first->second.N() >= 3)
                by[nb++] = &it.first->second;
        }
    int n = 0;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b)
        {
            const float u = r.u0 + (i + (a + 0.5f) / 3.f) * kCell, v = r.v0 + (j + (b + 0.5f) / 3.f) * kCell;
            bool open = false;
            for (int k = 0; k < nb && !open; ++k)
                open = by[k]->Contains(u, v);
            for (size_t k = 0; k < r.holes.size() && !open; ++k)
            {
                const RoundHole& h = r.holes[k];
                open = (h.u - u) * (h.u - u) + (h.v - v) * (h.v - v) <= h.r * h.r;
            }
            n += open;
        }
    return n >= kCutCover * 9.f;
}

// ---- cut apart (Q18): each standing piece of a board whose record changed, split where its squares are cut through.
// The parts keep the piece's health by their share of its squares; the cut squares open (the break shows) and parts
// under kSplinterSquares go as splinters. Returns how many pieces changed (split or went).
inline int SplitBoards(Planks& pl, bool ragged = true)
{
    int changed = 0;
    for (size_t b = 0; b < pl.planks.size(); ++b)
    {
        Board& B = pl.planks[b];
        if (B.fallen || B.rec.version == B.splitAt)
            continue;
        Record& r = B.rec;
        const size_t np = pl.pieces.size();
        std::vector<uint8_t> ask;  // its squares that may be cut through
        std::unordered_map<int, Outline> shapes;  // its open ones' ragged shapes
        for (size_t pi = 0; pi < np; ++pi)
        {
            if (pl.pieces[pi].board != (int)b || pl.pieces[pi].fallen)
                continue;
            const std::vector<int> cells = pl.pieces[pi].cells;
            std::vector<uint8_t> mine(r.state.size(), 0), cut(r.state.size(), 0), seen(r.state.size(), 0);
            // 22 Dec: only a square beside an open one or under a round hole can be cut through while solid (SquareCut):
            // the rest aren't asked, nine points each, over a trailer's 100,000 squares
            if (ask.empty())
            {
                ask.assign(r.state.size(), 0);
                auto mark = [&](int i0, int i1, int j0, int j1) {
                    for (int j = std::max(0, j0); j <= std::min(r.nv - 1, j1); ++j)
                        for (int i = std::max(0, i0); i <= std::min(r.nu - 1, i1); ++i)
                            ask[(size_t)r.Index(i, j)] = 1;
                };
                for (int c = 0; c < (int)r.state.size(); ++c)
                    if (r.state[(size_t)c] != kSolid)
                        mark(c % r.nu - 1, c % r.nu + 1, c / r.nu - 1, c / r.nu + 1);
                for (const RoundHole& h : r.holes)
                    mark((int)std::floor((h.u - h.r - r.u0) / kCell) - 1, (int)std::floor((h.u + h.r - r.u0) / kCell) + 1,
                         (int)std::floor((h.v - h.r - r.v0) / kCell) - 1, (int)std::floor((h.v + h.r - r.v0) / kCell) + 1);
            }
            for (int c : cells)
                mine[(size_t)c] = 1, cut[(size_t)c] = r.state[(size_t)c] != kSolid || (ask[(size_t)c] && SolidCut(r, c, ragged, shapes));
            std::vector<std::vector<int>> parts;
            for (int c0 : cells)
            {
                if (seen[(size_t)c0] || cut[(size_t)c0])
                    continue;
                std::vector<int> part, st{c0};
                seen[(size_t)c0] = 1;
                while (!st.empty())
                {
                    const int c = st.back();
                    st.pop_back();
                    part.push_back(c);
                    const int i = c % r.nu, j = c / r.nu;
                    const int nb[4][2] = {{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}};
                    for (const auto& q : nb)
                        if (q[0] >= 0 && q[0] < r.nu && q[1] >= 0 && q[1] < r.nv)
                        {
                            const int n = r.Index(q[0], q[1]);
                            if (mine[(size_t)n] && !cut[(size_t)n] && !seen[(size_t)n])
                                seen[(size_t)n] = 1, st.push_back(n);
                        }
                }
                parts.push_back(std::move(part));
            }
            if (parts.size() == 1)
                continue;  // still one piece (its holes don't cut it through)
            ++changed;
            std::vector<std::vector<int>> keep;
            size_t total = 0;
            for (auto& part : parts)
                if ((int)part.size() >= kSplinterSquares)
                    total += part.size(), keep.push_back(std::move(part));
            // the cut and the splinters go: every square of the piece no kept part holds opens
            std::vector<uint8_t> kept(r.state.size(), 0);
            for (const auto& k : keep)
                for (int c : k)
                    kept[(size_t)c] = 1;
            for (int c : cells)
                if (!kept[(size_t)c] && r.state[(size_t)c] == kSolid)
                    r.state[(size_t)c] = kOpen;
            ++r.version;
            ask.clear(), shapes.clear();  // squares opened: another piece of the board looks again
            const BoardPiece was = pl.pieces[pi];
            if (keep.empty())
            {
                BoardPiece& p = pl.pieces[pi];
                p.fallen = p.splinters = true, p.cells.clear();
                continue;
            }
            for (size_t k = 0; k < keep.size(); ++k)
            {
                BoardPiece p = was;
                const float share = (float)keep[k].size() / (float)total;
                p.cells = std::move(keep[k]);
                p.hp = was.hp * share, p.hpMax = was.hpMax * share;
                PieceSpan(B, p);
                p.ground = pl.solid ? OnShackGround(pl, PieceBounds(B, p))
                                    : PieceBounds(B, p).Lowest(pl.f, pl.upU, pl.upV) - pl.bottom <= pl.groundUnits;
                if (k == 0)
                    pl.pieces[pi] = std::move(p);
                else
                    pl.pieces.push_back(std::move(p));
            }
        }
        B.splitAt = r.version;
        B.fallen = std::none_of(pl.pieces.begin(), pl.pieces.end(), [&](const BoardPiece& q) { return q.board == (int)b && !q.fallen; });
    }
    if (changed)
        BuildTouch(pl);
    return changed;
}

// Standing pieces whose health ran out: blown off (broken, fallen). Returns them.
inline std::vector<int> BreakPieces(Planks& pl)
{
    std::vector<int> out;
    for (size_t i = 0; i < pl.pieces.size(); ++i)
        if (!pl.pieces[i].fallen && pl.pieces[i].hp <= 0)
            pl.pieces[i].broken = pl.pieces[i].fallen = true, out.push_back((int)i);
    return out;
}

// Pieces no chain of standing, touching pieces ties to a standing piece on the ground: marked fallen and returned
// (each once).
inline std::vector<int> Unsupported(Planks& pl)
{
    const size_t n = pl.pieces.size();
    std::vector<uint8_t> held(n, 0);
    std::vector<int> st;
    for (size_t i = 0; i < n; ++i)
        if (pl.pieces[i].ground && !pl.pieces[i].fallen)
            held[i] = 1, st.push_back((int)i);
    while (!st.empty())
    {
        const int i = st.back();
        st.pop_back();
        if ((size_t)i >= pl.touch.size())
            continue;
        for (int o : pl.touch[(size_t)i])
            if (!held[(size_t)o] && !pl.pieces[(size_t)o].fallen)
                held[(size_t)o] = 1, st.push_back(o);
    }
    std::vector<int> out;
    for (size_t i = 0; i < n; ++i)
        if (!held[i] && !pl.pieces[i].fallen)
            pl.pieces[i].fallen = true, out.push_back((int)i);
    return out;
}

// ---- Q29: a sheet torn off (an RV's panel, a shack's sheet)

namespace rv_detail
{
// Squared distance from p to triangle abc (Ericson, Real-Time Collision Detection 5.1.5).
inline float PointTri2(const float* p, const float* a, const float* b, const float* c)
{
    auto sub = [](const float* x, const float* y, float* o) { o[0] = x[0] - y[0], o[1] = x[1] - y[1], o[2] = x[2] - y[2]; };
    auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    float ab[3], ac[3], ap[3], q[3];
    sub(b, a, ab), sub(c, a, ac), sub(p, a, ap);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    auto at = [&](const float* x) { float d[3]; sub(p, x, d); return dot(d, d); };
    if (d1 <= 0 && d2 <= 0)
        return at(a);
    float bp[3];
    sub(p, b, bp);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return at(b);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
    {
        const float v = d1 / (d1 - d3);
        for (int k = 0; k < 3; ++k)
            q[k] = a[k] + v * ab[k];
        return at(q);
    }
    float cp[3];
    sub(p, c, cp);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return at(c);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
    {
        const float w = d2 / (d2 - d6);
        for (int k = 0; k < 3; ++k)
            q[k] = a[k] + w * ac[k];
        return at(q);
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
    {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (int k = 0; k < 3; ++k)
            q[k] = b[k] + w * (c[k] - b[k]);
        return at(q);
    }
    const float den = 1.f / (va + vb + vc), v = vb * den, w = vc * den;
    for (int k = 0; k < 3; ++k)
        q[k] = a[k] + ab[k] * v + ac[k] * w;
    return at(q);
}

inline uint32_t Hash(uint32_t x) { x ^= x >> 16, x *= 0x7feb352du, x ^= x >> 15, x *= 0x846ca68bu; return x ^ (x >> 16); }
inline float Rand01(uint32_t seed, uint32_t i) { return (float)(Hash(seed + i * 2654435761u) & 0xFFFFFF) / 16777216.f; }
}  // namespace rv_detail

constexpr float kScrapHoldCm = 12.f;   // a torn bit stays only within this of a standing neighbour's metal
constexpr float kScrapShare = 0.35f;   // the share of a panel's edge that leaves torn bits behind

constexpr float kTrimBacked = 0.34f;   // a trim falls once less of its length than this has a panel beside it

// RV panels nothing holds any more: no chain of standing panels that meet ties them to the floor or the chassis, or a
// trim (a belt, a gutter) with too little left beside it. (21 Dec: trims and strips hung in the air once the panels round
// them were gone.) Marked fallen and returned.
inline std::vector<int> RVUnheld(Planks& pl)
{
    std::vector<int> out;
    const size_t nb = pl.planks.size();
    if (pl.meets.size() != nb)
        return out;
    for (bool more = true; more;)
    {
        more = false;
        std::vector<uint8_t> up(nb, 0), held(nb, 0);
        for (const BoardPiece& p : pl.pieces)
            if (!p.fallen)
                up[(size_t)p.board] = 1;
        std::vector<int> st;
        for (size_t b = 0; b < nb; ++b)
            if (up[b] && pl.based[b] &&
                (b >= pl.on.size() || pl.on[b].empty() ||
                 std::any_of(pl.on[b].begin(), pl.on[b].end(), [&](int f) { return up[(size_t)f] != 0; })))
                held[b] = 1, st.push_back((int)b);
        while (!st.empty())
        {
            const int b = st.back();
            st.pop_back();
            for (int o : pl.meets[(size_t)b])
                if (up[(size_t)o] && !held[(size_t)o])
                    held[(size_t)o] = 1, st.push_back(o);
        }
        for (size_t b = 0; b < nb; ++b)
            if (held[b] && pl.trim[b] && !pl.based[b])
            {
                size_t backed = 0;
                for (const auto& spot : pl.backing[b])
                    backed += std::any_of(spot.begin(), spot.end(), [&](int o) { return up[(size_t)o] != 0; });
                held[b] = backed > 0 && (float)backed >= kTrimBacked * (float)pl.backing[b].size();
            }
        for (size_t i = 0; i < pl.pieces.size(); ++i)
            if (!pl.pieces[i].fallen && !held[(size_t)pl.pieces[i].board])
                pl.pieces[i].fallen = true, out.push_back((int)i), more = true;
    }
    return out;
}

// A sheet coming off: folded over the hit when it was knocked off, its edge torn: bits of it stay on the standing
// panels beside it (an RV's). Before LeaveBoard.
inline void RVTearOff(Planks& pl, int piece)
{
    using namespace rv_detail;
    BoardPiece& P = pl.pieces[(size_t)piece];
    Board& B = pl.planks[(size_t)P.board];
    Record& r = B.rec;
    if (P.cells.empty() || B.frame)
        return;
    int i0 = r.nu, i1 = -1, j0 = r.nv, j1 = -1;
    for (int c : P.cells)
        i0 = std::min(i0, c % r.nu), i1 = std::max(i1, c % r.nu), j0 = std::min(j0, c / r.nu), j1 = std::max(j1, c / r.nu);
    const float lo[2] = {r.u0 + i0 * kCell, r.v0 + j0 * kCell}, hi[2] = {r.u0 + (i1 + 1) * kCell, r.v0 + (j1 + 1) * kCell};
    const float W = hi[0] - lo[0], H = hi[1] - lo[1];
    const uint32_t seed = r.seed + (uint32_t)piece * 977u;
    if (P.broken)
    {
        float dl[3];
        B.DirToLocal(P.push, dl);
        Bend& b = P.bend;
        b.u = std::min(std::max(P.hitU, lo[0] + 0.15f * W), hi[0] - 0.15f * W);
        b.v = std::min(std::max(P.hitV, lo[1] + 0.15f * H), hi[1] - 0.15f * H);
        const float a = (Rand01(seed, 1) - 0.5f) * (H > 0.5f * W ? 1.3f : 0.4f);  // the fold up to 37 degrees off straight across
        b.du = std::cos(a), b.dv = std::sin(a);
        b.half = std::max(std::max(std::fabs(hi[0] - b.u), std::fabs(lo[0] - b.u)), 1.f);
        const float most = kBoardScale * Units(24.f);
        const float amp = std::min(most, b.half * (0.16f + 0.10f * Rand01(seed, 2)));
        b.amp = dl[2] >= 0 ? -amp : amp;  // the ends stay behind the way it was hit
        b.cu = Rand01(seed, 3) < 0.5f ? lo[0] : hi[0], b.cv = Rand01(seed, 4) < 0.5f ? lo[1] : hi[1];
        b.cr = std::max(1.f, 0.55f * std::min(W, H)), b.ph = 6.2832f * Rand01(seed, 5);
    }
    if (!pl.rv || !P.broken || !pl.mesh || i1 - i0 < 7 || j1 - j0 < 7 || pl.meets.size() != pl.planks.size())
        return;
    // torn bits: runs of 2 to 6 squares along each edge, deepest in their middle
    std::vector<uint8_t> mine(r.state.size(), 0);
    for (int c : P.cells)
        mine[(size_t)c] = r.state[(size_t)c] == kSolid && WoodBits(r, c) != 0;
    const std::vector<Mesh>& own = pl.mesh->local[(size_t)P.board];
    auto surface = [&](float u, float v, float* w) {  // the panel's own metal at (u, v), nearest the middle of its box
        float best = 1e30f;
        for (const Mesh& m : own)
            for (size_t t = 0; t < m.Tris(); ++t)
            {
                const float *A = m.v[m.idx[3 * t]].p, *Q = m.v[m.idx[3 * t + 1]].p, *C = m.v[m.idx[3 * t + 2]].p;
                const float d = (Q[0] - A[0]) * (C[1] - A[1]) - (Q[1] - A[1]) * (C[0] - A[0]);
                if (std::fabs(d) < 1e-3f)
                    continue;
                const float x = ((u - A[0]) * (C[1] - A[1]) - (v - A[1]) * (C[0] - A[0])) / d;
                const float y = ((Q[0] - A[0]) * (v - A[1]) - (Q[1] - A[1]) * (u - A[0])) / d;
                if (x < -0.01f || y < -0.01f || x + y > 1.01f)
                    continue;
                const float z = A[2] + x * (Q[2] - A[2]) + y * (C[2] - A[2]);
                if (std::fabs(z - kBoardScale * B.skinK) < std::fabs(best))
                    best = z - kBoardScale * B.skinK;
            }
        if (best > 1e29f)
            return false;
        const float l[3] = {u, v, best + kBoardScale * B.skinK};
        B.FromLocal(l, w);
        return true;
    };
    std::vector<uint8_t> standing(pl.planks.size(), 0);
    for (const BoardPiece& p : pl.pieces)
        if (!p.fallen)
            standing[(size_t)p.board] = 1;
    auto holder = [&](const float* w) {
        const float reach = Units(kScrapHoldCm);
        float best = reach * reach;
        int who = -1;
        for (int o : pl.meets[(size_t)P.board])
        {
            if (!standing[(size_t)o])
                continue;
            const Board& O = pl.planks[(size_t)o];
            float l[3];
            O.ToLocal(w, l);
            for (const Mesh& m : pl.mesh->local[(size_t)o])
                for (size_t t = 0; t < m.Tris(); ++t)
                {
                    const float d = PointTri2(l, m.v[m.idx[3 * t]].p, m.v[m.idx[3 * t + 1]].p, m.v[m.idx[3 * t + 2]].p) /
                                    (kBoardScale * kBoardScale);
                    if (d < best)
                        best = d, who = o;
                }
        }
        return who;
    };
    std::vector<uint8_t> torn(r.state.size(), 0);
    uint32_t n = 100;
    for (int side = 0; side < 4; ++side)
    {
        const bool along = side < 2;  // the edges along u (bottom, top), then along v
        const int a0 = along ? i0 : j0, a1 = along ? i1 : j1;
        for (int a = a0 + (int)(4 * Rand01(seed, n++)); a <= a1 - 1;)
        {
            const int len = 2 + (int)(5 * Rand01(seed, n++));
            const int gap = 1 + (int)(2.f * (float)len * (1.f - kScrapShare) / kScrapShare * Rand01(seed, n++));
            const int depth = 1 + (Rand01(seed, n++) < 0.45f && len > 2);
            std::vector<int> cells;
            for (int k = 0; k < len && a + k <= a1; ++k)
                for (int d = 0; d < ((k == 0 || k == len - 1) ? 1 : depth); ++d)
                {
                    const int i = along ? a + k : (side == 2 ? i0 + d : i1 - d), j = along ? (side == 0 ? j0 + d : j1 - d) : a + k;
                    const int c = r.Index(i, j);
                    if (mine[(size_t)c] && !torn[(size_t)c])
                        cells.push_back(c);
                }
            const int m = a + len / 2;
            a += len + gap;
            if (cells.size() < 2)
                continue;
            const float u = along ? r.u0 + (m + 0.5f) * kCell : (side == 2 ? lo[0] : hi[0]) + (side == 2 ? 0.5f : -0.5f) * kCell;
            const float v = along ? (side == 0 ? lo[1] : hi[1]) + (side == 0 ? 0.5f : -0.5f) * kCell : r.v0 + (m + 0.5f) * kCell;
            float w[3];
            const int who = surface(u, v, w) ? holder(w) : -1;
            if (who < 0)
                continue;
            for (int c : cells)
                torn[(size_t)c] = 1;
            pl.scraps.push_back({P.board, who, std::move(cells)});
            B.scraps = true;
        }
    }
    P.cells.erase(std::remove_if(P.cells.begin(), P.cells.end(), [&](int c) { return torn[(size_t)c] != 0; }), P.cells.end());
}

// Torn bits whose holder is down go with it.
inline void RVDropScraps(Planks& pl)
{
    if (pl.scraps.empty())
        return;
    std::vector<uint8_t> standing(pl.planks.size(), 0), left(pl.planks.size(), 0);
    for (const BoardPiece& p : pl.pieces)
        if (!p.fallen)
            standing[(size_t)p.board] = 1;
    std::vector<Scrap> keep;
    for (Scrap& s : pl.scraps)
        if (standing[(size_t)s.holder] && !pl.restGone)
            left[(size_t)s.board] = 1, keep.push_back(std::move(s));
        else
        {
            Record& r = pl.planks[(size_t)s.board].rec;
            for (int c : s.cells)
                r.state[(size_t)c] = kFallen;
            ++r.version;
            pl.planks[(size_t)s.board].splitAt = r.version;
        }
    pl.scraps = std::move(keep);
    for (size_t b = 0; b < pl.planks.size(); ++b)
        pl.planks[b].scraps = left[b] != 0;
}

// A fallen piece leaves its board: its squares are fallen (the standing cut leaves them out). The board is down once no
// piece of it stands.
inline void LeaveBoard(Planks& pl, int piece)
{
    BoardPiece& p = pl.pieces[(size_t)piece];
    Board& B = pl.planks[(size_t)p.board];
    for (int c : p.cells)
        B.rec.state[(size_t)c] = kFallen;
    ++B.rec.version;
    B.splitAt = B.rec.version;  // the other pieces' squares are as they were
    B.fallen = std::none_of(pl.pieces.begin(), pl.pieces.end(), [&](const BoardPiece& q) { return q.board == p.board && !q.fallen; });
}

// One rebuild's worth (Q18): cut-apart boards split, pieces out of health blown off, then what lost its way to the
// ground. Each fallen piece leaves its board. Returns the pieces that fall now (splinters not among them).
inline std::vector<int> PlankStep(Planks& pl, bool ragged = true, int* split = nullptr, int* blown = nullptr)
{
    const int s = SplitBoards(pl, ragged);
    std::vector<int> drop = BreakPieces(pl);
    const int b = (int)drop.size();
    if (pl.rules.collapse)
        for (int i : Unsupported(pl))
            drop.push_back(i);
    if (pl.rv && !drop.empty())
        for (int i : RVUnheld(pl))
            drop.push_back(i);
    if (pl.release)  // Q32
    {
        pl.release = false;
        for (size_t i = 0; i < pl.pieces.size(); ++i)
            if (!pl.pieces[i].fallen)
                pl.pieces[i].fallen = true, drop.push_back((int)i);
    }
    if (pl.solid && pl.rules.collapseShare > 0 && pl.kgStart > 0 && !drop.empty())
    {
        // Q23: propped together: once collapseShare of what stood on its ground is down, the rest of it comes down
        // (the deck stays where it lies unless broken)
        float kg = 0;
        for (const BoardPiece& p : pl.pieces)
            if (!p.fallen && !p.ground)
                kg += PieceKg(pl.planks[(size_t)p.board], PieceBounds(pl.planks[(size_t)p.board], p));
        if (kg < (1.f - pl.rules.collapseShare) * pl.kgStart)
            for (size_t i = 0; i < pl.pieces.size(); ++i)
                if (!pl.pieces[i].fallen && (!pl.pieces[i].ground || pl.standing))
                    pl.pieces[i].fallen = true, drop.push_back((int)i);
    }
    if (!pl.unitKg.empty() && pl.unitShare > 0 && !drop.empty())
    {
        std::vector<float> up(pl.unitKg.size(), 0.f);
        for (const BoardPiece& p : pl.pieces)
            if (!p.fallen)
                up[(size_t)pl.planks[(size_t)p.board].unit] += PieceKg(pl.planks[(size_t)p.board], PieceBounds(pl.planks[(size_t)p.board], p));
        // the blow each took (its hardest thrown piece) and its middle
        struct Blow { float v = 0, d[3] = {0, 0, 0}, c[3] = {0, 0, 0}, n = 0; };
        std::vector<Blow> blow(pl.unitKg.size());
        for (const BoardPiece& p : pl.pieces)
        {
            const Board& B = pl.planks[(size_t)p.board];
            Blow& w = blow[(size_t)B.unit];
            for (int k = 0; k < 3; ++k)
                w.c[k] += B.c[k];
            w.n += 1;
            if (p.broken && p.throwV > w.v)
                w.v = p.throwV, std::copy(p.push, p.push + 3, w.d);
        }
        for (size_t i = 0; i < pl.pieces.size(); ++i)
        {
            BoardPiece& p = pl.pieces[i];
            const Board& B = pl.planks[(size_t)p.board];
            const size_t u = (size_t)B.unit;
            if (p.fallen || up[u] >= (1.f - pl.unitShare) * pl.unitKg[u])
                continue;
            p.fallen = true, drop.push_back((int)i);
            // the rest burst apart, out from the middle and along the blow: let go where they stood they lay as a whole
            // crate still (lab 22 Dec, a milk crate under a super sledge)
            float d[3];
            for (int k = 0; k < 3; ++k)
                d[k] = B.c[k] - blow[u].c[k] / blow[u].n;
            const float l = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
            for (int k = 0; k < 3; ++k)
                p.push[k] = d[k] / l + 0.7f * blow[u].d[k];
            p.throwV = std::min(kBurstMax, kBurstShare * blow[u].v);
            p.shoved = p.throwV > 0;
        }
        if (pl.rules.collapse)  // what lay on it
            for (int i : Unsupported(pl))
                drop.push_back(i);
    }
    if (pl.rv && !drop.empty() && pl.rules.rvCollapse > 0)
    {
        // Q30: too little left to hold itself up: the rest of the RV comes down (the creator, 21 Dec: "some part of the
        // frame of the RV that remains on the top as it gets destroyed": a roof on one strip of wall)
        float all = 0, up = 0;
        for (const Board& B : pl.planks)
            all += B.frame ? 0.f : B.kg;
        for (const BoardPiece& p : pl.pieces)
            if (!p.fallen && !pl.planks[(size_t)p.board].frame)
                up += PieceKg(pl.planks[(size_t)p.board], PieceBounds(pl.planks[(size_t)p.board], p));
        if (up < (1.f - pl.rules.rvCollapse) * all)
            for (size_t i = 0; i < pl.pieces.size(); ++i)
                if (!pl.pieces[i].fallen)
                    pl.pieces[i].fallen = true, drop.push_back((int)i);
    }
    if (split)
        *split = s;
    if (blown)
        *blown = b;
    for (int i : drop)
    {
        if (pl.solid && pl.planks[(size_t)pl.pieces[(size_t)i].board].sheet)
            RVTearOff(pl, i);
        LeaveBoard(pl, i);
    }
    RVDropScraps(pl);
    if (!drop.empty())
        BuildTouch(pl);
    return drop;
}

// ---- hits

// The standing pieces a line from p along d (object space) meets, nearest first: each with where it enters (t >= 0).
struct PieceHit
{
    int piece;
    float t;
    float t1 = 0;  // where the line leaves the piece's box
};
inline std::vector<PieceHit> RayPieces(const Planks& pl, const float* p, const float* d, float grow = 0.f)
{
    std::vector<PieceHit> out;
    for (size_t i = 0; i < pl.pieces.size(); ++i)
    {
        const BoardPiece& P = pl.pieces[i];
        if (P.fallen)
            continue;
        float t0, t1;
        if (planks_detail::RayBox(PieceBounds(pl.planks[(size_t)P.board], P), p, d, grow, t0, t1))
            out.push_back({(int)i, std::max(0.f, t0), t1});
    }
    std::sort(out.begin(), out.end(), [](const PieceHit& a, const PieceHit& b) { return a.t < b.t; });
    return out;
}

// A round on the boards (Q18g): along its line, each board it meets takes it where the line meets the board, unless
// that spot is open already (it passes, losing nothing); a round that goes through goes on to the next board with
// kThroughKept of its energy. Each board hit loses health (the round's damage there). passed: the ballistics mod's
// answer for the first board (-1 our own rule). reach: how far along the line to look.
struct BoardsRoundResult
{
    int boards = 0;        // boards it struck (wood)
    bool through = true;   // it came out of the last board it struck (or met no wood: gaps and openings only)
    float kept = 1.f;      // its energy share left
    float taken = 0;       // energy the boards took
    int opened = 0, holes = 0;
    int first = -1;        // the first piece struck
    float at[3] = {0, 0, 0};  // where it struck first (object space)
    float damage = 0;      // health taken
    float exit = 0;        // along the line, past the last piece it met within reach (struck or open there)
};
inline BoardsRoundResult BoardsRound(Planks& pl, const float* p, const float* d, Round rd, int passed = -1, float reach = 1e30f,
                                     bool ragged = true)
{
    BoardsRoundResult out;
    for (const PieceHit& h : RayPieces(pl, p, d, 0.3f))
    {
        if (h.t > reach)
            break;
        BoardPiece& P = pl.pieces[(size_t)h.piece];
        Board& B = pl.planks[(size_t)P.board];
        float q[3], l[3];
        for (int k = 0; k < 3; ++k)
            q[k] = p[k] + d[k] * h.t;
        B.ToLocal(q, l);
        out.exit = std::max(out.exit, h.t1);
        if (OpenAt(B.rec, l[0], l[1], ragged))
            continue;  // through an opening already there: no loss
        PanelHit ph = BoardHit(B.rec, l[0], l[1], rd, out.boards == 0 ? passed : -1);
        if (rd.energy >= kBlastHoleJ)  // Gauss-size rounds open a disc, as OpenAround (its radius in board space)
            ph.opened += OpenWorn(B.rec, l[0], l[1], kBoardScale * kCell * 3.f * std::cbrt(rd.energy / 40000.f));
        const float dmg = pl.rules.roundDamage * std::sqrt(std::max(0.f, rd.energy)) * (float)std::max(1, rd.pellets) *
                          (B.sheet ? pl.rules.sheetRoundMul : 1.f);
        P.hp -= dmg;
        std::copy(d, d + 3, P.push);
        P.throwV = 0;
        if (out.boards == 0)
            out.first = h.piece, std::copy(q, q + 3, out.at);
        ++out.boards;
        out.damage += dmg;
        out.taken += ph.taken;
        out.opened += ph.opened;
        out.holes += ph.holeR > 0;
        if (!ph.through)
        {
            out.through = false;
            break;
        }
        rd.energy *= kThroughKept;
        out.kept *= kThroughKept;
    }
    return out;
}

// Is the line open all the way (no standing board's wood on it)? For the ballistics mod's question.
inline bool BoardsOpen(const Planks& pl, const float* p, const float* d, float reach = 1e30f, bool ragged = true)
{
    for (const PieceHit& h : RayPieces(pl, p, d, 0.3f))
    {
        if (h.t > reach)
            break;
        const Board& B = pl.planks[(size_t)pl.pieces[(size_t)h.piece].board];
        float q[3], l[3];
        for (int k = 0; k < 3; ++k)
            q[k] = p[k] + d[k] * h.t;
        B.ToLocal(q, l);
        if (!OpenAt(B.rec, l[0], l[1], ragged))
            return false;
    }
    return true;
}


// A swing's bite wearing a board: each solid square within rad of (u, v) loses share of its strength. True once the middle
// one is through (any of them, off the wood).
inline bool WearDisc(Record& r, float u, float v, float rad, float share)
{
    int ci, cj;
    if (!r.mat || !r.CellAt(u, v, ci, cj))
        return true;
    const int n = (int)std::ceil(rad / kCell);
    const float strength = r.CellJ(), take = 1.0001f * share * strength;
    for (int j = std::max(0, cj - n); j <= std::min(r.nv - 1, cj + n); ++j)
        for (int i = std::max(0, ci - n); i <= std::min(r.nu - 1, ci + n); ++i)
        {
            const float du = (i - ci) * kCell, dv = (j - cj) * kCell;
            const size_t c = (size_t)r.Index(i, j);
            if (du * du + dv * dv <= rad * rad && r.state[c] == kSolid)
                r.energy[c] += take, r.hitJ[c] += take;
        }
    const size_t m = (size_t)r.Index(ci, cj);
    return r.state[m] != kSolid || r.energy[m] >= strength;
}

// A melee swing (Q2's sizes) at p, struck from the side n faces (object space, unit): the first standing board's wood
// under it takes a hole of the swing's size and damage x meleeMul (damage: the weapon's base damage, a power attack's
// 1.5 times). Returns the piece hit (-1 none).
inline int BoardsSwing(Planks& pl, const float* p, const float* n, const Swing& s, float damage, bool ragged = true,
                       int follow = 0, std::vector<int>* struck = nullptr)
{
    if (s.t < 0)
        return -1;
    float st[3], d[3] = {-n[0], -n[1], -n[2]};
    for (int k = 0; k < 3; ++k)
        st[k] = p[k] + n[k] * 20.f;
    const float rad = kBoardScale * 0.5f * s.woodCm / 100.f * kUnitsPerM;
    const bool worn = !pl.solid && pl.rules.tough > 1.f;
    auto bite = [&](int piece, const float* q) {
        BoardPiece& P = pl.pieces[(size_t)piece];
        Board& B = pl.planks[(size_t)P.board];
        float l[3];
        B.ToLocal(q, l);
        if (!pl.solid)  // Q23: on a shack a hammer wears a piece until it is knocked out whole (a sheet dents, a post
                        // gives); it opens no hole, so the next swing at that spot still lands
        {
            // [Toughness]: the bite is wider than a board, so a board twice as tough takes two swings at a spot: the first
            // leaves a gouge
            const bool cut = !worn || WearDisc(B.rec, l[0], l[1], rad, 1.f / B.rec.tough);
            B.rec.holes.push_back({l[0], l[1], cut ? rad : std::min(0.3f * rad, kBoardScale * Units(kGougeCm))});
            ++B.rec.version;
            if (cut)
                OpenDisc(B.rec, l[0], l[1], rad);
        }
        else if (B.sheet && !B.frame && pl.rules.dents)
        {
            // Q26 stretch: the sheet dents where it was struck, the way the swing went
            float dl[3];
            B.DirToLocal(d, dl);
            const float r = kBoardScale * Units(pl.rules.dentCm + pl.rules.dentCmPerDamage * damage);
            const float step = kBoardScale * Units(pl.rules.stepCm + pl.rules.stepCmPerDamage * damage);
            AddDent(B.dents, l[0], l[1], r, step, kBoardScale * Units(pl.rules.maxDentCm), dl[2] >= 0 ? 1.f : -1.f);
            ++B.rec.version;
        }
        P.hp -= damage * pl.rules.meleeMul;
        std::copy(d, d + 3, P.push);
        P.throwV = pl.solid && B.sheet ? std::min(kSheetThrowMax, kSheetKgMsPerHp * damage * pl.rules.meleeMul / PieceKg(B, P))
                                       : std::min(kSwingThrowMax, kSwingKgMsPerHp * damage * pl.rules.meleeMul / PieceKg(B, P));
        P.hitU = l[0], P.hitV = l[1];
        if (struck)
            struck->push_back(piece);
    };
    for (const PieceHit& h : RayPieces(pl, st, d, 1.f))
    {
        if (h.t > 60.f)
            break;
        const BoardPiece& P = pl.pieces[(size_t)h.piece];
        const Board& B = pl.planks[(size_t)P.board];
        float q[3], l[3];
        for (int k = 0; k < 3; ++k)
            q[k] = st[k] + d[k] * h.t;
        B.ToLocal(q, l);
        // a shack's round holes are smaller than a hammer's face: only an open square lets a swing by
        int ci, cj;
        if (pl.solid || worn ? (B.rec.CellAt(l[0], l[1], ci, cj) && B.rec.state[(size_t)B.rec.Index(ci, cj)] != kSolid)
                    : OpenAt(B.rec, l[0], l[1], ragged))
            continue;
        const int first = h.piece;
        bite(first, q);
        // the follow-through: the nearest other standing pieces (each its nearest point to the hit), within followCm
        std::vector<std::pair<float, int>> nearby;
        for (size_t i = 0; follow > 0 && i < pl.pieces.size(); ++i)
        {
            if ((int)i == first || pl.pieces[i].fallen)
                continue;
            const OBox bx = PieceBounds(pl.planks[(size_t)pl.pieces[i].board], pl.pieces[i]);
            float e[3], c[3];
            for (int ax = 0; ax < 3; ++ax)
                e[ax] = std::min(std::max(bx.Along(q, ax), -bx.h[ax]), bx.h[ax]);
            float d2 = 0;
            for (int k = 0; k < 3; ++k)
                c[k] = bx.c[k] + bx.a[0][k] * e[0] + bx.a[1][k] * e[1] + bx.a[2][k] * e[2], d2 += (c[k] - q[k]) * (c[k] - q[k]);
            if (d2 <= pl.rules.followCm * pl.rules.followCm * kUnitsPerM * kUnitsPerM / 1e4f)
                nearby.push_back({d2, (int)i});
        }
        std::sort(nearby.begin(), nearby.end());
        for (size_t f = 0; f < nearby.size() && (int)f < follow; ++f)
        {
            const int i = nearby[f].second;
            const OBox bx = PieceBounds(pl.planks[(size_t)pl.pieces[(size_t)i].board], pl.pieces[(size_t)i]);
            float e[3], c[3];
            for (int ax = 0; ax < 3; ++ax)
                e[ax] = std::min(std::max(bx.Along(q, ax), -bx.h[ax]), bx.h[ax]);
            for (int k = 0; k < 3; ++k)
                c[k] = bx.c[k] + bx.a[0][k] * e[0] + bx.a[1][k] * e[1] + bx.a[2][k] * e[2];
            bite(i, c);
        }
        return first;
    }
    return -1;
}

// A blast of kg TNT at c (object space): each standing piece's squares open by the blast's pressure as on 1.0's plank
// wall (BlastPanel's rule, by each square's distance in object space), and each piece loses blastPerKg x kg over its
// metres from the blast squared (from 0.5 m in). A piece within woodUnits (patch 17, the creator 19 Dec: thin wood goes
// within the game's blast radius) is blown off whole, away from the blast: 1.0 opened every square there, which left a
// board model nothing but splinters (lab 20 Dec: a frag 0.6 m off dropped all 14 boards as splinters, none blown off).
// Returns the squares opened; *most: the most health one piece lost.
inline int BoardsBlast(Planks& pl, const float* c, float kg, float woodUnits = 0.f, float* most = nullptr)
{
    int opened = 0;
    // Q36: a barrel or a metal crate (keepShare) is sheet metal to a blast, at its true distance: at thin wood's stretched
    // reach a frag 1 m off tore a whole barrel apart (lab 22 Dec)
    const bool sheet = pl.rules.keepShare > 0;
    const float kPa = (sheet ? BoardSheet() : BoardWood())->kPa * pl.rules.tough * PanelBlastMul();
    const float reach = sheet ? 1.f : std::max(0.1f, WoodBlastReach());
    const float within = woodUnits / (kUnitsPerM * reach * std::sqrt(pl.rules.tough));
    // 22 Dec: the distances its squares open and weaken within, once: a square well inside or outside them needs no pressure
    // of its own (a cube root, two logarithms and a power each, over a trailer's 100,000 squares)
    const float opens = 0.999f * OpensWithin(kg, kPa), weakens = 1.001f * OpensWithin(kg, 0.5f * kPa) + 0.02f;
    float top = 0;
    for (BoardPiece& P : pl.pieces)
    {
        if (P.fallen)
            continue;
        Board& B = pl.planks[(size_t)P.board];
        Record& r = B.rec;
        // the piece's nearest point to the blast (its health, and whether it is within the wood radius)
        const OBox bx = PieceBounds(B, P);
        float e[3], closest[3];
        for (int ax = 0; ax < 3; ++ax)
            e[ax] = std::min(std::max(bx.Along(c, ax), -bx.h[ax]), bx.h[ax]);
        for (int k = 0; k < 3; ++k)
            closest[k] = bx.c[k] + bx.a[0][k] * e[0] + bx.a[1][k] * e[1] + bx.a[2][k] * e[2];
        const float dm = std::sqrt((closest[0] - c[0]) * (closest[0] - c[0]) + (closest[1] - c[1]) * (closest[1] - c[1]) +
                                   (closest[2] - c[2]) * (closest[2] - c[2])) /
                         kUnitsPerM;
        if (pl.rules.obliterateKPa > 0 && Pressure(kg, dm) >= pl.rules.obliterateKPa * pl.rules.tough * (B.frame ? kFrameTough : 1.f))
        {
            // Q26: obliterated: nothing of it is left to fly
            for (int cidx : P.cells)
                if (r.state[(size_t)cidx] == kSolid)
                    r.state[(size_t)cidx] = kOpen, ++opened;
            ++r.version;
            P.fallen = P.splinters = true, P.cells.clear();
            B.fallen = std::none_of(pl.pieces.begin(), pl.pieces.end(), [&](const BoardPiece& q) { return q.board == P.board && !q.fallen; });
            ++pl.obliterated;
            continue;
        }
        float dmg = pl.rules.blastPerKg * kg / std::max(0.25f, dm * dm);
        // within the wood radius: blown off whole, no squares (Q26: never an RV's metal panels)
        const bool gone = !pl.rv && within > 0 && dm / reach <= within;
        if (gone)
            dmg = std::max(dmg, P.hp + 1.f);
        else
        {
            std::vector<std::pair<int, float>> ring;
            std::vector<std::pair<float, int>> torn;  // Q36 (keepShare)
            int here = 0, solid = 0;
            for (int cidx : P.cells)
            {
                if (r.state[(size_t)cidx] != kSolid)
                    continue;
                ++solid;
                const int i = cidx % r.nu, j = cidx / r.nu;
                const float l[3] = {r.u0 + (i + 0.5f) * kCell, r.v0 + (j + 0.5f) * kCell, 0.f};
                float q[3];
                B.FromLocal(l, q);
                const float ds = std::sqrt((q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2])) /
                                 (kUnitsPerM * reach);
                if (ds > weakens)
                    continue;
                const float Pr = ds < opens && !(pl.rules.keepShare > 0) ? 2.f * kPa : Pressure(kg, ds);
                if (Pr > kPa && pl.rules.keepShare > 0)
                    torn.push_back({Pr, cidx});
                else if (Pr > kPa)
                    r.state[(size_t)cidx] = kOpen, ++here;
                else if (Pr > 0.5f * kPa)
                    ring.push_back({cidx, Pr / kPa});
            }
            // Q36: a barrel's strip keeps this share of itself, the farthest from the blast, and flies as a torn sheet
            const int most1 = (int)((1.f - pl.rules.keepShare) * (float)solid);
            if ((int)torn.size() > most1)
            {
                std::sort(torn.begin(), torn.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                torn.resize((size_t)std::max(0, most1));
                dmg = std::max(dmg, P.hp + 1.f);
            }
            for (const auto& w : torn)
                r.state[(size_t)w.second] = kOpen, ++here;
            if (here)
            {
                ++r.version;
                for (const auto& w : ring)
                    WeakenCell(r, w.first, kWeakEdge * (w.second - 0.5f) / 0.5f);
            }
            opened += here;
        }
        P.hp -= dmg;
        top = std::max(top, dmg);
        {
            float hl[3];
            B.ToLocal(closest, hl);
            P.hitU = hl[0], P.hitV = hl[1];
        }
        float away[3] = {bx.c[0] - c[0], bx.c[1] - c[1], bx.c[2] - c[2]};
        const float al = std::sqrt(away[0] * away[0] + away[1] * away[1] + away[2] * away[2]);
        if (al > 1e-3f)
            for (int k = 0; k < 3; ++k)
                P.push[k] = away[k] / al;
        P.throwV = std::min(kBlastThrowMax, kBlastKgMs * kg / std::max(0.25f, dm * dm) / PieceKg(B, P));
    }
    if (most)
        *most = top;
    return opened;
}

// ---- meshes (on the cut's worker: the boards are copies and the meshes never change)

// The grid a board's triangles are split along before its holes are cut, in squares (1.0's panels: one): a board's
// faces are two triangles 2.6 m long, split every 5 cm they made a thousand triangles a board. Every 8 (40 cm): 30
// scattered 5.56 rounds on the vanilla barricade leave 4,254 triangles cut in 1.0 ms (every square: 23,676 in 4.5 ms).
inline float& BoardGridMul()
{
    static float m = 8.f;
    return m;
}

namespace rv_detail
{
// Pieces of each shape joined by shared vertices (the model's own seams split them), as (shape, triangles).
inline std::vector<std::pair<int, std::vector<int>>> UnweldedParts(const std::vector<const Mesh*>& shapes)
{
    std::vector<std::pair<int, std::vector<int>>> parts;
    for (size_t s = 0; s < shapes.size(); ++s)
    {
        const Mesh& m = *shapes[s];
        const size_t nt = m.Tris();
        planks_detail::UF uf(m.v.size());
        for (size_t t = 0; t < nt; ++t)
        {
            uf.U((int)m.idx[3 * t], (int)m.idx[3 * t + 1]);
            uf.U((int)m.idx[3 * t], (int)m.idx[3 * t + 2]);
        }
        std::unordered_map<int, int> part;
        for (size_t t = 0; t < nt; ++t)
        {
            const int r = uf.F((int)m.idx[3 * t]);
            auto it = part.find(r);
            if (it == part.end())
            {
                it = part.emplace(r, (int)parts.size()).first;
                parts.push_back({(int)s, {}});
            }
            parts[(size_t)it->second].second.push_back((int)t);
        }
    }
    return parts;
}
}  // namespace rv_detail

// Whether two parts' metal comes within reach (units) of each other: the corners, edge middles and middles of each one's
// triangles against the other's. (Their boxes say little: a curved panel's holds more air than metal.)
inline bool PartsTouch(const Mesh& a, const std::vector<int>& ta, const Mesh& b, const std::vector<int>& tb, float reach)
{
    auto bounds = [](const Mesh& m, int t, float* lo, float* hi, float g) {
        for (int k = 0; k < 3; ++k)
        {
            const float x = m.v[m.idx[3 * t]].p[k], y = m.v[m.idx[3 * t + 1]].p[k], z = m.v[m.idx[3 * t + 2]].p[k];
            lo[k] = std::min({x, y, z}) - g, hi[k] = std::max({x, y, z}) + g;
        }
    };
    auto one = [&](const Mesh& p, const std::vector<int>& tp, const Mesh& q, const std::vector<int>& tq) {
        float all[6] = {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f}, lo[3], hi[3];
        for (int t : tp)
        {
            bounds(p, t, lo, hi, reach);
            for (int k = 0; k < 3; ++k)
                all[k] = std::min(all[k], lo[k]), all[k + 3] = std::max(all[k + 3], hi[k]);
        }
        for (int u : tq)
        {
            bounds(q, u, lo, hi, reach);
            if (lo[0] > all[3] || hi[0] < all[0] || lo[1] > all[4] || hi[1] < all[1] || lo[2] > all[5] || hi[2] < all[2])
                continue;
            const float *A = q.v[q.idx[3 * u]].p, *B = q.v[q.idx[3 * u + 1]].p, *C = q.v[q.idx[3 * u + 2]].p;
            for (int t : tp)
                for (int c = 0; c < 7; ++c)
                {
                    static const float w[7][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {.5f, .5f, 0}, {0, .5f, .5f}, {.5f, 0, .5f}, {1 / 3.f, 1 / 3.f, 1 / 3.f}};
                    float x[3];
                    for (int k = 0; k < 3; ++k)
                        x[k] = w[c][0] * p.v[p.idx[3 * t]].p[k] + w[c][1] * p.v[p.idx[3 * t + 1]].p[k] + w[c][2] * p.v[p.idx[3 * t + 2]].p[k];
                    if (x[0] < lo[0] || x[0] > hi[0] || x[1] < lo[1] || x[1] > hi[1] || x[2] < lo[2] || x[2] > hi[2])
                        continue;
                    if (rv_detail::PointTri2(x, A, B, C) <= reach * reach)
                        return true;
                }
        }
        return false;
    };
    return one(a, ta, b, tb) || one(b, tb, a, ta);
}

// A fallen panel's torn bits as they are cut out of it: a rivet, a bar or a flap in one of their squares that no standing
// metal holds goes (Q34, 22 Dec: short bars stood in the air where a bus shell's side had been).
inline Mesh HeldBits(const Mesh& cut, const std::vector<Board>& boards, const BoardMeshes& bm, size_t self)
{
    const std::vector<const Mesh*> one = {&cut};
    const auto parts = rv_detail::UnweldedParts(one);
    const float reach = Units(kScrapHoldCm);
    std::vector<uint8_t> held(parts.size(), 0);
    std::vector<size_t> work;
    std::vector<OBox> box;
    for (const auto& q : parts)
    {
        OBox b;  // along the board's own axes
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (int t : q.second)
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k)
                {
                    const float x = cut.v[cut.idx[3 * (size_t)t + (size_t)c]].p[k];
                    lo[k] = std::min(lo[k], x), hi[k] = std::max(hi[k], x);
                }
        for (int k = 0; k < 3; ++k)
        {
            for (int j = 0; j < 3; ++j)
                b.a[k][j] = k == j ? 1.f : 0.f;
            b.c[k] = 0.5f * (lo[k] + hi[k]), b.h[k] = 0.5f * (hi[k] - lo[k]);
        }
        box.push_back(b);
    }
    for (size_t o = 0; o < boards.size() && o < bm.local.size(); ++o)
    {
        if (o == self || boards[o].fallen)
            continue;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (held[i] || !BoxesOverlap(box[i], boards[o], reach))
                continue;
            for (const Mesh& l : bm.local[o])
            {
                if (l.idx.empty() || held[i])
                    continue;
                Mesh bit;  // this part in the other's space
                for (int t : parts[i].second)
                    for (int c = 0; c < 3; ++c)
                    {
                        Vtx v;
                        boards[o].ToLocal(cut.v[cut.idx[3 * (size_t)t + (size_t)c]].p, v.p);
                        bit.idx.push_back((uint32_t)bit.v.size()), bit.v.push_back(v);
                    }
                std::vector<int> all(bit.Tris()), those(l.Tris());
                for (size_t t = 0; t < all.size(); ++t)
                    all[t] = (int)t;
                for (size_t t = 0; t < those.size(); ++t)
                    those[t] = (int)t;
                if (PartsTouch(bit, all, l, those, kBoardScale * Units(3.f)))
                    held[i] = 1, work.push_back(i);
            }
        }
    }
    while (!work.empty())
    {
        const size_t i = work.back();
        work.pop_back();
        for (size_t j = 0; j < parts.size(); ++j)
            if (!held[j] && BoxesOverlap(box[i], box[j], Units(3.f)) && PartsTouch(cut, parts[i].second, cut, parts[j].second, Units(3.f)))
                held[j] = 1, work.push_back(j);
    }
    std::vector<int> keep(cut.Tris(), 0);
    for (size_t i = 0; i < parts.size(); ++i)
        if (held[i])
            for (int t : parts[i].second)
                keep[(size_t)t] = 1;
    return Filter(cut, keep, [](int x) { return x == 1; });
}

constexpr float kLipNear = 10.f;  // units (14 cm)
// One shape as it stands: the triangles of no board, then each standing board as it is (whole: its own triangles; else
// cut by its own record, in its space). caches: one per board (or null).
inline Mesh StandingBoards(const std::vector<Board>& boards, const BoardMeshes& bm, size_t shape, const Mesh& orig, bool rims,
                           bool ragged, std::vector<CutCache>* caches = nullptr, bool rest = true)
{
    Mesh out = rest ? Filter(orig, bm.owner[shape], [](int w) { return w < 0; }) : Mesh();
    std::vector<float> lip(out.Tris(), 0.f);  // Q34: a standing sheet has a lip where no other joins it
    for (size_t b = 0; b < boards.size() && b < bm.local.size(); ++b)
    {
        lip.resize(out.Tris(), b > 0 ? boards[b - 1].lip : 0.f);
        const Board& B = boards[b];
        const Mesh& local = bm.local[b][shape];
        if (local.idx.empty() || (B.fallen && !B.scraps))
            continue;
        if (B.rec.OpenCells() == 0 && B.rec.holes.empty())
        {
            if (!B.dents.empty())
                planks_detail::Append(out, MeshFromBoard(B, DentMesh(local, B.dents)));  // Q26 stretch
            else
                planks_detail::Append(out, Filter(orig, bm.owner[shape], [&](int w) { return w == (int)b; }));
            continue;
        }
        Grid grid = PanelGrid(B.rec);
        grid.cell *= BoardGridMul();
        Mesh cut = CutPanel(local, B.rec.f, PanelOutlines(B.rec, ragged), kCell, rims, nullptr, &grid,
                            caches && b < caches->size() ? &(*caches)[b] : nullptr);
        const Mesh m = MeshFromBoard(B, B.dents.empty() ? cut : DentMesh(cut, B.dents));
        planks_detail::Append(out, B.fallen ? HeldBits(m, boards, bm, b) : m);
    }
    const size_t cutBoards = std::min(boards.size(), bm.local.size());
    lip.resize(out.Tris(), cutBoards ? boards[cutBoards - 1].lip : 0.f);
    // only where it shows: beside what has gone, whole or in part (every edge of a trailer's panels: three times its triangles)
    std::vector<const Board*> gone;
    for (const Board& B : boards)
        if (B.fallen || B.rec.OpenCells() > 0)
            gone.push_back(&B);
    AddLips(out, lip, [&](const float* p) {
        for (const Board* B : gone)
        {
            const float g = kLipNear;
            if (std::fabs(B->Along(p, 0)) <= B->h[0] + g && std::fabs(B->Along(p, 1)) <= B->h[1] + g && std::fabs(B->Along(p, 2)) <= B->h[2] + g)
                return true;
        }
        return false;
    });
    return out;
}

// A falling piece's own triangles in one shape: its board cut down to its squares (object space).
inline Mesh PieceMesh(const Board& B, const BoardPiece& P, const BoardMeshes& bm, size_t shape, bool rims, bool ragged)
{
    const Mesh& local = bm.local[(size_t)P.board][shape];
    if (local.idx.empty())
        return Mesh();
    Record only = PieceOnly(B.rec, P.cells);
    Grid grid = PanelGrid(only);
    grid.cell *= BoardGridMul();  // as the standing boards (a torn sheet on a 5 cm grid was 14,000 triangles)
    const Mesh cut = CutPanel(local, only.f, PanelOutlines(only, ragged), kCell, rims, nullptr, &grid, nullptr);
    Mesh out = MeshFromBoard(B, BendMesh(B.dents.empty() ? cut : DentMesh(cut, B.dents), P.bend));  // it keeps its dents
    AddLips(out, B.lip);
    return out;
}

// ---- for the lab

// How far a point seen face on (u, v) is outside a box's outline (0 inside), in units.
inline float OutsideFoot(const OBox& b, const Frame& f, float u, float v)
{
    float p[3] = {b.c[0], b.c[1], b.c[2]};
    p[f.u] = u, p[f.v] = v;
    const float x = std::max(0.f, std::fabs(b.Along(p, 0)) - b.h[0]), y = std::max(0.f, std::fabs(b.Along(p, 1)) - b.h[1]);
    return std::sqrt(x * x + y * y);
}

// The air pocket inside the panel's outline (its frame shrunk by `margin`) farthest from every standing piece: its
// place seen face on and its clearance (units). For the lab: where a round must pass.
inline float WidestGap(const Planks& pl, float& gu, float& gv, float margin = 3.f, float step = 1.f)
{
    const Frame& f = pl.f;
    std::vector<OBox> boxes;
    for (const BoardPiece& p : pl.pieces)
        if (!p.fallen)
            boxes.push_back(PieceBounds(pl.planks[(size_t)p.board], p));
    float best = -1;
    for (float u = f.lo[f.u] + margin; u <= f.hi[f.u] - margin; u += step)
        for (float v = f.lo[f.v] + margin; v <= f.hi[f.v] - margin; v += step)
        {
            float c = 1e30f;
            for (const OBox& b : boxes)
                c = std::min(c, OutsideFoot(b, f, u, v));
            if (c > best)
                best = c, gu = u, gv = v;
        }
    return best > 1e29f ? 0.f : best;  // no board standing: no gap to speak of
}

// A board's wear: the share of its squares open or fallen, and the most of its width cut through along one column.
inline void BoardWear(const Board& B, float& open, float& across)
{
    const Record& r = B.rec;
    int o = 0, best = 0;
    for (int i = 0; i < r.nu; ++i)
    {
        int col = 0;
        for (int j = 0; j < r.nv; ++j)
            col += SquareCut(r, r.Index(i, j));
        best = std::max(best, col);
    }
    for (uint8_t s : r.state)
        o += s != kSolid;
    open = r.state.empty() ? 0.f : (float)o / (float)r.state.size();
    across = r.nv ? (float)best / (float)r.nv : 0.f;
}

}  // namespace nvd
