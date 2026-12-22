// Falling pieces (audit/FALLING.md): the parts the collapse cuts loose become bodies in the world, and the part left
// standing gets collision of its own. No game calls here: host-tested.
#pragma once
#include "record.h"
#include "rules.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace nvd {

constexpr int kMaxPieces = 40;           // live fallen pieces per loaded area, oldest removed (the creator, 13 Dec)
constexpr float kMetresPerUnit = 1.f / 70.f;  // 7 units = 10 cm (kCell)
constexpr float kPieceMinKg = 2.f, kPieceMaxKg = 2000.f;

// A box in root space: centre and half sizes along the root's axes.
struct PieceBox
{
    float c[3] = {0, 0, 0}, h[3] = {0, 0, 0};
};

// A run of squares merged into a rectangle: i0..i1, j0..j1 inclusive.
struct SqRect
{
    int i0, j0, i1, j1;
};

// kg per cubic metre, and how much of a panel's depth is solid, by material. The weight only has to be in the right
// range (the creator, 13 Dec: if a player can't tell the difference, we don't calculate it), so it is one fixed solid
// thickness per material, not a measure of each model: a barricade's bounds are 20 cm deep, its boards 1.5 inches.
struct Mass
{
    const char* name;
    float density;  // kg per cubic metre
    float solidCm;  // solid thickness at most (0: the full depth)
};
inline Mass MassFor(const Material* m)
{
    static const Mass t[] = {{"thin wood", 500.f, 3.81f},   // 1.5 inch boards (the creator)
                             {"heavy wood", 650.f, 7.62f},  // 3 inch timbers
                             {"sheet metal", 7800.f, 0.3f}, // 3 mm steel
                             {"chain-link", 7800.f, 0.05f},  // Q36: 4 kg a square metre, its rails with it
                             {"glass", 2500.f, 0.6f},
                             {"sandbag", 1600.f, 0.f}, {"cinder block", 1400.f, 0.f}, {"car", 300.f, 0.f},
                             {"concrete", 2400.f, 0.f}, {"rock", 2600.f, 0.f}};
    if (m)
        for (const Mass& x : t)
            if (!std::strcmp(x.name, m->name))
                return x;
    return {"", 600.f, 0.f};
}
inline float Density(const Material* m) { return MassFor(m).density; }

// The squares where keep(state, index) is true, merged into rectangles: each row's runs, then runs with the same span
// in the next rows joined below them. Example: a 10 x 6 panel with a 2 x 2 hole in the middle gives 4 rectangles.
template <class Keep>
inline std::vector<SqRect> MergeRects(const Record& r, Keep keep)
{
    std::vector<SqRect> out;
    std::vector<uint8_t> used(r.state.size(), 0);
    for (int j = 0; j < r.nv; ++j)
        for (int i = 0; i < r.nu; ++i)
        {
            int c = r.Index(i, j);
            if (used[c] || !keep(c))
                continue;
            int i1 = i;
            while (i1 + 1 < r.nu && !used[r.Index(i1 + 1, j)] && keep(r.Index(i1 + 1, j)))
                ++i1;
            int j1 = j;
            for (;;)
            {
                if (j1 + 1 >= r.nv)
                    break;
                bool all = true;
                for (int x = i; x <= i1 && all; ++x)
                    all = !used[r.Index(x, j1 + 1)] && keep(r.Index(x, j1 + 1));
                if (!all)
                    break;
                ++j1;
            }
            for (int y = j; y <= j1; ++y)
                for (int x = i; x <= i1; ++x)
                    used[r.Index(x, y)] = 1;
            out.push_back({i, j, i1, j1});
        }
    return out;
}

// A rectangle of squares as a box in root space, the panel's full thickness.
inline PieceBox RectBox(const Record& r, const SqRect& q)
{
    PieceBox b;
    const Frame& f = r.f;
    float u0 = r.u0 + q.i0 * kCell, u1 = r.u0 + (q.i1 + 1) * kCell;
    float v0 = r.v0 + q.j0 * kCell, v1 = r.v0 + (q.j1 + 1) * kCell;
    u0 = std::max(u0, f.lo[f.u]), u1 = std::min(u1, f.hi[f.u]);
    v0 = std::max(v0, f.lo[f.v]), v1 = std::min(v1, f.hi[f.v]);
    b.c[f.u] = (u0 + u1) * 0.5f, b.h[f.u] = std::max(0.5f, (u1 - u0) * 0.5f);
    b.c[f.v] = (v0 + v1) * 0.5f, b.h[f.v] = std::max(0.5f, (v1 - v0) * 0.5f);
    b.c[f.k] = (f.lo[f.k] + f.hi[f.k]) * 0.5f, b.h[f.k] = std::max(0.5f, f.Thick() * 0.5f);
    if (!r.kLo.empty())  // Q36: a chain-link fence, only as deep as it is there
    {
        float lo = 1e30f, hi = -1e30f;
        for (int j = q.j0; j <= q.j1; ++j)
            for (int i = q.i0; i <= q.i1; ++i)
                lo = std::min(lo, r.kLo[(size_t)r.Index(i, j)]), hi = std::max(hi, r.kHi[(size_t)r.Index(i, j)]);
        if (lo <= hi)
            b.c[f.k] = 0.5f * (lo + hi), b.h[f.k] = std::max(1.5f, 0.5f * (hi - lo));
    }
    return b;
}

