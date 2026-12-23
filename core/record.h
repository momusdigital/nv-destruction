// NV Destruction: an object's damage record (tech/build.md 2). Plain C++, host-tested by tests/test_record.cpp.
//
// A panel keeps a 10 cm grid over its face (energy per square, open or fallen) and its round holes; a lump keeps its
// bites. Everything is in the object's own space (its 3D root), so the record is the same wherever the object stands.
// The cut mesh is rebuilt from the original and the record, never from an earlier cut: the same hits always give the
// same shape (the object's seed makes the ragged parts).
//
// Example: a plank wall hit four times by 5.56 rounds in one spot: four holes of 0.6 cm, the square there took
// 4 x 590 J = 2,360 J > 2,200 J and opens; the cut shows a 10 cm gap with the four holes inside it gone.
#pragma once
#include "cut.h"
#include "rules.h"
#include <deque>
#include <limits>
#include <vector>

namespace nvd {

struct RoundHole
{
    float u, v, r;
};

struct BiteRec
{
    float c[3];
    float r;
    uint32_t seed;
    bool chip = false;   // a small chip (class 3-4 on concrete), not a bite
};

enum CellState : uint8_t { kSolid = 0, kOpen = 1, kFallen = 2 };

constexpr int kSub = 4;  // wood samples per square side: 2.5 cm apart

struct Record
{
    Shape shape = Shape::Panel;
    const Material* mat = nullptr;
    // [Toughness] (22 Dec, what players asked for: "how many hits it takes"): how many times as much it takes to break it.
    // 1: as the material is. It scales what a hit does, never what can hurt it at all (classes and gates stay).
    float tough = 1.f;
    float owed = 0;  // past 8: how much of a bite the hits since the last one have earned (BiteLump)
    float CellJ() const { return mat->cellJ * tough; }  // a square opens past this energy
    float KPa() const { return mat->kPa * tough; }      // ... or this pressure
    uint32_t seed = 1;
    Frame f;
    // panels
    int nu = 0, nv = 0;
    float u0 = 0, v0 = 0;          // the grid's corner
    std::vector<float> energy;      // per square
    std::vector<float> hitJ;        // per square: the part of energy that hits put in (Deposit), not the Q4 weakening
                                    // around a new opening; what patch 10's "damaged wood carries less" counts
    std::vector<uint8_t> state;     // CellState
    std::vector<RoundHole> holes;
    float upU = 0, upV = 1;         // which way is up in the panel's plane (world up projected), for collapse
    // Where the model has material (the creator, 18 Dec: splinters hung in the air): per square, which of its
    // kSub x kSub samples the original mesh covers, seen face on (bit a + kSub * b). Empty: every sample (host tests).
    std::vector<uint16_t> wood;
    // nv-visuals patch 10: squares whose held wood carries under half their material (splintered, shot through or
    // battered), set by Collapse; the standing collision leaves them out along the top edge (StandingBoxes)
    std::vector<uint8_t> frail;
    std::vector<uint16_t> link;     // samples in the small gaps the model has between its boards (FinishWood): they join
                                    // the wood on both sides until something cuts them
    // nv-visuals patch 13: held at the edges of its material (a vehicle's sheet metal on its frame), not from below: a
    // piece falls only once it is cut free all round, whichever way the panel faces (core/shell.h)
    bool edgeHeld = false;
    // nv-visuals patch 13: where a blast measures from along the thin axis: the outside face of a vehicle's side (its
    // slab is as deep as the side's curve, so the slab's middle sits well inside the metal). NaN: the middle.
    float skinK = std::numeric_limits<float>::quiet_NaN();
    // lumps
    std::vector<BiteRec> bites;
    float removed = 0;              // volume taken by bites (units^3, estimated)
    int version = 0;                // bumped on every change that needs a new mesh
    int chips = 0;                  // how many of the bites are chips

    // Q36: a chain-link fence: the squares its posts and rails cover (they hold the mesh up and take kFrameKPa), and how
    // deep the model is in each square (a torn one leans up to 4 m out of its plane). Empty: any other panel
    std::vector<uint8_t> frame;
    std::vector<float> kLo, kHi;

    int Index(int i, int j) const { return j * nu + i; }
    bool CellAt(float u, float v, int& i, int& j) const
    {
        i = (int)std::floor((u - u0) / kCell);
        j = (int)std::floor((v - v0) / kCell);
        return i >= 0 && j >= 0 && i < nu && j < nv;
    }
    int OpenCells() const
    {
        int n = 0;
        for (uint8_t s : state)
            n += s != kSolid;
        return n;
    }
};

inline void InitPanel(Record& r, const Frame& f, const Material* m, uint32_t seed)
{
    r = Record();
    r.shape = Shape::Panel;
    r.mat = m;
    r.seed = seed;
    r.f = f;
    float eu = f.hi[f.u] - f.lo[f.u], ev = f.hi[f.v] - f.lo[f.v];
    r.nu = std::max(1, (int)std::ceil(eu / kCell));
    r.nv = std::max(1, (int)std::ceil(ev / kCell));
    // centred on the panel, so the edge squares are even on both sides
    r.u0 = f.lo[f.u] - (r.nu * kCell - eu) * 0.5f;
    r.v0 = f.lo[f.v] - (r.nv * kCell - ev) * 0.5f;
    r.energy.assign((size_t)r.nu * r.nv, 0.f);
    r.hitJ.assign((size_t)r.nu * r.nv, 0.f);
    r.state.assign((size_t)r.nu * r.nv, kSolid);
}

// The model's material on the grid: every triangle that faces the panel's front or back (a board's edges cover nothing
// seen face on) marks the samples inside it. Call once per shape after InitPanel (meshes in root space).
// Example: a barricade of five boards with 4 cm gaps between them: the samples in the gaps stay clear.
inline void AddWood(Record& r, const Mesh& m)
{
    if (r.shape != Shape::Panel || r.state.empty())
        return;
    if (r.wood.empty())
        r.wood.assign(r.state.size(), 0);
    const int U = r.f.u, V = r.f.v, K = r.f.k, NU = r.nu * kSub, NV = r.nv * kSub;
    const float step = kCell / kSub;
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        const float *A = m.v[m.idx[t]].p, *B = m.v[m.idx[t + 1]].p, *C = m.v[m.idx[t + 2]].p;
        float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (nl < 1e-6f || std::fabs(n[K]) < 0.3f * nl)
            continue;
        float au = A[U], av = A[V], bu = B[U], bv = B[V], cu = C[U], cv = C[V];
        float d = (bu - au) * (cv - av) - (cu - au) * (bv - av);
        if (std::fabs(d) < 1e-6f)
            continue;
        int s0 = std::max(0, (int)std::floor((std::min({au, bu, cu}) - r.u0) / step - 0.5f));
        int s1 = std::min(NU - 1, (int)std::ceil((std::max({au, bu, cu}) - r.u0) / step - 0.5f));
        int t0 = std::max(0, (int)std::floor((std::min({av, bv, cv}) - r.v0) / step - 0.5f));
        int t1 = std::min(NV - 1, (int)std::ceil((std::max({av, bv, cv}) - r.v0) / step - 0.5f));
        const float eps = 1e-4f;
        for (int sv = t0; sv <= t1; ++sv)
            for (int su = s0; su <= s1; ++su)
            {
                float pu = r.u0 + (su + 0.5f) * step, pv = r.v0 + (sv + 0.5f) * step;
                float w1 = ((pu - au) * (cv - av) - (cu - au) * (pv - av)) / d;
                float w2 = ((bu - au) * (pv - av) - (pu - au) * (bv - av)) / d;
                if (w1 >= -eps && w2 >= -eps && w1 + w2 <= 1 + eps)
                    r.wood[r.Index(su / kSub, sv / kSub)] |= (uint16_t)(1u << ((su % kSub) + kSub * (sv % kSub)));
            }
    }
}

