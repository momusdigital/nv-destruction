// nv-visuals patch 16 (the creator, 19 Dec: "anything that can be shot through should have potentially virtually
// unlimited number of holes ... I don't want to ever see a bullet hole be sort of consumed by a mesh").
//
// Tiles: a cut shape that grows big is drawn as several shapes. The game keeps each shape's vertex and triangle counts
// in 16 bits (65,535), and a stitched strip shape reaches that limit with about half as many triangles (the
// degenerate joins). Past it the mod merged round holes into open squares (on every side of a vehicle at once), so
// holes vanished and strips fell loose under small rounds.
//
// The cut itself is unchanged (it works triangle by triangle, its cache keeps each triangle's pieces); its result is
// split here. Every triangle of a record (a panel, a vehicle's side) lies in one tile of kTileCells x kTileCells
// squares of that record's grid (by its centre: the cut dices touched triangles along the grid, so pieces near holes
// never cross a tile's edge). A tile reached by a hole or an opening is a shape of its own; every other triangle stays
// on the shape itself (the base). A tile still too big is split in four, down to one square. Each tile's triangles are
// fingerprinted, so a hit re-writes only the tiles whose triangles changed: smaller writes in the frame and smaller
// meshes for New Vegas RTX to build. No tile ever reaches the limit, so no hole is ever merged away.
#pragma once
#include "cut.h"
#include "record.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace nvd {

constexpr int kTileShift = 4;               // a level-0 tile is 1 << kTileShift squares across (16: 112 units, 1.6 m)
constexpr int kTileCells = 1 << kTileShift;
constexpr int kTileLevels = kTileShift + 1;  // 16, 8, 4, 2, 1 squares
constexpr size_t kTileMaxVerts = 60000;     // a tile past these is split (the game's limit is 65,535)
constexpr size_t kTileMaxTris = 60000;
constexpr size_t kTileAtTris = 16000;       // a cut shape is split into tiles from this many triangles on

// A tile's key: the record (0: a panel's own or a vehicle's side 0, s: side s), the level, the tile's column and row.
// Key 0 is the base (the shape itself).
inline int64_t TileKey(int rec, int level, int a, int b)
{
    return ((int64_t)(rec + 1) << 48) | ((int64_t)level << 44) | ((int64_t)(a & 0x3FFFFF) << 22) | (int64_t)(b & 0x3FFFFF);
}
inline int TileKeyLevel(int64_t k) { return (int)((k >> 44) & 0xF); }

// A record's square (i, j) holding a point (clamped to the grid)
inline void SquareOf(const Record& r, float u, float v, int& i, int& j)
{
    i = (int)std::floor((u - r.u0) / kCell), j = (int)std::floor((v - r.v0) / kCell);
    i = std::max(0, std::min(r.nu - 1, i)), j = std::max(0, std::min(r.nv - 1, j));
}

// The level-0 tiles an outline reaches (with a margin for rims and ragged teeth)
inline void MarkTiles(const Record& r, const Outline& o, std::set<std::pair<int, int>>& out, float margin = 1.f)
{
    if (o.N() < 3 || r.nu <= 0 || r.nv <= 0)
        return;
    float ulo = 1e30f, vlo = 1e30f, uhi = -1e30f, vhi = -1e30f;
    for (size_t k = 0; k < o.N(); ++k)
        ulo = std::min(ulo, o.u[k]), uhi = std::max(uhi, o.u[k]), vlo = std::min(vlo, o.v[k]), vhi = std::max(vhi, o.v[k]);
    const float span = kTileCells * kCell;
    const float gu1 = r.u0 + r.nu * kCell, gv1 = r.v0 + r.nv * kCell;
    if (uhi + margin < r.u0 || vhi + margin < r.v0 || ulo - margin > gu1 || vlo - margin > gv1)
        return;
    const int na = (r.nu + kTileCells - 1) / kTileCells, nb = (r.nv + kTileCells - 1) / kTileCells;
    int a0 = (int)std::floor((ulo - margin - r.u0) / span), a1 = (int)std::floor((uhi + margin - r.u0) / span);
    int b0 = (int)std::floor((vlo - margin - r.v0) / span), b1 = (int)std::floor((vhi + margin - r.v0) / span);
    a0 = std::max(0, a0), b0 = std::max(0, b0), a1 = std::min(na - 1, a1), b1 = std::min(nb - 1, b1);
    for (int a = a0; a <= a1; ++a)
        for (int b = b0; b <= b1; ++b)
            out.insert({a, b});
}

// Which record a run of the cut's triangles came from: triangles [from, the next run's from) of record rec (-1: none,
// the triangles of no side; 0..: a vehicle's side, or 0 for a panel's own record)
struct TriRange
{
    size_t from = 0;
    int rec = -1;
};

struct TileMesh
{
    int64_t key = 0;
    Mesh m;
    uint64_t hash = 0;
};

inline uint64_t MeshHash(const Mesh& m)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint32_t* w = (const uint32_t*)p;
        for (size_t k = 0; k < n / 4; ++k)
            h = (h ^ w[k]) * 1099511628211ull;
    };
    for (const Vtx& x : m.v)
    {
        mix(x.p, 12);
        if (m.hasN)
            mix(x.n, 12);
        if (m.hasUV)
            mix(x.uv, 8);
        if (m.hasC)
            mix(x.c, 16);
    }
    if (!m.idx.empty())
        mix(m.idx.data(), m.idx.size() * 4);
    return h ^ ((uint64_t)m.v.size() << 1) ^ ((uint64_t)m.idx.size() << 33);
}

