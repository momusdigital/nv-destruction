// NV Destruction: a vehicle's shell as sheet-metal sides (nv-visuals patch 13). Plain C++, host-tested.
//
// The creator, 19 Dec: "class vehicles as sheet metal"; only taking chunks out stays Gauss, .50 and explosives. A panel
// cuts straight through its object along one axis, which suits a wall but not a box: on a trailer a hit on the roof would
// cut a slot across it. So a vehicle gets one panel per side (left, right, front, back, roof; never the underside), each
// over the triangles of that side only, and each cut along its own axis.
//
// A triangle belongs to a side by its normal's main axis and the half of the vehicle its centre is in, and only when it
// lies near the vehicle's outside on that axis (within a quarter of the vehicle's size there, at least 30 units): seats
// and the far wall's inside stay out. Example: a 1048 x 280 x 299 trailer (x long): its left wall's skin (normal -y,
// y = -163) and the inside of that wall (normal +y, y = -160) are side "-y"; its roof is "+z"; its floor and chassis
// stay as they are.
#pragma once
#include "cut.h"
#include "rules.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace nvd {

struct ShellSide
{
    int slot = 0;     // axis * 2 + (1: the plus half)
    Frame f;          // k: the side's axis; lo/hi: its triangles' bounds (at least kShellMinThick deep)
    float area = 0;   // its triangles' area (units^2)
};

struct Shell
{
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};  // the vehicle's bounds (root space)
    std::vector<ShellSide> sides;
    int side[6] = {-1, -1, -1, -1, -1, -1};      // slot -> side index (-1: none)
    // nv-visuals patch 17: a vehicle's floor as a side of its own (index, or -1), taking the horizontal triangles whose
    // middle is between floorLo and floorHi (the creator, 19 Dec: grenades on a mobile home's floor made no hole)
    int floor = -1;
    float floorLo = 0, floorHi = 0;
    // nv-visuals patch 17: a triangle of no side that lies inside a side's slab goes with that side (a picket fence's
    // board edges, which face along the fence: the creator, 19 Dec, "you can see their outline ... not being destroyed")
    bool claimEdges = false;
};

constexpr float kEdgeMargin = 1.f;  // units: how far outside a side's slab an edge triangle's middle may be

constexpr float kShellMinDepth = 30.f;   // units: how far in from the outside a side's triangles may lie, at least
constexpr float kShellDepthShare = 0.25f;  // ... or this share of the vehicle's size on that axis
constexpr float kShellMinShare = 0.05f;  // a side needs this share of the largest side's area
constexpr float kShellMinThick = 4.f;    // a side's slab is at least this deep (single-surface skins have none)
constexpr int kShellMaxSquares = 60000;  // squares per side at most (a 42 x 14 m face)

// The slot a triangle goes in, or -1 (the underside, near-diagonal or inside the vehicle).
inline int ShellSlot(const float* A, const float* B, const float* C, const float* lo, const float* hi, float* area = nullptr)
{
    float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (area)
        *area = 0.5f * nl;
    if (nl < 1e-6f)
        return -1;
    int a = 0;
    for (int k = 1; k < 3; ++k)
        if (std::fabs(n[k]) > std::fabs(n[a]))
            a = k;
    const float c = (A[a] + B[a] + C[a]) / 3.f, mid = 0.5f * (lo[a] + hi[a]);
    const bool plus = c >= mid;
    if (a == 2 && !plus)
        return -1;  // the underside: nobody shoots it, and the floor's top faces sit there too
    const float depth = std::max(kShellMinDepth, kShellDepthShare * (hi[a] - lo[a]));
    if (plus ? c < hi[a] - depth : c > lo[a] + depth)
        return -1;
    return a * 2 + (plus ? 1 : 0);
}