// Q36: a chain-link fence: the squares of its frame (posts, rails: `frame`'s triangles), and every square's depth.
inline void AddFrame(Record& r, const Mesh& m, bool frame)
{
    if (r.shape != Shape::Panel || r.state.empty())
        return;
    if (r.frame.empty())
        r.frame.assign(r.state.size(), 0), r.kLo.assign(r.state.size(), 1e30f), r.kHi.assign(r.state.size(), -1e30f);
    const int U = r.f.u, V = r.f.v, K = r.f.k;
    if (frame)
    {
        Record t = r;
        t.wood.clear();
        AddWood(t, m);
        for (size_t c = 0; c < t.wood.size(); ++c)
            r.frame[c] |= t.wood[c] != 0;
    }
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        const float *P[3] = {m.v[m.idx[t]].p, m.v[m.idx[t + 1]].p, m.v[m.idx[t + 2]].p};
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k)
            lo[k] = std::min({P[0][k], P[1][k], P[2][k]}), hi[k] = std::max({P[0][k], P[1][k], P[2][k]});
        const int i0 = std::max(0, (int)std::floor((lo[U] - r.u0) / kCell)), i1 = std::min(r.nu - 1, (int)std::floor((hi[U] - r.u0) / kCell));
        const int j0 = std::max(0, (int)std::floor((lo[V] - r.v0) / kCell)), j1 = std::min(r.nv - 1, (int)std::floor((hi[V] - r.v0) / kCell));
        // its depth over the square: its plane's at the square's middle, within the triangle's own range
        const float a[3] = {P[1][0] - P[0][0], P[1][1] - P[0][1], P[1][2] - P[0][2]}, b[3] = {P[2][0] - P[0][0], P[2][1] - P[0][1], P[2][2] - P[0][2]};
        const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const bool flat = std::fabs(n[K]) > 1e-3f;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
            {
                float d0 = lo[K], d1 = hi[K];
                if (flat && hi[K] - lo[K] > kCell)
                {
                    const float du = r.u0 + (i + 0.5f) * kCell - P[0][U], dv = r.v0 + (j + 0.5f) * kCell - P[0][V];
                    d0 = d1 = std::max(lo[K], std::min(hi[K], P[0][K] - (n[U] * du + n[V] * dv) / n[K]));
                }
                float &kl = r.kLo[(size_t)r.Index(i, j)], &kh = r.kHi[(size_t)r.Index(i, j)];
                kl = std::min(kl, d0), kh = std::max(kh, d1);
            }
    }
}

// After the last AddWood: the samples in gaps up to kLinkGap samples wide with wood on both sides (across or up) join
// that wood. A model's boards often leave a few cm between them, held by nails we can't see. Example: two boards
// with a 5 cm gap (2 samples): the gap's samples link them; a 30 cm gap between a barricade's legs doesn't.
constexpr int kLinkGap = 3;
inline void FinishWood(Record& r)
{
    if (r.wood.empty())
        return;
    const int NU = r.nu * kSub, NV = r.nv * kSub;
    auto woodAt = [&](int su, int sv) {
        return su >= 0 && sv >= 0 && su < NU && sv < NV &&
               (r.wood[r.Index(su / kSub, sv / kSub)] >> ((su % kSub) + kSub * (sv % kSub)) & 1);
    };
    r.link.assign(r.state.size(), 0);
    for (int sv = 0; sv < NV; ++sv)
        for (int su = 0; su < NU; ++su)
        {
            if (woodAt(su, sv))
                continue;
            bool l = false, rr = false, d = false, u = false;
            for (int k = 1; k <= kLinkGap; ++k)
            {
                l = l || woodAt(su - k, sv), rr = rr || woodAt(su + k, sv);
                d = d || woodAt(su, sv - k), u = u || woodAt(su, sv + k);
            }
            if ((l && rr) || (d && u))
                r.link[r.Index(su / kSub, sv / kSub)] |= (uint16_t)(1u << ((su % kSub) + kSub * (sv % kSub)));
        }
}

inline uint16_t WoodBits(const Record& r, int c) { return r.wood.empty() ? (uint16_t)0xFFFF : r.wood[c]; }
inline int Bits(uint16_t b)
{
    int n = 0;
    for (; b; b &= (uint16_t)(b - 1))
        ++n;
    return n;
}

inline void InitLump(Record& r, const Frame& f, const Material* m, uint32_t seed)
{
    r = Record();
    r.shape = Shape::Lump;
    r.mat = m;
    r.seed = seed;
    r.f = f;
}

// Energy into a square; past its strength it opens and the rest goes to its four neighbours, half each, and on from any
// of those that open (DESIGN.md 3, rules 4 and 5). Returns how many squares opened.
// How much of a square's strength is left at a point (1 whole, 0 open; 1 off the grid).
inline float SquareLeft(const Record& r, float u, float v)
{
    int i, j;
    if (!r.mat || !r.CellAt(u, v, i, j))
        return 1.f;
    int k = r.Index(i, j);
    if (r.state[k] != kSolid)
        return 0.f;
    return std::fmax(0.f, 1.f - r.energy[k] / r.CellJ());
}

inline int Deposit(Record& r, int i, int j, float joules)
{
    if (!r.mat || i < 0 || j < 0 || i >= r.nu || j >= r.nv)
        return 0;
    const float strength = r.CellJ();
    int opened = 0;
    std::deque<std::pair<int, float>> q;  // (cell, energy arriving)
    q.push_back({r.Index(i, j), joules});
    int guard = 0;
    while (!q.empty() && guard++ < 100000)
    {
        int c = q.front().first;
        float e = q.front().second;
        q.pop_front();
        if (r.state[c] != kSolid)
            continue;
        r.energy[c] += e;
        if (c < (int)r.hitJ.size())
            r.hitJ[c] += e;
        if (r.energy[c] < strength)
            continue;
        float over = r.energy[c] - strength;
        r.state[c] = kOpen;
        ++opened;
        if (over <= 0)
            continue;
        int ci = c % r.nu, cj = c / r.nu;
        const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; ++k)
        {
            int ni = ci + di[k], nj = cj + dj[k];
            if (ni >= 0 && nj >= 0 && ni < r.nu && nj < r.nv && r.state[r.Index(ni, nj)] == kSolid)
                q.push_back({r.Index(ni, nj), over * 0.5f});
        }
    }
    if (opened)
        ++r.version;
    return opened;
}

// Q4 (the creator, 17 Dec: "yes great idea. like a blast radius"): squares just outside a new opening take part of their
// strength as damage, falling off with distance from the hole's edge, so later rounds or swings widen it sooner. A
// square at the edge loses kWeakEdge of its strength (thin wood: 1,350 of 2,250 J, so two 5.56 rounds there open it,
// not four); weakening alone never opens a square (it stops at kWeakFloor of the strength).
constexpr float kWeakEdge = 0.6f, kWeakFloor = 0.9f;

// One square takes frac of its strength as damage (solid squares only).
inline void WeakenCell(Record& r, int c, float frac)
{
    if (!r.mat || frac <= 0 || r.state[c] != kSolid)
        return;
    const float cap = kWeakFloor * r.CellJ();
    r.energy[c] = std::fmax(r.energy[c], std::fmin(r.energy[c] + frac * r.CellJ(), cap));
}

// The ring around squares just opened (cells: their indices): every solid square within ringCells of one (centre to
// centre, in squares) takes kWeakEdge at the edge (1 square away), falling to nothing at ringCells + 1.
inline void WeakenRing(Record& r, const std::vector<int>& cells, float ringCells)
{
    if (!r.mat || cells.empty() || ringCells <= 0)
        return;
    const int n = (int)std::ceil(ringCells) + 1;
    std::vector<float> best(r.state.size(), 1e30f);
    for (int c : cells)
    {
        const int ci = c % r.nu, cj = c / r.nu;
        for (int j = std::max(0, cj - n); j <= std::min(r.nv - 1, cj + n); ++j)
            for (int i = std::max(0, ci - n); i <= std::min(r.nu - 1, ci + n); ++i)
            {
                const int k = r.Index(i, j);
                if (r.state[k] != kSolid)
                    continue;
                const float d = std::sqrt((float)((i - ci) * (i - ci) + (j - cj) * (j - cj)));
                best[k] = std::fmin(best[k], d);
            }
    }
    for (size_t k = 0; k < best.size(); ++k)
        if (best[k] <= ringCells + 1.f)
            WeakenCell(r, (int)k, kWeakEdge * (1.f - (best[k] - 1.f) / ringCells));
}

