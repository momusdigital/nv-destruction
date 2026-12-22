#pragma once
// nv-visuals patch 17 (the creator, 19 Dec: "there's currently a hole in the RV that the player can't jump through"):
// a vehicle keeps its own collision (patch 13), so a hole cut in its side is only seen. Once a side has an opening a
// person fits through, the vehicle's collision is replaced by fixed boxes: one per rectangle of each side's metal still
// standing, and a slab for each face of its box that has no side (a mobile home's floor). Rebuilt with every change.
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
#include "pieces.h"
#include "record.h"
#include "shell.h"

namespace nvd {

// A person's opening: 8 x 14 squares (56 x 98 units; the player stands about 128 units tall and crouches under 100).
constexpr int kOpeningW = 8, kOpeningH = 14;
constexpr float kSlab = 4.f;  // units: the thickness of a face with no side

// Whether a side has a window of wSq x hSq squares (either way round) that a person can pass: every square in it is
// open, fallen or had no metal (a window, the air around a model), and at least half of them were shot or blown open
// (so a mobile home's own windows never count alone).
inline bool HasOpening(const Record& r, int wSq = kOpeningW, int hSq = kOpeningH)
{
    if (r.nu <= 0 || r.nv <= 0)
        return false;
    const int W = r.nu, H = r.nv;
    std::vector<int> pass((W + 1) * (H + 1), 0), shot((W + 1) * (H + 1), 0);
    auto at = [&](std::vector<int>& v, int i, int j) -> int& { return v[j * (W + 1) + i]; };
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i)
        {
            const int c = r.Index(i, j);
            const bool open = r.state[c] != kSolid;
            const bool p = open || WoodBits(r, c) == 0;
            at(pass, i + 1, j + 1) = at(pass, i, j + 1) + at(pass, i + 1, j) - at(pass, i, j) + (p ? 1 : 0);
            at(shot, i + 1, j + 1) = at(shot, i, j + 1) + at(shot, i + 1, j) - at(shot, i, j) + (open ? 1 : 0);
        }
    auto sum = [&](std::vector<int>& v, int i0, int j0, int w, int h) {
        return at(v, i0 + w, j0 + h) - at(v, i0, j0 + h) - at(v, i0 + w, j0) + at(v, i0, j0);
    };
    for (int turn = 0; turn < 2; ++turn)
    {
        const int w = turn ? hSq : wSq, h = turn ? wSq : hSq;
        if (w > W || h > H)
            continue;
        for (int j = 0; j + h <= H; ++j)
            for (int i = 0; i + w <= W; ++i)
                if (sum(pass, i, j, w, h) == w * h && 2 * sum(shot, i, j, w, h) >= w * h)
                    return true;
    }
    return false;
}

// Which face of the box (axis k, low or high) a side is on: its middle along its thin axis against the box's.
inline int SideFace(const Record& r, const float* lo, const float* hi)
{
    const int k = r.f.k;
    const float mid = 0.5f * (r.f.lo[k] + r.f.hi[k]);
    return 2 * k + (mid > 0.5f * (lo[k] + hi[k]) ? 1 : 0);
}

// The height of a vehicle's floor (root space): the level with the most horizontal triangle area in the lower 45 % of
// its box with at least half the most area (a mobile home's floor sits about 50 units over the ground on its wheels).
// NaN when no level has a sixth of the box's footprint (a car: its seats and chassis; it keeps the slab at its bottom).
inline float FloorHeight(const std::vector<const Mesh*>& meshes, const float* lo, const float* hi)
{
    const float kBin = 2.f, top = lo[2] + 0.45f * (hi[2] - lo[2]);
    const int n = std::max(1, (int)((top - lo[2]) / kBin) + 1);
    std::vector<float> area(n, 0.f);
    for (const Mesh* m : meshes)
        for (size_t t = 0; t + 2 < m->idx.size(); t += 3)
        {
            const float* a = m->v[m->idx[t]].p;
            const float* b = m->v[m->idx[t + 1]].p;
            const float* c = m->v[m->idx[t + 2]].p;
            const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const float x = e1[1] * e2[2] - e1[2] * e2[1], y = e1[2] * e2[0] - e1[0] * e2[2], z = e1[0] * e2[1] - e1[1] * e2[0];
            const float len = std::sqrt(x * x + y * y + z * z);
            if (len <= 1e-6f || std::fabs(z) < 0.95f * len)
                continue;  // not horizontal
            const float h = (a[2] + b[2] + c[2]) / 3.f;
            if (h < lo[2] || h > top)
                continue;
            area[std::min(n - 1, (int)((h - lo[2]) / kBin))] += 0.5f * len;
        }
    int best = 0;
    for (int i = 1; i < n; ++i)
        if (area[i] > area[best])
            best = i;
    const float foot = (hi[0] - lo[0]) * (hi[1] - lo[1]);
    if (area[best] < foot / 6.f)
        return std::numeric_limits<float>::quiet_NaN();
    int up = best;  // the floor's top face: the highest level with half the most area (over an underside the same size)
    for (int i = best + 1; i < n; ++i)
        if (area[i] >= 0.5f * area[best])
            up = i;
    return lo[2] + (up + 1) * kBin;
}