// nv-visuals patch 17: a horizontal triangle whose middle is in lo..hi (on the z axis): a vehicle floor's.
inline bool FloorTri(const float* A, const float* B, const float* C, float lo, float hi)
{
    const float h = (A[2] + B[2] + C[2]) / 3.f;
    if (h < lo || h > hi)
        return false;
    float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return nl > 1e-6f && std::fabs(n[2]) >= 0.95f * nl;
}

// The sides of a vehicle whose shapes are meshes (root space) inside lo..hi.
inline Shell FindShell(const std::vector<const Mesh*>& meshes, const float* lo, const float* hi)
{
    Shell sh;
    std::copy(lo, lo + 3, sh.lo);
    std::copy(hi, hi + 3, sh.hi);
    float area[6] = {0, 0, 0, 0, 0, 0}, slo[6][3], shi[6][3];
    for (int s = 0; s < 6; ++s)
        for (int k = 0; k < 3; ++k)
            slo[s][k] = 1e30f, shi[s][k] = -1e30f;
    for (const Mesh* m : meshes)
        for (size_t t = 0; t + 2 < m->idx.size(); t += 3)
        {
            const float *A = m->v[m->idx[t]].p, *B = m->v[m->idx[t + 1]].p, *C = m->v[m->idx[t + 2]].p;
            float ar = 0;
            int s = ShellSlot(A, B, C, lo, hi, &ar);
            if (s < 0)
                continue;
            area[s] += ar;
            for (const float* P : {A, B, C})
                for (int k = 0; k < 3; ++k)
                    slo[s][k] = std::min(slo[s][k], P[k]), shi[s][k] = std::max(shi[s][k], P[k]);
        }
    const float best = *std::max_element(area, area + 6);
    if (best <= 0)
        return sh;
    for (int s = 0; s < 6; ++s)
    {
        if (area[s] < kShellMinShare * best)
            continue;
        ShellSide sd;
        sd.slot = s;
        sd.area = area[s];
        Frame& f = sd.f;
        f.k = s / 2, f.u = (f.k + 1) % 3, f.v = (f.k + 2) % 3;
        std::copy(slo[s], slo[s] + 3, f.lo);
        std::copy(shi[s], shi[s] + 3, f.hi);
        if (f.hi[f.k] - f.lo[f.k] < kShellMinThick)
        {
            const float c = 0.5f * (f.lo[f.k] + f.hi[f.k]);
            f.lo[f.k] = c - 0.5f * kShellMinThick, f.hi[f.k] = c + 0.5f * kShellMinThick;
        }
        const float eu = f.hi[f.u] - f.lo[f.u], ev = f.hi[f.v] - f.lo[f.v];
        if (eu < 3 * kCell || ev < 3 * kCell || (eu / kCell + 1) * (ev / kCell + 1) > kShellMaxSquares)
            continue;
        sh.side[s] = (int)sh.sides.size();
        sh.sides.push_back(sd);
    }
    return sh;
}

// Appends src's triangles to dst (same vertex layout: two parts of one shape).
inline void AppendMesh(Mesh& dst, const Mesh& src)
{
    if (src.idx.empty())
        return;
    if (dst.idx.empty() && dst.v.empty())
        dst.hasN = src.hasN, dst.hasUV = src.hasUV, dst.hasC = src.hasC, dst.hasTB = src.hasTB;
    const uint32_t base = (uint32_t)dst.v.size();
    dst.v.insert(dst.v.end(), src.v.begin(), src.v.end());
    dst.idx.reserve(dst.idx.size() + src.idx.size());
    for (uint32_t i : src.idx)
        dst.idx.push_back(base + i);
}

// nv-visuals patch 17: the side whose slab (its bounds, kEdgeMargin wider) holds a triangle's middle: the thinnest
// such slab, then the one whose mid-plane is nearest; sh.sides.size() if none. A board's edge on a fence wall, and the
// top of its rail, sit inside that wall's slab (the top would otherwise go with the roof-like "+z" side of the caps and
// stay floating when the wall below is shot away).
inline bool InSlab(const Frame& f, const float* c)
{
    for (int k = 0; k < 3; ++k)
        if (c[k] < f.lo[k] - kEdgeMargin || c[k] > f.hi[k] + kEdgeMargin)
            return false;
    return true;
}