struct PanelHit
{
    bool through = false;
    float taken = 0;        // the energy the wall took
    float holeR = 0;        // the round hole left (0: none)
    int opened = 0;         // squares opened
    bool offGrid = false;
};

// One round on a panel at (u, v) in its own plane (DESIGN.md 3, rules 1-5).
// passed: -1 our own pass rule (class against the material); 0 or 1 the ballistics mod's answer (integration.md 2).
inline PanelHit HitPanel(Record& r, float u, float v, const Round& rd, int passed = -1)
{
    PanelHit h;
    if (!r.mat)
        return h;
    for (int p = 0; p < std::max(1, rd.pellets); ++p)
    {
        bool through = passed >= 0 ? passed != 0 : rd.cls >= r.mat->holeClass;
        float taken = through ? rd.energy * (1.f - kThroughKept) : rd.energy;
        h.through |= through;
        h.taken += taken;
        if (through)
        {
            h.holeR = HoleRadius(rd);
            r.holes.push_back({u, v, h.holeR});
            ++r.version;
        }
        int i, j;
        if (!r.CellAt(u, v, i, j))
        {
            h.offGrid = true;
            continue;
        }
        h.opened += Deposit(r, i, j, taken);
    }
    return h;
}

// Round holes inside open squares are dropped (the square's opening covers them): keeps the cut small.
// At most this many round holes per object: beyond it, the oldest holes' squares open (a riddled panel turns to
// splinters), which keeps the cut small.
// nv-visuals patch 4: 300 (was 96). Past the cap the oldest round holes become whole 10 cm squares, which a minigun
// burst reached in seconds: several squares opened at once ("big chunks out of nowhere").
// nv-visuals patch 7 (18 Dec): 150. Patch 6's 60 was set for the strip limit; with patch 7's edge-walking strips the
// barricade's worst cut is ~40,000 strip triangles at 150 holes (was ~60,000 at 60), so more round holes stay visible.
// nv-visuals patch 16 (19 Dec, the creator: "I don't want to ever see a bullet hole be sort of consumed by a mesh"): no
// cap in play. A cut shape that grows past the game's 16-bit limits is drawn as several shapes (tiles.h), so round
// holes are never merged into squares; this is a far safety net only (a 3,000-round minigun magazine into one face).
const size_t kMaxRoundHoles = 20000;

// nv-visuals patch 5: the cap as a parameter (game_damage.h lowers it for strip shapes whose cut grew too big)
// nv-visuals patch 7: past the cap the 10 cm square holding the MOST round holes opens first (ties: the one holding
// the oldest hole), and every round hole in it goes. Patch 6 opened the oldest hole's square, so past the cap the
// squares opened in the order the creator had fired: "tracing the small holes I made from start to finish" (18 Dec).
inline void PruneHolesTo(Record& r, size_t cap)
{
    while (r.holes.size() > cap)
    {
        int bestCell = -1, bestCount = 0;
        std::vector<int> cellOf(r.holes.size(), -1);
        std::vector<int> count(r.state.size(), 0);
        for (size_t k = 0; k < r.holes.size(); ++k)
        {
            int i, j;
            if (r.CellAt(r.holes[k].u, r.holes[k].v, i, j) && r.state[r.Index(i, j)] == kSolid)
                cellOf[k] = r.Index(i, j), ++count[cellOf[k]];
        }
        for (size_t k = 0; k < r.holes.size(); ++k)  // oldest first, so a tie keeps the square of the older hole
            if (cellOf[k] >= 0 && count[cellOf[k]] > bestCount)
                bestCount = count[cellOf[k]], bestCell = cellOf[k];
        if (bestCell < 0)
        {
            // no hole on a solid square (off the grid or already in an opening): drop the oldest, as before
            r.holes.erase(r.holes.begin());
            continue;
        }
        r.state[bestCell] = kOpen;
        std::vector<RoundHole> rest;
        rest.reserve(r.holes.size());
        for (size_t k = 0; k < r.holes.size(); ++k)
            if (cellOf[k] != bestCell)
                rest.push_back(r.holes[k]);
        r.holes.swap(rest);
    }
    std::vector<RoundHole> keep;
    for (const RoundHole& h : r.holes)
    {
        int i, j;
        bool inOpen = r.CellAt(h.u, h.v, i, j) && r.state[r.Index(i, j)] != kSolid;
        if (inOpen)
        {
            // only if the whole circle is inside the square
            float cu0 = r.u0 + i * kCell, cv0 = r.v0 + j * kCell;
            if (h.u - h.r >= cu0 && h.u + h.r <= cu0 + kCell && h.v - h.r >= cv0 && h.v + h.r <= cv0 + kCell)
                continue;
        }
        keep.push_back(h);
    }
    r.holes.swap(keep);
}
inline void PruneHoles(Record& r) { PruneHolesTo(r, kMaxRoundHoles); }

// The open squares as few rectangles as a greedy merge finds (rows, then equal rows stacked). Squares marked in skip
// are left out (they have a ragged shape of their own).
inline std::vector<Outline> OpenRects(const Record& r, const std::vector<uint8_t>* skip = nullptr)
{
    std::vector<Outline> out;
    std::vector<uint8_t> used = skip ? *skip : std::vector<uint8_t>(r.state.size(), 0);
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
        {
            int c = r.Index(i, j);
            if (r.state[c] == kSolid || used[c])
                continue;
            int w = 1;
            while (i + w < r.nu && r.state[r.Index(i + w, j)] != kSolid && !used[r.Index(i + w, j)])
                ++w;
            int h = 1;
            for (;;)
            {
                if (j + h >= r.nv)
                    break;
                bool row = true;
                for (int k = 0; k < w && row; ++k)
                    row = r.state[r.Index(i + k, j + h)] != kSolid && !used[r.Index(i + k, j + h)];
                if (!row)
                    break;
                ++h;
            }
            for (int b = 0; b < h; ++b)
                for (int a = 0; a < w; ++a)
                    used[r.Index(i + a, j + b)] = 1;
            // a hair bigger, so neighbouring rectangles leave no sliver between them
            const float e = 0.01f;
            out.push_back(Rect(r.u0 + i * kCell - e, r.v0 + j * kCell - e, r.u0 + (i + w) * kCell + e,
                               r.v0 + (j + h) * kCell + e));
        }
    return out;
}

// Ragged edges (the creator, 13 Dec, after the first play test: big openings were "just a square ... too artificial";
// of the three ways offered they picked ragged squares). The open squares stay the damage record; only the cut shape
// changes: each open square beside solid wood is also cut as one irregular convex shape a little bigger than the
// square, its corners pushed out at random and each side that faces wood bulging 1.5-4.5 cm into it. Neighbouring
// squares bulge differently, so an opening's border is a row of uneven bumps, not a straight grid line.
// Every shape comes from the object's seed and the square, so the edge is the same at every rebuild and after a load.
// (A first try with 16 triangular teeth per square made 6,000 shapes on a well-shot barricade: 117 ms rebuilds.)
// Example: one open 10 cm square in a plank wall becomes an uneven hole about 12-18 cm across.
const float kBulgeMin = 0.15f, kBulgeMax = 0.45f;  // how far a side bulges into the wood, in squares
const float kCornerOut = 0.12f;                     // corners pushed out by up to this, in squares

inline uint32_t RaggedSeed(const Record& r, int c)
{
    uint32_t h = r.seed ^ (uint32_t)(c * 0x9E3779B1u);
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
    return h ? h : 1;
}

// The convex hull of points, counter-clockwise (Andrew's monotone chain).
inline Outline Hull(std::vector<std::pair<float, float>> p)
{
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    Outline o;
    if (p.size() < 3)
        return o;
    std::vector<std::pair<float, float>> h(2 * p.size());
    auto cross = [](const std::pair<float, float>& o_, const std::pair<float, float>& a, const std::pair<float, float>& b) {
        return (a.first - o_.first) * (b.second - o_.second) - (a.second - o_.second) * (b.first - o_.first);
    };
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i)
    {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0)
            --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i)
    {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0)
            --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    for (const auto& q : h)
        o.u.push_back(q.first), o.v.push_back(q.second);
    return o;
}