// Collision for the part left standing: its solid squares as boxes.
// nv-visuals patch 10 (the creator, 18 Dec: a barricade cut in half "you kind of can't jump over"): along the top edge
// of what stands, frail squares (Record::frail: splinters carrying under half their wood) get no box, so the collision
// ends at the solid edge, not up to 10 cm of splinters higher. Frail squares below a sound one keep theirs (no gaps in
// the middle of a wall). The top: along up, the panel's axis nearest world up.
inline std::vector<uint8_t> TopFrail(const Record& r)
{
    std::vector<uint8_t> skip(r.state.size(), 0);
    if (r.frail.size() != r.state.size())
        return skip;
    const bool alongJ = std::fabs(r.upV) >= std::fabs(r.upU);
    const bool upPos = alongJ ? r.upV >= 0 : r.upU >= 0;
    const int lines = alongJ ? r.nu : r.nv, len = alongJ ? r.nv : r.nu;
    for (int a = 0; a < lines; ++a)
        for (int t = 0; t < len; ++t)
        {
            const int b = upPos ? len - 1 - t : t;  // from the top down
            const int c = alongJ ? r.Index(a, b) : r.Index(b, a);
            if (r.state[c] != kSolid || !WoodBits(r, c))
                continue;  // air above the edge
            if (!r.frail[c])
                break;     // the first sound square: the edge
            skip[c] = 1;
        }
    return skip;
}

inline std::vector<PieceBox> StandingBoxes(const Record& r)
{
    std::vector<PieceBox> out;
    const std::vector<uint8_t> top = TopFrail(r);
    // squares with no material (air between and around a model's boards, from the wood map) get no box
    auto solid = [&](int c) { return r.state[c] == kSolid && WoodBits(r, c) != 0 && !top[c]; };
    if (r.kLo.empty())
    {
        for (const SqRect& q : MergeRects(r, solid))
            out.push_back(RectBox(r, q));
        return out;
    }
    // Q36: a chain-link fence: its footings and post heads apart from the thin rest; what leans in small rectangles
    auto fat = [&](int c) { return r.kHi[(size_t)c] - r.kLo[(size_t)c] > 16.f; };
    for (int pass = 0; pass < 2; ++pass)
        for (const SqRect& q : MergeRects(r, [&](int c) { return solid(c) && fat(c) == (pass == 1); }))
        {
            if (pass == 1 || 2.f * RectBox(r, q).h[r.f.k] <= 34.f)
            {
                out.push_back(RectBox(r, q));
                continue;
            }
            for (int j = q.j0; j <= q.j1; j += 4)
                for (int i = q.i0; i <= q.i1; i += 6)
                    out.push_back(RectBox(r, {i, j, std::min(i + 5, q.i1), std::min(j + 3, q.j1)}));
        }
    return out;
}

// A fallen piece: its bounds box (APPROX for L-shaped pieces: one box over all its squares; a wall's top cut off at
// the base is a rectangle, exact), its volume from its squares and its mass.
struct PieceShape
{
    PieceBox box;
    float kg = 0;
    int squares = 0;
};