// nv-visuals patch 17: the floor as a side of the shell: a sheet from 12 units under its top to its top, over the
// floor triangles' footprint. False: no floor found (a car), or it has under 3 squares each way.
constexpr float kFloorBand = 12.f;
inline bool AddFloor(Shell& sh, const std::vector<const Mesh*>& meshes, float floorZ)
{
    if (std::isnan(floorZ) || sh.floor >= 0)
        return false;
    const float lo = floorZ - kFloorBand, hi = floorZ + 1.f;
    ShellSide sd;
    sd.slot = 4;  // under the middle, facing up: its outside is its top (skinK hi, set by the caller)
    Frame& f = sd.f;
    f.k = 2, f.u = 0, f.v = 1;
    for (int k = 0; k < 3; ++k)
        f.lo[k] = 1e30f, f.hi[k] = -1e30f;
    for (const Mesh* m : meshes)
        for (size_t t = 0; t + 2 < m->idx.size(); t += 3)
        {
            const float *A = m->v[m->idx[t]].p, *B = m->v[m->idx[t + 1]].p, *C = m->v[m->idx[t + 2]].p;
            if (ShellSlot(A, B, C, sh.lo, sh.hi) >= 0 || !FloorTri(A, B, C, lo, hi))
                continue;
            for (const float* P : {A, B, C})
                for (int k = 0; k < 3; ++k)
                    f.lo[k] = std::min(f.lo[k], P[k]), f.hi[k] = std::max(f.hi[k], P[k]);
            float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
            sd.area += 0.5f * std::fabs(e1[0] * e2[1] - e1[1] * e2[0]);
        }
    if (f.lo[0] > f.hi[0] || f.hi[0] - f.lo[0] < 3 * kCell || f.hi[1] - f.lo[1] < 3 * kCell)
        return false;
    if (f.hi[2] - f.lo[2] < kShellMinThick)
        f.lo[2] = f.hi[2] - kShellMinThick;
    sh.floor = (int)sh.sides.size(), sh.floorLo = lo, sh.floorHi = hi;
    sh.sides.push_back(sd);
    return true;
}

// nv-visuals patch 17 (the creator, 19 Dec: a side "invisible" from inside that they couldn't leave through): a lump bite
// takes a vehicle's inner panels and fittings (its triangles on no side) but left the sides' squares, so their outer
// skin stayed (drawn from outside only) and so did its collision. A side's solid squares inside the bites from index
// `from` on open: their middle at the side's outside face, middle or inside face in the bite. Returns squares opened.
inline int OpenBitten(Record& r, const std::vector<BiteRec>& bites, size_t from)
{
    int n = 0;
    const Frame& f = r.f;
    for (size_t b = from; b < bites.size(); ++b)
    {
        const BiteRec& br = bites[b];
        if (br.chip)
            continue;
        bool inReach = true;  // the bite's sphere against the side's slab
        for (int k = 0; k < 3; ++k)
            inReach &= br.c[k] + br.r >= f.lo[k] - kCell && br.c[k] - br.r <= f.hi[k] + kCell;
        if (!inReach)
            continue;
        const Convex cv = Bite(br.c, br.r, br.seed);
        for (int j = 0; j < r.nv; ++j)
            for (int i = 0; i < r.nu; ++i)
            {
                const int c = r.Index(i, j);
                if (r.state[c] != kSolid)
                    continue;
                float p[3];
                p[f.u] = r.u0 + (i + 0.5f) * kCell, p[f.v] = r.v0 + (j + 0.5f) * kCell;
                for (float d : {f.lo[f.k], 0.5f * (f.lo[f.k] + f.hi[f.k]), f.hi[f.k]})
                {
                    p[f.k] = d;
                    if (cv.Contains(p))
                    {
                        r.state[c] = kOpen, ++n;
                        break;
                    }
                }
            }
    }
    if (n)
        ++r.version;
    return n;
}