inline bool SolidAt(const Record& r, int i, int j)
{
    return i >= 0 && j >= 0 && i < r.nu && j < r.nv && r.state[r.Index(i, j)] == kSolid;
}

// The ragged shape of open square (i, j), or an empty outline if no side faces solid wood (the rectangles cover it).
inline Outline RaggedSquare(const Record& r, int i, int j)
{
    const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
    bool any = false;
    for (int s = 0; s < 4; ++s)
        any = any || SolidAt(r, i + di[s], j + dj[s]);
    if (!any)
        return Outline();
    Rng g(RaggedSeed(r, r.Index(i, j)));
    float cu = r.u0 + (i + 0.5f) * kCell, cv = r.v0 + (j + 0.5f) * kCell, h = kCell * 0.5f;
    std::vector<std::pair<float, float>> pts;
    for (int ca = -1; ca <= 1; ca += 2)
        for (int cb = -1; cb <= 1; cb += 2)
            pts.push_back({cu + ca * (h + 0.01f + g.F() * kCornerOut * kCell), cv + cb * (h + 0.01f + g.F() * kCornerOut * kCell)});  // a hair out at least: neighbours overlap
    for (int s = 0; s < 4; ++s)
    {
        float t = 0.25f + g.F() * 0.5f;  // one bulge point along the side (two made 4x the plain triangles, 13 Dec)
        float d = kBulgeMin + g.F() * (kBulgeMax - kBulgeMin);
        if (!SolidAt(r, i + di[s], j + dj[s]))
            continue;
        float nu = (float)di[s], nv = (float)dj[s], tu = -nv, tv = nu;
        float eu = cu + nu * h, ev = cv + nv * h;
        pts.push_back({eu + tu * (t - 0.5f) * kCell + nu * d * kCell, ev + tv * (t - 0.5f) * kCell + nv * d * kCell});
    }
    return Hull(pts);
}

inline std::vector<Outline> RaggedShapes(const Record& r)
{
    std::vector<Outline> out;
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
            if (r.state[r.Index(i, j)] != kSolid)
            {
                Outline o = RaggedSquare(r, i, j);
                if (o.N() >= 3)
                    out.push_back(o);
            }
    return out;
}

// Is (u, v), in a solid square, inside the ragged shape of an open neighbour? (Rounds and rays pass where the wood
// looks open.)
inline bool InRagged(const Record& r, float u, float v)
{
    int i, j;
    if (!r.CellAt(u, v, i, j))
        return false;
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
        {
            int ni = i + a, nj = j + b;
            if ((a || b) && ni >= 0 && nj >= 0 && ni < r.nu && nj < r.nv && r.state[r.Index(ni, nj)] != kSolid)
            {
                Outline o = RaggedSquare(r, ni, nj);
                if (o.N() >= 3 && o.Contains(u, v))
                    return true;
            }
        }
    return false;
}

// The record's square grid, for CutPanel.
inline Grid PanelGrid(const Record& r)
{
    Grid g;
    g.u = r.f.u, g.v = r.f.v, g.u0 = r.u0, g.v0 = r.v0, g.cell = kCell;
    return g;
}

// nv-visuals patch 16: the sides of a round hole's outline. Rifle and pistol holes (radius up to 2.5 units, 3.6 cm) are
// hexagons, bigger ones octagons: a hexagon is a quarter fewer triangles and wall quads, and at 2-4 cm it looks the same.
inline int HoleSides(float r) { return r <= 2.5f ? 6 : 8; }

inline std::vector<Outline> WithRoundHoles(const Record& r, std::vector<Outline> o)
{
    Rng g(r.seed);
    for (const RoundHole& h : r.holes)
        o.push_back(Ngon(h.u, h.v, h.r, HoleSides(h.r), g.F()));
    return o;
}

inline std::vector<Outline> PanelOutlines(const Record& r, bool ragged = true)
{
    if (!ragged)
        return WithRoundHoles(r, OpenRects(r));
    // squares beside solid wood: their ragged shape (it covers the square); the rest: merged rectangles
    std::vector<uint8_t> edge(r.state.size(), 0);
    std::vector<Outline> o;
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
            if (r.state[r.Index(i, j)] != kSolid)
            {
                Outline g = RaggedSquare(r, i, j);
                if (g.N() >= 3)
                    o.push_back(g), edge[r.Index(i, j)] = 1;
            }
    std::vector<Outline> rects = OpenRects(r, &edge);
    o.insert(o.end(), rects.begin(), rects.end());
    return WithRoundHoles(r, o);
}

// Collapse (DESIGN.md 4; D11, D18): what holds each part up, sample by sample (2.5 cm), through the wood that is
// really left: the model's material (AddWood) minus everything the cut takes out (open squares' ragged shapes and the
// round holes). The anchors are the wood in the lowest row of squares (lowest along "up": world up in the panel's
// plane). A panel lying flat (up along its thin axis) never falls.
//   - Wood not joined to the anchors falls: squares with no held wood become pieces (kFallen), grouped as they join.
//   - A square whose held wood is under kSplinterHeld of its material breaks off (kOpen): the splinters a minigun leaves
//     hanging go with it (the creator, 18 Dec: "those look bad and don't make sense to keep").
//   - D18: a row of squares whose held wood is under kRowHeld of its material, with more than two squares' worth of held
//     wood above it, gives way: its held squares break and everything above falls. Example: a barricade's middle board
//     shot to splinters across 80% of its width: the boards above fall.
// Returns the squares that fell, by piece, and marks them kFallen.
constexpr float kSplinterHeld = 0.25f, kRowHeld = 0.3f;

// nv-visuals patch 10 (18 Dec; the creator: cutting a barricade down with the minigun "takes quite a bit of essentially
// sculpting a wall"). A level minigun sweep across a 2.9 m barricade's middle took 230-330 rounds to drop the top
// (host sweep: 5mm, 211 J into the wall a round, about one round per square across the band; each square opens at
// 2,250 J, so rounds almost never opened squares, only the hole cap did). For support only (what is drawn is the same):
//   - kSplinter: the wood around a round hole, out to this times its radius, carries nothing (splintered): a 5mm hole's
//     2 cm becomes 6 cm. [Rules] fSplinter (0 or 1: off).
//   - kDamageCarries: a square's held wood carries less as it takes damage, nothing at this share of its strength
//     (one 5mm round: 31% less; two 5.56 rounds: nothing).
//   - kBandHeld: a band of three rows holding under this share of its wood gives way at its middle row when that row
//     holds under kBandRowHeld: a sweep spreads over several rows, and no single row reached kRowHeld.
// Host sweep, rounds to drop the top (steady / medium / wide spread): 227-330 -> 65 / 100 / 144.
inline float& SupportSplinter()
{
    static float m = 3.f;
    return m;
}
constexpr float kDamageCarries = 0.3f, kBandHeld = 0.5f, kBandRowHeld = 0.6f;
constexpr float kSplinterMaxExtra = 2.f * kMinHoleRadius;  // units (about 4 cm): a 4 cm bullet hole's band, as patch 10

// How much of a square's held wood still carries: hits' damage only (hitJ). The Q4 weakening around a new opening
// (a frag's 60 cm ring, a hole's edge) makes later hits open it sooner but doesn't take its support away: counted, a
// frag 1 m from a barricade dropped the whole top (lab 18 Dec, D14 says a hole about 1 m across).
inline float CarriesFor(const Record& r, size_t c)
{
    if (!r.mat || c >= r.hitJ.size())
        return 1.f;
    return std::fmax(0.f, 1.f - r.hitJ[c] / (kDamageCarries * r.CellJ()));
}