inline PieceShape ShapeOf(const Record& r, const std::vector<int>& piece)
{
    PieceShape s;
    if (piece.empty())
        return s;
    SqRect q{r.nu, r.nv, -1, -1};
    for (int c : piece)
    {
        int i = c % r.nu, j = c / r.nu;
        q.i0 = std::min(q.i0, i), q.j0 = std::min(q.j0, j), q.i1 = std::max(q.i1, i), q.j1 = std::max(q.j1, j);
    }
    // nv-visuals patch 10 (the creator, 18 Dec: a cut top "has trouble falling down, like it's colliding with
    // something"): the bounds box of a piece cut along a jagged line reached down over squares still standing, whose
    // fixed boxes it then started inside (their log: a top of 419 squares on a box of 493). The box shrinks, a side at a
    // time (the side giving up the fewest of the piece's squares), until no standing square is inside it, then sits
    // 1 unit in from its squares' edges so it doesn't start touching the stump's boxes either.
    {
        auto standing = [&](int i, int j) { return r.state[r.Index(i, j)] == kSolid; };
        std::vector<uint8_t> mine(r.state.size(), 0);
        for (int c : piece)
            mine[c] = 1;
        auto countIn = [&](int i0, int j0, int i1, int j1, bool wantMine) {
            int n = 0;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i)
                    n += wantMine ? mine[r.Index(i, j)] : standing(i, j);
            return n;
        };
        while (q.i0 <= q.i1 && q.j0 <= q.j1 && countIn(q.i0, q.j0, q.i1, q.j1, false) > 0)
        {
            // the four sides: squares of the piece each would give up, and standing squares each would drop
            int lose[4] = {countIn(q.i0, q.j0, q.i0, q.j1, true), countIn(q.i1, q.j0, q.i1, q.j1, true),
                           countIn(q.i0, q.j0, q.i1, q.j0, true), countIn(q.i0, q.j1, q.i1, q.j1, true)};
            int drop[4] = {countIn(q.i0, q.j0, q.i0, q.j1, false), countIn(q.i1, q.j0, q.i1, q.j1, false),
                           countIn(q.i0, q.j0, q.i1, q.j0, false), countIn(q.i0, q.j1, q.i1, q.j1, false)};
            int best = -1;
            for (int k = 0; k < 4; ++k)
                if (drop[k] > 0 && (best < 0 || lose[k] * drop[best] < lose[best] * drop[k]))
                    best = k;  // fewest of the piece's squares per standing square dropped
            if (best == 0) ++q.i0;
            else if (best == 1) --q.i1;
            else if (best == 2) ++q.j0;
            else --q.j1;
        }
        if (q.i0 > q.i1 || q.j0 > q.j1)  // nothing clear (cannot happen with a piece of its own squares): its own square
            q = SqRect{piece[0] % r.nu, piece[0] / r.nu, piece[0] % r.nu, piece[0] / r.nu};
    }
    s.box = RectBox(r, q);
    {
        const Frame& f = r.f;
        for (int a : {f.u, f.v})
            s.box.h[a] = std::max(0.5f, s.box.h[a] - 1.f);
    }
    s.squares = (int)piece.size();
    Mass mm = MassFor(r.mat);
    float depthM = std::max(1.f, r.f.Thick()) * kMetresPerUnit;
    if (mm.solidCm > 0)
        depthM = std::min(depthM, mm.solidCm * 0.01f);
    float areaM2 = s.squares * kCell * kCell * kMetresPerUnit * kMetresPerUnit;
    s.kg = std::min(kPieceMaxKg, std::max(kPieceMinKg, areaM2 * depthM * mm.density));
    return s;
}

// The record as the piece alone: its squares solid, the rest open (so the panel cutter makes the piece's mesh, rims
// and all). Round holes are kept: those inside the piece stay holes in it.
inline Record PieceOnly(const Record& r, const std::vector<int>& piece)
{
    Record p = r;
    std::fill(p.state.begin(), p.state.end(), (uint8_t)kOpen);
    for (int c : piece)
        p.state[c] = kSolid;
    return p;
}

// nv-visuals patch 13: the record cut down to a piece's squares plus a margin (squares), the grid's corner moved with
// it: the piece's outlines and cut then cost what the piece is, not what the whole panel is (a trailer's side is 42 x 132
// squares; every piece made its outlines over all of it on the main thread: 13 frames over 33 ms in one burst).
// piece: indices in r; out: the same squares in the crop. The crop's frame ends at its squares, so edges past it have
// no rims (as at a panel's edge).
inline Record CropRecord(const Record& r, const std::vector<int>& piece, int margin, std::vector<int>& out)
{
    int i0 = r.nu, j0 = r.nv, i1 = -1, j1 = -1;
    for (int c : piece)
        i0 = std::min(i0, c % r.nu), j0 = std::min(j0, c / r.nu), i1 = std::max(i1, c % r.nu), j1 = std::max(j1, c / r.nu);
    i0 = std::max(0, i0 - margin), j0 = std::max(0, j0 - margin);
    i1 = std::min(r.nu - 1, i1 + margin), j1 = std::min(r.nv - 1, j1 + margin);
    Record c = r;
    c.nu = std::max(1, i1 - i0 + 1), c.nv = std::max(1, j1 - j0 + 1);
    c.u0 = r.u0 + i0 * kCell, c.v0 = r.v0 + j0 * kCell;
    auto crop = [&](const auto& src, auto& dst) {
        if (src.empty())
            return;
        dst.assign((size_t)c.nu * c.nv, {});
        for (int j = 0; j < c.nv; ++j)
            for (int i = 0; i < c.nu; ++i)
                dst[(size_t)j * c.nu + i] = src[(size_t)(j + j0) * r.nu + (i + i0)];
    };
    crop(r.energy, c.energy), crop(r.hitJ, c.hitJ), crop(r.state, c.state), crop(r.wood, c.wood), crop(r.frail, c.frail),
        crop(r.link, c.link);
    const float ulo = c.u0, uhi = c.u0 + c.nu * kCell, vlo = c.v0, vhi = c.v0 + c.nv * kCell;
    c.holes.clear();
    for (const RoundHole& h : r.holes)
        if (h.u + h.r > ulo && h.u - h.r < uhi && h.v + h.r > vlo && h.v - h.r < vhi)
            c.holes.push_back(h);
    c.f.lo[c.f.u] = std::max(r.f.lo[r.f.u], ulo), c.f.hi[c.f.u] = std::min(r.f.hi[r.f.u], uhi);
    c.f.lo[c.f.v] = std::max(r.f.lo[r.f.v], vlo), c.f.hi[c.f.v] = std::min(r.f.hi[r.f.v], vhi);
    out.clear();
    for (int p : piece)
        out.push_back((p / r.nu - j0) * c.nu + (p % r.nu - i0));
    return c;
}