inline int EdgeSide(const Shell& sh, const float* A, const float* B, const float* C)
{
    const float c[3] = {(A[0] + B[0] + C[0]) / 3.f, (A[1] + B[1] + C[1]) / 3.f, (A[2] + B[2] + C[2]) / 3.f};
    int best = (int)sh.sides.size();
    float bt = 1e30f, bd = 1e30f;
    for (size_t s = 0; s < sh.sides.size(); ++s)
    {
        if ((int)s == sh.floor)
            continue;
        const Frame& f = sh.sides[s].f;
        if (!InSlab(f, c))
            continue;
        const float t = f.Thick(), d = std::fabs(c[f.k] - 0.5f * (f.lo[f.k] + f.hi[f.k]));
        if (t < bt - 0.5f || (t <= bt + 0.5f && d < bd))
            bt = t, bd = d, best = (int)s;
    }
    return best;
}

// nv-visuals patch 17: with claimEdges, a triangle moves to the thinnest slab holding it unless its own side is about
// as thin (a crate's lid keeps its top; a fence's "+z" caps go with their wall).
inline int ClaimedSide(const Shell& sh, int part, const float* A, const float* B, const float* C)
{
    const int e = EdgeSide(sh, A, B, C);
    if (e >= (int)sh.sides.size() || e == part)
        return part;
    if (part < (int)sh.sides.size())
    {
        const float c[3] = {(A[0] + B[0] + C[0]) / 3.f, (A[1] + B[1] + C[1]) / 3.f, (A[2] + B[2] + C[2]) / 3.f};
        const Frame& f = sh.sides[part].f;
        if (InSlab(f, c) && f.Thick() <= 1.5f * sh.sides[e].f.Thick())
            return part;
    }
    return e;
}

// One shape's triangles by side (sides[i]: side i's, in the shell's order) and the rest. Vertices are copied per part.
inline void SplitShell(const Mesh& m, const Shell& sh, std::vector<Mesh>& sides, Mesh& rest)
{
    sides.assign(sh.sides.size(), Mesh());
    rest = Mesh();
    auto flags = [&](Mesh& x) { x.hasN = m.hasN, x.hasUV = m.hasUV, x.hasC = m.hasC, x.hasTB = m.hasTB; };
    for (Mesh& x : sides)
        flags(x);
    flags(rest);
    std::vector<uint32_t> remap(m.v.size() * (sh.sides.size() + 1), ~0u);
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        const uint32_t ia = m.idx[t], ib = m.idx[t + 1], ic = m.idx[t + 2];
        int s = ShellSlot(m.v[ia].p, m.v[ib].p, m.v[ic].p, sh.lo, sh.hi);
        int part = s >= 0 && sh.side[s] >= 0 ? sh.side[s] : (int)sh.sides.size();
        if (s < 0 && sh.floor >= 0 && FloorTri(m.v[ia].p, m.v[ib].p, m.v[ic].p, sh.floorLo, sh.floorHi))
            part = sh.floor;  // nv-visuals patch 17
        if (sh.claimEdges && part != sh.floor)
            part = ClaimedSide(sh, part, m.v[ia].p, m.v[ib].p, m.v[ic].p);
        Mesh& out = part < (int)sh.sides.size() ? sides[part] : rest;
        for (uint32_t i : {ia, ib, ic})
        {
            uint32_t& r = remap[(size_t)part * m.v.size() + i];
            if (r == ~0u)
                r = (uint32_t)out.v.size(), out.v.push_back(m.v[i]);
            out.idx.push_back(r);
        }
    }
}

}  // namespace nvd