// The wood left in each solid square, and the gap links not cut: bits per square (kSub x kSub samples).
inline void WoodLeft(const Record& r, const std::vector<Outline>& outs, std::vector<uint16_t>& left, std::vector<uint16_t>& link)
{
    left.assign(r.state.size(), 0);
    link.assign(r.state.size(), 0);
    for (size_t c = 0; c < r.state.size(); ++c)
        if (r.state[c] == kSolid)
            left[c] = WoodBits(r, (int)c), link[c] = r.link.empty() ? 0 : r.link[c];
    const float step = kCell / kSub;
    const int NU = r.nu * kSub, NV = r.nv * kSub;
    for (const Outline& o : outs)
    {
        if (o.N() < 3)
            continue;
        float lu = 1e30f, hu = -1e30f, lv = 1e30f, hv = -1e30f;
        for (int k = 0; k < (int)o.N(); ++k)
            lu = std::min(lu, o.u[k]), hu = std::max(hu, o.u[k]), lv = std::min(lv, o.v[k]), hv = std::max(hv, o.v[k]);
        int s0 = std::max(0, (int)std::ceil((lu - r.u0) / step - 0.5f)), s1 = std::min(NU - 1, (int)std::floor((hu - r.u0) / step - 0.5f));
        int t0 = std::max(0, (int)std::ceil((lv - r.v0) / step - 0.5f)), t1 = std::min(NV - 1, (int)std::floor((hv - r.v0) / step - 0.5f));
        for (int sv = t0; sv <= t1; ++sv)
            for (int su = s0; su <= s1; ++su)
            {
                int c = r.Index(su / kSub, sv / kSub);
                uint16_t bit = (uint16_t)(1u << ((su % kSub) + kSub * (sv % kSub)));
                if (!((left[c] | link[c]) & bit))
                    continue;
                if (o.Contains(r.u0 + (su + 0.5f) * step, r.v0 + (sv + 0.5f) * step))
                    left[c] &= (uint16_t)~bit, link[c] &= (uint16_t)~bit;
            }
    }
}

// Each square's height along up (its centre), and the lowest square with wood.
inline float SquareHeights(const Record& r, std::vector<float>& hgt)
{
    float lowest = 1e30f;
    hgt.resize(r.state.size());
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
        {
            float cu = r.u0 + (i + 0.5f) * kCell, cv = r.v0 + (j + 0.5f) * kCell;
            int c = r.Index(i, j);
            hgt[c] = cu * r.upU + cv * r.upV;
            if (WoodBits(r, c))
                lowest = std::min(lowest, hgt[c]);
        }
    return lowest;
}

// The held wood: a flood over the samples (wood left, or an uncut gap link) from the anchors' wood.
inline std::vector<uint16_t> HeldWood(const Record& r, const std::vector<uint16_t>& left, const std::vector<uint16_t>& link,
                                      const std::vector<float>& hgt, float lowest)
{
    const int NU = r.nu * kSub, NV = r.nv * kSub;
    std::vector<uint8_t> held((size_t)NU * NV, 0);
    auto on = [&](int su, int sv) {
        int c = r.Index(su / kSub, sv / kSub);
        return ((left[c] | link[c]) >> ((su % kSub) + kSub * (sv % kSub))) & 1;
    };
    std::deque<int> q;
    // nv-visuals patch 13: an edge-held panel is held from the edges of the model's material: a sample next to one the
    // model never covered (or past the grid), not one shot away
    auto material = [&](int su, int sv) {
        if (su < 0 || sv < 0 || su >= NU || sv >= NV)
            return false;
        int c = r.Index(su / kSub, sv / kSub);
        return (((WoodBits(r, c) | (r.link.empty() ? 0 : r.link[c])) >> ((su % kSub) + kSub * (sv % kSub))) & 1) != 0;
    };
    for (int sv = 0; sv < NV; ++sv)
        for (int su = 0; su < NU; ++su)
        {
            if (!on(su, sv))
                continue;
            if (!r.frame.empty() && !r.edgeHeld && !r.frame[r.Index(su / kSub, sv / kSub)])
                continue;  // Q36: chain-link stands on its posts, not on its mesh
            const bool anchor = r.edgeHeld ? !material(su + 1, sv) || !material(su - 1, sv) || !material(su, sv + 1) || !material(su, sv - 1)
                                           : hgt[r.Index(su / kSub, sv / kSub)] <= lowest + kCell * 0.75f;
            if (anchor)
                held[(size_t)sv * NU + su] = 1, q.push_back(sv * NU + su);
        }
    const int du[4] = {1, -1, 0, 0}, dv[4] = {0, 0, 1, -1};
    while (!q.empty())
    {
        int x = q.front();
        q.pop_front();
        int su = x % NU, sv = x / NU;
        for (int k = 0; k < 4; ++k)
        {
            int nu = su + du[k], nv = sv + dv[k];
            if (nu < 0 || nv < 0 || nu >= NU || nv >= NV || held[(size_t)nv * NU + nu] || !on(nu, nv))
                continue;
            held[(size_t)nv * NU + nu] = 1;
            q.push_back(nv * NU + nu);
        }
    }
    std::vector<uint16_t> out(r.state.size(), 0);
    for (int sv = 0; sv < NV; ++sv)
        for (int su = 0; su < NU; ++su)
            if (held[(size_t)sv * NU + su])
                out[r.Index(su / kSub, sv / kSub)] |= (uint16_t)(1u << ((su % kSub) + kSub * (sv % kSub)));
    for (size_t c = 0; c < out.size(); ++c)
        out[c] &= left[c];  // only wood counts as held wood
    return out;
}