// Does a mesh fit one shape (strips: its stitched triangle count, from the caller's stitch)
template <class StitchFn> bool FitsShape(const Mesh& m, bool strips, StitchFn stitch)
{
    if (m.v.size() > kTileMaxVerts || m.idx.size() / 3 > kTileMaxTris)
        return false;
    // a stitched strip holds at most about 6 strip triangles per real one (3 indices and 3 for the joins): small tiles
    // need no stitching to know they fit
    return !strips || m.idx.size() / 3 * 6 <= kTileMaxTris || stitch(m.idx) <= kTileMaxTris;
}

// The cut split into tiles, in key order (key 0, the base, first and always there). recs[k]: record k (nullptr: none);
// touched[k]: the level-0 tiles of record k reached by an outline. A tile that doesn't fit splits in four, down to
// single squares; the base, when it doesn't fit, gives each of its record triangles' level-0 tiles a shape of their own.
// overflow: something couldn't be split small enough (it is returned as it is; writing it fails, nothing is merged).
template <class StitchFn>
std::vector<TileMesh> SplitTiles(const Mesh& out, const std::vector<TriRange>& ranges, const std::vector<const Record*>& recs,
                                 const std::vector<std::set<std::pair<int, int>>>& touched, bool strips, StitchFn stitch,
                                 bool* overflow = nullptr)
{
    const size_t nt = out.idx.size() / 3;
    std::vector<int> trec(nt, -1), ti(nt, 0), tj(nt, 0);
    size_t rg = 0;
    for (size_t t = 0; t < nt; ++t)
    {
        while (rg + 1 < ranges.size() && ranges[rg + 1].from <= t)
            ++rg;
        const int rec = ranges.empty() ? -1 : ranges[rg].rec;
        if (rec < 0 || rec >= (int)recs.size() || !recs[rec])
            continue;
        const Record& r = *recs[rec];
        const Vtx &A = out.v[out.idx[t * 3]], &B = out.v[out.idx[t * 3 + 1]], &C = out.v[out.idx[t * 3 + 2]];
        const float u = (A.p[r.f.u] + B.p[r.f.u] + C.p[r.f.u]) / 3.f, v = (A.p[r.f.v] + B.p[r.f.v] + C.p[r.f.v]) / 3.f;
        trec[t] = rec;
        SquareOf(r, u, v, ti[t], tj[t]);
    }
    auto keyAt = [&](size_t t, int level) {
        const int shift = kTileShift - level;
        return TileKey(trec[t], level, ti[t] >> shift, tj[t] >> shift);
    };
    std::vector<int64_t> key(nt, 0);
    for (size_t t = 0; t < nt; ++t)
        if (trec[t] >= 0 && trec[t] < (int)touched.size() && touched[trec[t]].count({ti[t] >> kTileShift, tj[t] >> kTileShift}))
            key[t] = keyAt(t, 0);
    auto build = [&](const std::vector<size_t>& tris) {
        Mesh m;
        m.hasN = out.hasN, m.hasUV = out.hasUV, m.hasC = out.hasC, m.hasTB = out.hasTB;
        std::vector<uint32_t> remap(out.v.size(), ~0u);
        m.idx.reserve(tris.size() * 3);
        for (size_t t : tris)
            for (int c = 0; c < 3; ++c)
            {
                const uint32_t i = out.idx[t * 3 + c];
                if (remap[i] == ~0u)
                    remap[i] = (uint32_t)m.v.size(), m.v.push_back(out.v[i]);
                m.idx.push_back(remap[i]);
            }
        return m;
    };
    std::map<int64_t, std::vector<size_t>> groups;
    groups[0];  // the base, empty or not
    for (size_t t = 0; t < nt; ++t)
        groups[key[t]].push_back(t);
    std::vector<TileMesh> res;
    std::vector<std::pair<int64_t, std::vector<size_t>>> todo(groups.begin(), groups.end());
    auto keep = [&](int64_t k, Mesh&& m) {
        TileMesh tm;
        tm.key = k, tm.m = std::move(m), tm.hash = MeshHash(tm.m);
        res.push_back(std::move(tm));
    };
    while (!todo.empty())
    {
        auto g = std::move(todo.back());
        todo.pop_back();
        Mesh m = build(g.second);
        if (FitsShape(m, strips, stitch))
        {
            keep(g.first, std::move(m));
            continue;
        }
        // too big: the base's record triangles go to their level-0 tiles, a tile to its four quarters
        const int level = g.first == 0 ? -1 : TileKeyLevel(g.first);
        std::map<int64_t, std::vector<size_t>> sub;
        if (level + 1 < kTileLevels)
            for (size_t t : g.second)
                sub[trec[t] >= 0 ? keyAt(t, level + 1) : 0].push_back(t);
        if (sub.size() <= 1 && (sub.empty() || sub.begin()->first == g.first))
        {
            if (overflow)
                *overflow = true;
            keep(g.first, std::move(m));
            continue;
        }
        if (g.first == 0 && !sub.count(0))
            keep(0, Mesh());  // the base keeps its place (empty)
        for (auto& s : sub)
            todo.push_back(std::move(s));
    }
    std::sort(res.begin(), res.end(), [](const TileMesh& a, const TileMesh& b) { return a.key < b.key; });
    return res;
}

}  // namespace nvd