// The boxes that stand in for a holed vehicle's collision: each side's standing metal as a sheet kSkin deep at its
// outside face (a side's slab is as deep as its curve: a mobile home's rounded ends made a wall well inside it, the
// creator, 19 Dec), a slab on every face of its box with no side, and the floor at floorZ when it has one (they fell
// through its floor to the ground). APPROX: the vehicle's insides (seats, engine, wheels) get no collision of their
// own, and holes blown in a floor (the lump's bites) are walked over.
constexpr float kSkin = 6.f;
inline std::vector<PieceBox> VehicleBoxes(const std::vector<Record>& sides, const float* lo, const float* hi,
                                          float floorZ = std::numeric_limits<float>::quiet_NaN())
{
    std::vector<PieceBox> out;
    bool face[6] = {false, false, false, false, false, false};
    for (const Record& r : sides)
    {
        face[SideFace(r, lo, hi)] = true;
        const int k = r.f.k;
        for (PieceBox b : StandingBoxes(r))
        {
            if (!std::isnan(r.skinK) && r.f.Thick() > kSkin)
            {
                const bool outHi = std::fabs(r.skinK - r.f.hi[k]) < std::fabs(r.skinK - r.f.lo[k]);
                b.h[k] = 0.5f * kSkin;
                b.c[k] = outHi ? r.skinK - 0.5f * kSkin : r.skinK + 0.5f * kSkin;
            }
            out.push_back(b);
        }
    }
    for (int f = 0; f < 6; ++f)
    {
        if (face[f] && !(f == 4 && !std::isnan(floorZ)))
            continue;
        const int k = f / 2;
        PieceBox b;
        for (int a = 0; a < 3; ++a)
            b.c[a] = 0.5f * (lo[a] + hi[a]), b.h[a] = 0.5f * (hi[a] - lo[a]);
        b.h[k] = 0.5f * kSlab;
        b.c[k] = (f & 1) ? hi[k] - 0.5f * kSlab : lo[k] + 0.5f * kSlab;
        if (f == 4 && !std::isnan(floorZ))
            b.c[k] = floorZ - 0.5f * kSlab;  // the floor's top at floorZ
        out.push_back(b);
    }
    return out;
}

// nv-visuals patch 17 (the creator, 19 Dec: the first grenade into a mobile home took "nearly the entire RV end", a
// second late): a blast at a vehicle's surface measured 5 cm, the pressure ratio was huge and the bite took the 40 %
// volume cap (radius about 190 units; 3,408 squares of its sides, a 1.2 s cut). A vehicle's chunk from a blast is no
// wider than the distance at which the blast still opens sheet metal (a 40 mm grenade about 0.85 m, a missile 1.8 m).
inline float BlastReachUnits(float kg, float kPa)
{
    if (kg <= 0 || Pressure(kg, 0.05f) <= kPa)
        return 0.f;
    float a = 0.05f, b = 30.f;
    for (int i = 0; i < 40; ++i)
    {
        const float m = 0.5f * (a + b);
        (Pressure(kg, m) > kPa ? a : b) = m;
    }
    return a * kUnitsPerM;
}

// nv-visuals patch 17 (the creator, 19 Dec: fence posts "kind of hollow", one stayed standing after a grenade): a post
// found as two narrow faces (patch 15's shell: PBFenceEnd01's 4 x 22 squares each, its narrow sides and caps on no
// face) falls apart whole, by the crates' rule, so nothing hollow is left standing.
constexpr int kPostFaceMax = 5;  // squares across: a face this narrow is a post's
inline bool PostFaces(const std::vector<Record>& sides)
{
    if (sides.empty())
        return false;
    for (const Record& r : sides)
        if (std::min(r.nu, r.nv) > kPostFaceMax)
            return false;
    return true;
}

}  // namespace nvd