inline std::vector<std::vector<int>> Collapse(Record& r, bool ragged = true, float minUp = 0.5f)
{
    std::vector<std::vector<int>> pieces;
    if (r.shape != Shape::Panel || (!r.edgeHeld && std::sqrt(r.upU * r.upU + r.upV * r.upV) < minUp))
        return pieces;
    std::vector<float> hgt;
    const float lowest = SquareHeights(r, hgt);
    if (lowest > 1e29f)
        return pieces;
    std::vector<uint16_t> left, link, held;
    bool changed = false;
    for (int pass = 0; pass < 4; ++pass)
    {
        {
            // patch 10: the splintered wood around round holes is out for support (radii scaled, then put back)
            const float sp = std::fmax(1.f, SupportSplinter());
            // the splintered band is a bullet hole's: at most kSplinterMaxExtra past the hole (a sledgehammer's or a
            // blast's round hole, 30 cm and more, times 3 knocked out a 90 cm patch: lab 18 Dec, 33 squares fell off
            // a barricade's end after one swing that opened 9)
            std::vector<float> was(r.holes.size());
            for (size_t i = 0; i < r.holes.size(); ++i)
                was[i] = r.holes[i].r, r.holes[i].r += std::fmin((sp - 1.f) * was[i], kSplinterMaxExtra) / std::fmax(0.5f, r.tough);
            WoodLeft(r, PanelOutlines(r, ragged), left, link);
            for (size_t i = 0; i < r.holes.size(); ++i)
                r.holes[i].r = was[i];
        }
        held = HeldWood(r, left, link, hgt, lowest);
        if (pass == 3)
            break;
        // D18: rows by height (one square apart), bottom up (the anchors' row too: a base shot to one square gives way)
        int rows = 0;
        std::vector<int> row(r.state.size());
        for (size_t c = 0; c < r.state.size(); ++c)
            row[c] = std::max(0, (int)std::floor((hgt[c] - lowest) / kCell + 0.25f)), rows = std::max(rows, row[c] + 1);
        std::vector<int> mat(rows, 0);
        std::vector<float> hold(rows, 0.f);
        for (size_t c = 0; c < r.state.size(); ++c)
            if (r.state[c] != kFallen)
            {
                // patch 10: damaged wood carries less (kDamageCarries)
                const float carries = CarriesFor(r, c);
                mat[row[c]] += Bits(WoodBits(r, (int)c)), hold[row[c]] += Bits(held[c]) * carries;
            }
        float above = 0;
        int give = -1;
        // nv-visuals patch 13: no rows give way under an edge-held panel's weight (it hangs from all its edges)
        for (int b = r.edgeHeld || !r.frame.empty() ? -1 : rows - 1;  // (nor under a chain-link fence's: its posts carry it)
              b >= 0; --b)
        {
            // patch 10: or the band of three rows around it (the rows past the ends count as the row itself)
            const int bm = mat[b] + (b > 0 ? mat[b - 1] : mat[b]) + (b + 1 < rows ? mat[b + 1] : mat[b]);
            const float bh = hold[b] + (b > 0 ? hold[b - 1] : hold[b]) + (b + 1 < rows ? hold[b + 1] : hold[b]);
            if (mat[b] >= kSub * kSub && above > 2 * kSub * kSub &&
                (hold[b] < kRowHeld * mat[b] || (bh < kBandHeld * bm && hold[b] < kBandRowHeld * mat[b])))
                give = b;  // keep going down: the lowest row that gives way
            above += hold[b];
        }
        bool opened = false;
        if (give >= 0)
            for (size_t c = 0; c < r.state.size(); ++c)
                if (row[c] == give && r.state[c] == kSolid && held[c])
                    r.state[c] = kOpen, opened = true;
        // splinters: a square held by a sliver of its wood breaks off
        if (!opened)
            for (size_t c = 0; c < r.state.size(); ++c)
            {
                int h = Bits(held[c]);
                if (r.state[c] == kSolid && h > 0 && h < kSplinterHeld * Bits(WoodBits(r, (int)c)) && Bits(left[c]) > h)
                    r.state[c] = kOpen, opened = true;
            }
        if (!opened)
            break;
        changed = true;
    }
    // the rest of the wood falls, grouped into joined pieces: solid squares with wood left and none of it held. Empty
    // squares (air between and around a model's boards, or wood all shot away) go with the piece they touch unless they
    // touch held wood: left standing they would keep the edge slivers of the fallen boards and, once the model's own
    // collision is out, standing boxes in thin air (lab 18 Dec: a fallen top pinned upright by them)
    const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
    auto falls = [&](size_t c) { return r.state[c] == kSolid && left[c] && !held[c]; };
    auto empty = [&](size_t c) {
        if (r.state[c] != kSolid || left[c])
            return false;
        int ci = (int)c % r.nu, cj = (int)c / r.nu;
        for (int k = 0; k < 4; ++k)
        {
            int ni = ci + di[k], nj = cj + dj[k];
            if (ni >= 0 && nj >= 0 && ni < r.nu && nj < r.nv && held[r.Index(ni, nj)])
                return false;
        }
        return true;
    };
    std::vector<uint8_t> seen(r.state.size(), 0);
    std::deque<int> q;
    for (size_t c = 0; c < r.state.size(); ++c)
    {
        if (!falls(c) || seen[c])
            continue;
        std::vector<int> piece;
        q.push_back((int)c);
        seen[c] = 1;
        while (!q.empty())
        {
            int x = q.front();
            q.pop_front();
            piece.push_back(x);
            int ci = x % r.nu, cj = x / r.nu;
            for (int k = 0; k < 4; ++k)
            {
                int ni = ci + di[k], nj = cj + dj[k];
                if (ni < 0 || nj < 0 || ni >= r.nu || nj >= r.nv)
                    continue;
                int n = r.Index(ni, nj);
                if (!seen[n] && (falls(n) || empty(n)))
                    seen[n] = 1, q.push_back(n);
            }
        }
        for (int x : piece)
            r.state[x] = kFallen;
        pieces.push_back(std::move(piece));
    }
    // patch 10: frail squares (held wood carrying under half the square's material)
    r.frail.assign(r.state.size(), 0);
    for (size_t c = 0; c < r.state.size(); ++c)
        if (r.state[c] == kSolid && WoodBits(r, (int)c))
        {
            const float carries = CarriesFor(r, c);
            r.frail[c] = Bits(held[c]) * carries < 0.5f * Bits(WoodBits(r, (int)c));
        }
    if (!pieces.empty() || changed)
        ++r.version;
    return pieces;
}

// The largest opening, in squares across (its bounding box's longer side), for the collision rule (D13: 25 cm).
inline int LargestOpening(const Record& r)
{
    std::vector<uint8_t> seen(r.state.size(), 0);
    int best = 0;
    const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
    for (size_t c = 0; c < r.state.size(); ++c)
    {
        if (r.state[c] == kSolid || seen[c])
            continue;
        int i0 = r.nu, i1 = -1, j0 = r.nv, j1 = -1;
        std::deque<int> q{(int)c};
        seen[c] = 1;
        while (!q.empty())
        {
            int x = q.front();
            q.pop_front();
            int ci = x % r.nu, cj = x / r.nu;
            i0 = std::min(i0, ci), i1 = std::max(i1, ci), j0 = std::min(j0, cj), j1 = std::max(j1, cj);
            for (int k = 0; k < 4; ++k)
            {
                int ni = ci + di[k], nj = cj + dj[k];
                if (ni < 0 || nj < 0 || ni >= r.nu || nj >= r.nv)
                    continue;
                int n = r.Index(ni, nj);
                if (!seen[n] && r.state[n] != kSolid)
                    seen[n] = 1, q.push_back(n);
            }
        }
        best = std::max(best, std::max(i1 - i0 + 1, j1 - j0 + 1));
    }
    return best;
}

// Solid boxes for the panel's new collision: the solid squares merged into rectangles, each as deep as the panel.
struct Box3
{
    float lo[3], hi[3];
};