// nv-visuals patch 14: the record's solid squares of material, as connected parts (4-neighbours), each a list of
// indices: what's left of a crate's face when the crate falls apart.
inline std::vector<std::vector<int>> SolidParts(const Record& r)
{
    std::vector<std::vector<int>> out;
    std::vector<uint8_t> seen(r.state.size(), 0);
    auto ok = [&](int c) { return r.state[c] == kSolid && WoodBits(r, c) != 0; };
    for (int c0 = 0; c0 < (int)r.state.size(); ++c0)
    {
        if (seen[c0] || !ok(c0))
            continue;
        std::vector<int> part, stack{c0};
        seen[c0] = 1;
        while (!stack.empty())
        {
            int c = stack.back();
            stack.pop_back();
            part.push_back(c);
            const int i = c % r.nu, j = c / r.nu;
            const int nb[4][2] = {{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}};
            for (const auto& q : nb)
                if (q[0] >= 0 && q[0] < r.nu && q[1] >= 0 && q[1] < r.nv)
                {
                    int n = r.Index(q[0], q[1]);
                    if (!seen[n] && ok(n))
                        seen[n] = 1, stack.push_back(n);
                }
        }
        out.push_back(std::move(part));
    }
    return out;
}

// The squares a piece spans (columns i0..i1, rows j0..j1).
struct SquareSpan
{
    int i0, j0, i1, j1;
};
inline SquareSpan SpanOf(const Record& r, const std::vector<int>& piece)
{
    SquareSpan s{r.nu, r.nv, -1, -1};
    for (int c : piece)
        s.i0 = std::min(s.i0, c % r.nu), s.j0 = std::min(s.j0, c / r.nu), s.i1 = std::max(s.i1, c % r.nu), s.j1 = std::max(s.j1, c / r.nu);
    return s;
}

// The triangles of m whose (u, v) bounds meet the record's grid (the rest can't be in a piece cut from it).
inline Mesh CropMesh(const Mesh& m, const Record& r)
{
    Mesh o;
    o.hasN = m.hasN, o.hasUV = m.hasUV, o.hasC = m.hasC, o.hasTB = m.hasTB;
    const int U = r.f.u, V = r.f.v;
    const float ulo = r.u0, uhi = r.u0 + r.nu * kCell, vlo = r.v0, vhi = r.v0 + r.nv * kCell;
    std::vector<uint32_t> remap(m.v.size(), ~0u);
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        const float *A = m.v[m.idx[t]].p, *B = m.v[m.idx[t + 1]].p, *C = m.v[m.idx[t + 2]].p;
        if (std::max({A[U], B[U], C[U]}) < ulo || std::min({A[U], B[U], C[U]}) > uhi || std::max({A[V], B[V], C[V]}) < vlo ||
            std::min({A[V], B[V], C[V]}) > vhi)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            uint32_t& x = remap[m.idx[t + k]];
            if (x == ~0u)
                x = (uint32_t)o.v.size(), o.v.push_back(m.v[m.idx[t + k]]);
            o.idx.push_back(x);
        }
    }
    return o;
}

// PieceBox inertia about the centre (diagonal), for half sizes h (any units: the caller passes Havok units).
inline void BoxInertia(float kg, const float* h, float* out)
{
    out[0] = kg / 3.f * (h[1] * h[1] + h[2] * h[2]);
    out[1] = kg / 3.f * (h[0] * h[0] + h[2] * h[2]);
    out[2] = kg / 3.f * (h[0] * h[0] + h[1] * h[1]);
}

}  // namespace nvd