inline std::vector<Box3> SolidBoxes(const Record& r)
{
    std::vector<Box3> out;
    Record inv = r;  // reuse OpenRects on the solid squares
    for (uint8_t& s : inv.state)
        s = s == kSolid ? kOpen : kSolid;
    for (const Outline& o : OpenRects(inv))
    {
        Box3 b;
        b.lo[r.f.k] = r.f.lo[r.f.k], b.hi[r.f.k] = r.f.hi[r.f.k];
        b.lo[r.f.u] = std::max(r.f.lo[r.f.u], o.u[0]), b.hi[r.f.u] = std::min(r.f.hi[r.f.u], o.u[1]);
        b.lo[r.f.v] = std::max(r.f.lo[r.f.v], o.v[0]), b.hi[r.f.v] = std::min(r.f.hi[r.f.v], o.v[2]);
        if (b.hi[r.f.u] > b.lo[r.f.u] && b.hi[r.f.v] > b.lo[r.f.v])
            out.push_back(b);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Lumps

struct LumpHit
{
    bool bite = false;
    bool chip = false;
    float r = 0;
    bool core = false;   // the core stopped it or shrank it
};

// The core: the middle third of the object's bounds; bites never reach into it, and stop once 40% of the volume
// (bounds x 0.6, a rock's fill) is gone (DESIGN.md 2).
inline float CoreDistance(const Record& r, const float* c)
{
    float d2 = 0;
    bool inside = true;
    for (int k = 0; k < 3; ++k)
    {
        float e = r.f.hi[k] - r.f.lo[k];
        float lo = r.f.lo[k] + e / 3, hi = r.f.hi[k] - e / 3;
        if (c[k] < lo)
            d2 += (lo - c[k]) * (lo - c[k]), inside = false;
        else if (c[k] > hi)
            d2 += (c[k] - hi) * (c[k] - hi), inside = false;
    }
    return inside ? -1.f : std::sqrt(d2);
}

constexpr float kBigChunkJ = 25000.f;  // patch: a round or blast past this takes a chunk 1.5 times the size
inline LumpHit BiteLump(Record& r, const float* point, const float* normalOut, float energy, uint32_t biteSeed,
                        float maxRad = 1e30f, float toughNow = 0)
{
    LumpHit h;
    if (!r.mat)
        return h;
    float rad = BiteRadius(energy, r.mat->biteMinJ);
    if (rad <= 0)
        return h;
    // [Toughness]: half as tough, twice the volume a bite (toughNow: the blast's own, BlastLump); twice as tough, half, down
    // to an eighth. Past 8 times only every so many hits take one (at 100 a barrier took 972 tiny bites, 54 ms a cut)
    const float smaller = std::fmin(2.f, std::cbrt(toughNow > 0 ? toughNow : r.tough));
    if (r.tough > 8.f && (r.owed += 8.f / r.tough) < 1.f)
        return h;
    const float least = kBiteR0 * 0.5f / std::max(1.f, smaller);
    if (energy >= kBigChunkJ)
        rad *= 1.5f;  // patch: Gauss-size rounds and blasts take much bigger chunks (the creator, 14 Dec)
    float c[3];
    // the bite's centre for a radius, and the radius as its core allows it (0: in the core)
    auto fit = [&](float want) {
        want = std::min(want, maxRad);  // nv-visuals patch 17: a vehicle's chunk from a blast, no wider than its reach
        for (int k = 0; k < 3; ++k)
            c[k] = point[k] - normalOut[k] * want * 0.2f;
        const float dc = CoreDistance(r, c);
        h.core = want * 1.15f > dc;
        return dc <= 0 ? 0.f : h.core ? dc / 1.15f : want;
    };
    const float made = fit(rad);
    if (smaller > 1.f && made > 0)
        rad = fit(made / smaller);  // from what the core allows: a big round's bite into a thin barrier already reaches it
    else if (smaller < 1.f)
    {
        const float weaker = fit(rad / smaller);  // a bigger bite sits deeper: where the core then leaves less, the bite as made
        rad = weaker >= made ? weaker : fit(rad);
    }
    else
        rad = made;
    if (rad <= 0)
        return h;
    if (rad < least)
        return h;
    float vol = 1.f;
    for (int k = 0; k < 3; ++k)
        vol *= r.f.hi[k] - r.f.lo[k];
    float biteVol = 4.18879f * rad * rad * rad * 0.7f;
    const float budget = 0.4f * vol * 0.6f - r.removed;
    if (biteVol > budget)
    {
        // what's left of the 40%: a bite bigger than that is made smaller, not refused (a Gauss round into a jersey
        // barrier's end was refused whole every time: NV Ballistics' play test, 14 Dec)
        h.core = true;
        if (budget <= 0)
            return h;
        rad = std::cbrt(budget / (4.18879f * 0.7f));
        if (rad < least)
            return h;
        biteVol = budget;
    }
    r.removed += biteVol;
    r.bites.push_back({{c[0], c[1], c[2]}, rad, biteSeed});
    r.owed = 0;
    ++r.version;
    h.bite = true;
    h.r = rad;
    return h;
}

// A small chip (rules.h kChipR0): shallow, never into the core, never where a dent or bite already is.
inline LumpHit ChipAt(Record& r, const float* point, const float* normalOut, float rad, uint32_t seed)
{
    LumpHit h;
    if (!r.mat || r.chips >= kMaxChips || rad <= 0)
        return h;
    float c[3];
    for (int k = 0; k < 3; ++k)
        c[k] = point[k] + normalOut[k] * rad * 0.3f;
    for (BiteRec& b : r.bites)
    {
        float d2 = 0;
        for (int k = 0; k < 3; ++k)
            d2 += (c[k] - b.c[k]) * (c[k] - b.c[k]);
        if (d2 >= (b.r * 0.6f) * (b.r * 0.6f))
            continue;
        if (!b.chip || b.r >= kChipGrown)
            return h;  // into a bite, or a dent grown full: the game's mark only
        // into a chip: it widens and goes a little deeper
        float nr = std::fmin(kChipGrown, b.r + rad * 0.35f);
        float nc[3];
        for (int k = 0; k < 3; ++k)
            nc[k] = b.c[k] - normalOut[k] * (nr - b.r) * 0.5f;
        if (CoreDistance(r, nc) <= nr)
        {
            h.core = true;
            return h;
        }
        r.removed += 4.18879f * (nr * nr * nr - b.r * b.r * b.r) * 0.3f;
        std::memcpy(b.c, nc, sizeof nc);
        b.r = nr;
        ++r.version;
        h.chip = true;
        h.r = nr;
        return h;
    }
    float dc = CoreDistance(r, c);
    if (dc <= rad)
    {
        h.core = true;
        return h;
    }
    r.removed += 4.18879f * rad * rad * rad * 0.3f;
    r.bites.push_back({{c[0], c[1], c[2]}, rad, seed, true});
    ++r.chips;
    ++r.version;
    h.chip = true;
    h.r = rad;
    return h;
}

// A round on a lump: a bite past the bite gate, a chip past the chip gate, else only the game's mark. Heat (lasers,
// plasma) never bites or chips (D9).
inline LumpHit ChipLump(Record& r, const float* point, const float* normalOut, float energy, uint32_t seed)
{
    return r.mat ? ChipAt(r, point, normalOut, ChipRadius(energy, r.mat->chipMinJ) / std::cbrt(r.tough), seed) : LumpHit();
}

// Q2: a melee swing on a lump: concrete, rock and solid wood (D21) take a chip of the swing's size (never a bite); others nothing.
inline LumpHit SwingLump(Record& r, const float* point, const float* normalOut, const Swing& s, uint32_t seed)
{
    if (!r.mat || s.t < 0)
        return LumpHit();
    const std::string m = r.mat->name;
    if (m != "concrete" && m != "rock" && m != "solid wood")  // D21: wood lumps chip under heavy melee too
        return LumpHit();
    return ChipAt(r, point, normalOut, std::fmin(kChipGrown, s.chipR / std::cbrt(r.tough)), seed);
}

inline LumpHit HitLump(Record& r, const float* point, const float* normalOut, const Round& rd, uint32_t seed)
{
    if (!r.mat || rd.heat)
        return LumpHit();
    // patch: a round past the bite gate but short of the bite's energy chips instead of doing nothing
    if (rd.cls >= r.mat->biteGate && rd.energy * std::max(1, rd.pellets) >= r.mat->biteMinJ)
        return BiteLump(r, point, normalOut, rd.energy * std::max(1, rd.pellets), seed);
    if (rd.cls >= r.mat->chipGate)
        return r.mat->roundHoles ? (rd.energy >= r.mat->chipMinJ ? ChipAt(r, point, normalOut, HoleRadius(rd), seed) : LumpHit())
                                 : ChipLump(r, point, normalOut, rd.energy, seed);
    return LumpHit();
}

// NV Ballistics' patch (the creator, 14 Dec: Gauss rounds "are kind of like mini explosions"): a round past
// kBlastHoleJ opens every square within a radius of where it struck, growing with the cube root of its energy (a Gauss
// round's 40,000 J: three squares, a hole about 60 cm across). Returns the squares opened.
constexpr float kBlastHoleJ = 25000.f;
// Every square whose middle is within rad (units) of the square at (u, v) opens, and the ring around them is weakened
// (Q4: as wide as the hole's radius). Returns the squares opened.
inline int OpenDisc(Record& r, float u, float v, float rad)
{
    int ci, cj;
    if (!r.mat || rad <= 0 || r.nu <= 0 || r.nv <= 0 || !r.CellAt(u, v, ci, cj))
        return 0;
    const int n = (int)std::ceil(rad / kCell);
    std::vector<int> cells;
    for (int j = cj - n; j <= cj + n; ++j)
        for (int i = ci - n; i <= ci + n; ++i)
        {
            if (i < 0 || j < 0 || i >= r.nu || j >= r.nv)
                continue;
            float du = (i - ci) * kCell, dv = (j - cj) * kCell;
            if (du * du + dv * dv > rad * rad)
                continue;
            int c = r.Index(i, j);
            if (r.state[c] == kSolid && (r.frame.empty() || !r.frame[(size_t)c]))
                r.state[c] = kOpen, cells.push_back(c);
        }
    if (!cells.empty())
        ++r.version;
    WeakenRing(r, cells, rad / kCell);
    return (int)cells.size();
}

constexpr float kGougeCm = 4.f;  // the radius of what a swing leaves where it doesn't cut through yet

// [Toughness] of an opening made at once (a swing, a round of Gauss size) whose radius at 1 is rad. Weaker: half as tough,
// twice the area (never more than twice as wide). Tougher: each square in it loses 1/tough of its strength and opens when it
// has none left, so the same opening takes that many hits. (Shrinking it instead did nothing past the one square that always
// opens: a sledgehammer on sheet metal opened as much at 100 as at 1.) Returns the squares opened.
inline int OpenWorn(Record& r, float u, float v, float rad)
{
    if (r.tough <= 1.f)
        return OpenDisc(r, u, v, rad / std::sqrt(std::max(0.25f, r.tough)));
    int ci, cj;
    if (!r.mat || rad <= 0 || r.nu <= 0 || r.nv <= 0 || !r.CellAt(u, v, ci, cj))
        return 0;
    const int n = (int)std::ceil(rad / kCell);
    const float strength = r.CellJ(), take = 1.0001f * strength / r.tough;
    std::vector<int> cells;
    for (int j = std::max(0, cj - n); j <= std::min(r.nv - 1, cj + n); ++j)
        for (int i = std::max(0, ci - n); i <= std::min(r.nu - 1, ci + n); ++i)
        {
            const float du = (i - ci) * kCell, dv = (j - cj) * kCell;
            const int c = r.Index(i, j);
            if (du * du + dv * dv > rad * rad || r.state[c] != kSolid || (!r.frame.empty() && r.frame[(size_t)c]))
                continue;
            // (what it carries goes down with it, to nothing as it opens: not at kDamageCarries of the way, as rounds' does)
            r.energy[c] += take, r.hitJ[c] += kDamageCarries * take;
            if (r.energy[c] >= strength)
                r.state[c] = kOpen, cells.push_back(c);
        }
    ++r.version;
    if (!cells.empty())
        WeakenRing(r, cells, rad / kCell);
    return (int)cells.size();
}

inline int OpenAround(Record& r, float u, float v, float energy)
{
    if (!r.mat || energy < kBlastHoleJ)
        return 0;
    return OpenWorn(r, u, v, kCell * 3.f * std::cbrt(energy / 40000.f));
}

// Q2: a melee swing on a panel (only thin wood, "a plank wall", and sheet metal break): the squares within the
// opening's radius open, a round hole of that size is cut at the hit (so a 15 cm gap shows as one, not as one 10 cm
// square), and the ring around it is weakened (Q4). Returns the squares opened (-1: this material doesn't break).
inline int SwingPanel(Record& r, float u, float v, const Swing& s)
{
    if (!r.mat || s.t < 0)
        return -1;
    const std::string m = r.mat->name;
    const float cm = m == "thin wood" ? s.woodCm : m == "sheet metal" || m == "chain-link" ? s.metalCm : 0.f;
    if (cm <= 0)
        return -1;
    const float rad = 0.5f * cm / 100.f * kUnitsPerM;
    const int opened = OpenWorn(r, u, v, rad);
    // the round hole it leaves: the opening's, or a gouge while the wood or metal there still holds
    int ci, cj;
    const bool cut = r.tough <= 1.f || !r.CellAt(u, v, ci, cj) || r.state[(size_t)r.Index(ci, cj)] != kSolid;
    r.holes.push_back({u, v, r.tough < 1.f ? rad / std::sqrt(std::max(0.25f, r.tough)) : cut ? rad : std::min(0.3f * rad, kGougeCm / 100.f * kUnitsPerM)});
    ++r.version;
    return opened;
}

inline std::vector<Convex> LumpBites(const Record& r)
{
    std::vector<Convex> v;
    for (const BiteRec& b : r.bites)
        v.push_back(Bite(b.c, b.r, b.seed));  // 14 planes: fewer can reach past the shape's bounds box
    return v;
}

// ---------------------------------------------------------------------------------------------------------------
// Blasts on a record. center in object space, units; kg TNT. Returns squares opened (panels) or 1 for a bite (lumps).

// nv-visuals patch 17: the share of the game's own explosion radius within which thin wood opens ([Rules]
// fWoodBlastRadius; 0 in tests unless set)
inline float& WoodBlastRadius()
{
    static float s = 0.f;
    return s;
}

// nv-visuals patch 17: a blast's distances on thin wood are divided by this ([Rules] fWoodBlastReach; 1 in tests)
inline float& WoodBlastReach()
{
    static float m = 1.f;
    return m;
}

// Lab only: panels' blast threshold times this (test builds set it with `nvd blastmul`, to film a retune for the
// creator before one is picked). Always 1 in what ships.
inline float& PanelBlastMul()
{
    static float m = 1.f;
    return m;
}

// woodUnits (nv-visuals patch 17): on thin wood, every square this close to the blast opens too, whatever the pressure
// rule says (the creator, 19 Dec: tie it to the game's blast radius, about a third of it; a missile straight at fence
// posts broke nothing, a 40 mm grenade opened boards only out to 1.4 m inside its 10.7 m blast). 0: the pressure only.
inline int BlastPanel(Record& r, const float* center, float kg, float woodUnits = 0.f)
{
    if (!r.mat)
        return 0;
    int opened = 0;
    const float kPa = r.KPa() * PanelBlastMul();
    const bool thinWood = std::strcmp(r.mat->name, "thin wood") == 0;
    const float reach = thinWood ? std::max(0.1f, WoodBlastReach()) : 1.f;
    const float within = thinWood ? woodUnits / (kUnitsPerM * reach * std::sqrt(r.tough)) : 0.f;  // in the same metres as d below
    float mid = std::isnan(r.skinK) ? (r.f.lo[r.f.k] + r.f.hi[r.f.k]) * 0.5f : r.skinK;
    std::vector<std::pair<int, float>> ring;  // Q4: solid squares between half the threshold and the threshold
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
        {
            int c = r.Index(i, j);
            if (r.state[c] != kSolid)
                continue;
            float p[3];
            p[r.f.u] = r.u0 + (i + 0.5f) * kCell, p[r.f.v] = r.v0 + (j + 0.5f) * kCell;
            p[r.f.k] = !r.kLo.empty() && r.kLo[(size_t)c] <= r.kHi[(size_t)c] ? 0.5f * (r.kLo[(size_t)c] + r.kHi[(size_t)c]) : mid;
            float d = std::sqrt((p[0] - center[0]) * (p[0] - center[0]) + (p[1] - center[1]) * (p[1] - center[1]) +
                                (p[2] - center[2]) * (p[2] - center[2])) /
                      (kUnitsPerM * reach);
            const float P = Pressure(kg, d);
            if (!r.frame.empty() && r.frame[(size_t)c] && P <= kFrameKPa * r.tough * PanelBlastMul())
                continue;  // Q36: a post or a rail
            if (P > kPa || d <= within)
                r.state[c] = kOpen, ++opened;
            else if (P > 0.5f * kPa)
                ring.push_back({c, P / kPa});
            else if (d <= 1.3f * within)  // patch 17: a ring past the radius, weakened as by the pressure's ring
                ring.push_back({c, 1.f - 0.5f * (d - within) / (0.3f * within)});
        }
    if (opened)
    {
        ++r.version;
        // Q4: the blast's ring, by its pressure: kWeakEdge at the threshold, nothing at half of it (a frag 1 m from a
        // plank wall: the 1 m hole, then a ring about 60 cm wide)
        for (const auto& w : ring)
            WeakenCell(r, w.first, kWeakEdge * (w.second - 0.5f) / 0.5f);
    }
    return opened;
}

inline int BlastLump(Record& r, const float* center, float kg, uint32_t biteSeed, float maxRad = 1e30f)
{
    if (!r.mat)
        return 0;
    // the nearest point of the bounds to the blast
    float p[3], n[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k)
        p[k] = std::fmin(std::fmax(center[k], r.f.lo[k]), r.f.hi[k]);
    float d = std::sqrt((p[0] - center[0]) * (p[0] - center[0]) + (p[1] - center[1]) * (p[1] - center[1]) +
                        (p[2] - center[2]) * (p[2] - center[2]));
    float P = Pressure(kg, d / kUnitsPerM);
    if (P <= r.KPa())
        return 0;
    if (d > 1e-3f)
        for (int k = 0; k < 3; ++k)
            n[k] = (center[k] - p[k]) / d;
    else
        n[2] = 1;
    // energy as if the pressure ratio scaled the smallest bite's energy; patch: from at least 15,000 J (rock's old
    // smallest bite, so rock's lower bite energy doesn't shrink blasts) and doubled (explosive rounds: big chunks).
    // [Toughness] under 1: a blast too weak for the material as made bites as one that just opens it would, times what it is
    // over the object's own strength (its energy alone was too little for a bite there)
    const float over = P / r.mat->kPa;
    LumpHit h = BiteLump(r, p, n, 2.f * std::max(r.mat->biteMinJ, 15000.f) * std::fmax(1.f, over), biteSeed, maxRad,
                         r.tough < 1.f ? std::fmin(1.f, r.tough / std::fmin(1.f, over)) : r.tough);
    return h.bite ? 1 : 0;
}

}  // namespace nvd
