// Q26 stretch goal (21 Dec 2026, the creator: "hitting metal allows us to dent it inwards ... I have a sledgehammer, a
// normal one. I hit it once, I dent it inwards. I hit it again, maybe I dent it inwards a little more. I hit it one more
// time, I dent it inwards once more, and then it falls off of whatever it's on once it runs out of health"): a swing at a
// metal sheet (a shack's sheets, an RV's panels: Board::sheet on a solid Planks) dents it where it lands.
//
// A dent is a round hollow in the board's own space: centre (u, v), radius r, depth along its thin axis (into the
// board, the way the swing went). A swing within kDentMerge of a dent's radius deepens that dent (and widens it a
// little) instead of making a new one. When the board is rebuilt, its triangles over a dent are split until their edges
// are no longer than a quarter of its radius (each edge's middle shared, so neighbours meet), then each vertex is moved
// in by depth x (1 - (d/r)^2)^2 and its normal tilted by the hollow's slope, so the light shows it. Beyond the radius
// nothing moves, so a triangle left whole at the edge meets its split neighbour without a crack.
// Plain C++, host-tested (tests/test_core.cpp).
#pragma once
#include "cut.h"
#include <unordered_map>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace nvd
{

struct Dent
{
    float u = 0, v = 0, r = 0, depth = 0;  // board space (kBoardScale per unit); depth along the thin axis, signed
};

constexpr float kDentMerge = 0.6f;     // a swing within this share of a dent's radius deepens it
constexpr int kMaxDents = 12;          // per board: past this, a new swing deepens the nearest dent
constexpr float kDentSplit = 0.3f;    // triangles over a dent are split to edges no longer than this share of its radius
constexpr float kDentCoarse = 0.8f;   // ... and none over a dent is longer than this share
constexpr float kDentError = 0.9f;    // how far (board units, 0.36 cm each) the surface may be from the hollow
constexpr float kDentSlope = 0.16f;   // and its slope (rise over run)
constexpr int kDentMaxTris = 20000;    // the split stops growing a board's mesh past this many triangles

// A swing's dent at (u, v) on a board: radius and depth step (board space, positive), dir: +1 or -1 along the thin axis.
// Returns the dent's index.
inline int AddDent(std::vector<Dent>& dents, float u, float v, float r, float step, float maxDepth, float dir)
{
    int best = -1;
    float bd = 1e30f;
    for (size_t i = 0; i < dents.size(); ++i)
    {
        const float d = std::hypot(dents[i].u - u, dents[i].v - v);
        if (d < bd)
            bd = d, best = (int)i;
    }
    if (best >= 0 && (bd <= kDentMerge * dents[(size_t)best].r || (int)dents.size() >= kMaxDents))
    {
        Dent& d = dents[(size_t)best];
        const float sgn = d.depth < 0 ? -1.f : 1.f;
        d.depth = sgn * std::min(maxDepth, std::fabs(d.depth) + step);
        d.r = std::min(d.r * 1.12f, 2.f * r);
        return best;
    }
    Dent d;
    d.u = u, d.v = v, d.r = r, d.depth = dir * std::min(step, maxDepth);
    dents.push_back(d);
    return (int)dents.size() - 1;
}

// Q29 (21 Dec, the creator: "it is still kind of Looney Tunes in terms of how it looks whenever a sheet of metal gets
// taken off of the RV"): a sheet knocked off is folded over the hit, its ends left behind, with creases and one corner
// curled; it left as the flat, ruler-cut rectangle it stood as. Board space, along the thin axis.
struct Bend
{
    float u = 0, v = 0;       // where it was struck
    float du = 1, dv = 0;     // unit, across the fold line
    float half = 1;           // the longest way from the hit to an end, along (du, dv)
    float amp = 0;            // how far the far end is left behind (signed, thin axis); 0: flat
    float cu = 0, cv = 0, cr = 1;  // the curled corner and its reach
    float ph = 0;             // the creases' phase
    bool On() const { return amp != 0; }
};

namespace dent_detail
{
inline float BendOffset(const Bend& b, float u, float v)
{
    const float x = ((u - b.u) * b.du + (v - b.v) * b.dv) / b.half, y = ((v - b.v) * b.du - (u - b.u) * b.dv) / b.half;
    const float e = 0.12f;  // the fold's own radius (share of half)
    float z = b.amp * (std::sqrt(x * x + e * e) - e);
    z += 0.10f * std::fabs(b.amp) * (std::sin(7.f * x + 2.3f * y + b.ph) + 0.6f * std::sin(-4.1f * x + 8.7f * y + 1.7f * b.ph));
    const float c = 1.f - std::hypot(u - b.cu, v - b.cv) / b.cr;
    if (c > 0)
        z += 0.9f * b.amp * c * c;
    return z;
}
}  // namespace dent_detail

inline Mesh BendMesh(const Mesh& m, const Bend& b);

namespace dent_detail
{
// The hollow's offset along the thin axis at (u, v) and its slope (du, dv), summed over the dents.
inline float Offset(const std::vector<Dent>& dents, float u, float v, float* slope)
{
    float z = 0;
    slope[0] = slope[1] = 0;
    for (const Dent& d : dents)
    {
        const float du = u - d.u, dv = v - d.v, rr = d.r * d.r, q = (du * du + dv * dv) / rr;
        if (q >= 1.f)
            continue;
        const float w = (1 - q) * (1 - q);
        z += d.depth * w;
        const float g = d.depth * -4.f * (1 - q) / rr;  // d/du of depth (1 - q)^2 is depth 2 (1 - q) (-2 du / rr)
        slope[0] += g * du, slope[1] += g * dv;
    }
    return z;
}

// Must the edge a-b be halved for the dents to show? Asked of the edge alone, so both triangles on it answer the same and
// share its middle: no gap opens between them. 22 Dec: only where the hollow bends away from it. Before, every triangle
// near a dent was cut to edges of kDentSplit of its radius, however shallow the dent: 140 triangles of a trailer's panel
// became 3,800, and its lips, one an edge, 1,800 more.
inline bool Halve(const std::vector<Dent>& dents, const Vtx& a, const Vtx& b)
{
    const float ex = b.p[0] - a.p[0], ey = b.p[1] - a.p[1], l2 = ex * ex + ey * ey, len = std::sqrt(l2);
    bool close = false, may = false;
    for (const Dent& d : dents)
    {
        const float t = l2 > 1e-9f ? std::min(1.f, std::max(0.f, ((d.u - a.p[0]) * ex + (d.v - a.p[1]) * ey) / l2)) : 0.f;
        const float gap = std::hypot(a.p[0] + t * ex - d.u, a.p[1] + t * ey - d.v);
        if (gap < d.r && len > kDentSplit * d.r)
            may = true;
        if (len > kDentCoarse * d.r && gap < d.r + len)  // (a triangle round a dent that none of its edges meets)
            close = true;
    }
    if (close || !may)
        return close;
    float s0[2], s1[2], sm[2];
    const float za = Offset(dents, a.p[0], a.p[1], s0), zb = Offset(dents, b.p[0], b.p[1], s1);
    for (float t : {0.25f, 0.5f, 0.75f})
    {
        const float z = Offset(dents, a.p[0] + t * ex, a.p[1] + t * ey, sm);
        if (std::fabs(z - (za + t * (zb - za))) > kDentError)
            return true;
        // and where its slope, which the light shows, is not what the two ends say
        for (int k = 0; k < 2; ++k)
            if (std::fabs(sm[k] - (s0[k] + t * (s1[k] - s0[k]))) > kDentSlope)
                return true;
    }
    return false;
}

inline void Unit(float* x)
{
    const float l = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    if (l > 1e-9f)
        x[0] /= l, x[1] /= l, x[2] /= l;
}
}  // namespace dent_detail

// A board-space mesh (u = x, v = y, thin axis = z) with its dents pressed in.
inline Mesh DentMesh(const Mesh& m, const std::vector<Dent>& dents)
{
    using namespace dent_detail;
    if (dents.empty() || m.idx.empty())
        return m;
    Mesh o;
    o.hasN = m.hasN, o.hasUV = m.hasUV, o.hasC = m.hasC, o.hasTB = m.hasTB;
    o.v = m.v;
    // Halved in rounds: the edges that must be, and in every triangle with one its longest too, until that holds all over
    // (Rivara's rule: no slivers); then each triangle at its longest edge first. Edges go by where their ends are, not by
    // their vertices: both sides of a texture seam, and a sheet's front and back, are halved alike, so nothing gapes.
    std::map<std::array<int, 3>, uint32_t> places;
    std::vector<uint32_t> at;
    auto place = [&](const Vtx& v) {
        return places.emplace(std::array<int, 3>{(int)std::lround(v.p[0] * 32), (int)std::lround(v.p[1] * 32), (int)std::lround(v.p[2] * 32)}, (uint32_t)places.size()).first->second;
    };
    for (const Vtx& v : o.v)
        at.push_back(place(v));
    std::unordered_map<uint64_t, uint32_t> mids;  // of two vertices: their middle's
    auto mid = [&](uint32_t a, uint32_t b) {
        const auto it = mids.emplace((uint64_t)std::min(a, b) << 32 | std::max(a, b), (uint32_t)o.v.size());
        if (it.second)
        {
            const Vtx m2 = Lerp(o.v[a], o.v[b], 0.5f);
            o.v.push_back(m2), at.push_back(place(m2));
        }
        return it.first->second;
    };
    std::vector<uint32_t> out(m.idx), next;
    std::unordered_map<uint64_t, uint8_t> cut;  // an edge (its two places): 1 left, 2 halved this round
    auto edge = [&](uint32_t a, uint32_t b) -> uint8_t& {
        const uint32_t x = at[a], y = at[b];
        const auto it = cut.emplace((uint64_t)std::min(x, y) << 32 | std::max(x, y), (uint8_t)1);
        if (it.second && x != y && Halve(dents, x < y ? o.v[a] : o.v[b], x < y ? o.v[b] : o.v[a]))
            it.first->second = 2;
        return it.first->second;
    };
    for (int round = 0; round < 16; ++round)
    {
        cut.clear();
        const size_t nt = out.size() / 3;
        std::vector<uint8_t> longest(nt, 0);
        bool any = false;
        for (size_t t = 0; t < nt; ++t)
        {
            const uint32_t* q = &out[3 * t];
            float most = -1.f;
            for (int k = 0; k < 3; ++k)
            {
                const Vtx &x = o.v[q[k]], &y = o.v[q[(k + 1) % 3]];
                const float l = std::hypot(x.p[0] - y.p[0], x.p[1] - y.p[1]);
                if (l > most)
                    most = l, longest[t] = (uint8_t)k;
                any |= edge(q[k], q[(k + 1) % 3]) == 2;
            }
        }
        if (!any || nt > (size_t)kDentMaxTris / 2)
            break;
        for (bool more = true; more;)
        {
            more = false;
            for (size_t t = 0; t < nt; ++t)
            {
                const uint32_t* q = &out[3 * t];
                uint8_t& l = edge(q[longest[t]], q[(longest[t] + 1) % 3]);
                if (l != 2 && (edge(q[0], q[1]) == 2 || edge(q[1], q[2]) == 2 || edge(q[2], q[0]) == 2))
                    l = 2, more = true;
            }
        }
        next.clear();
        for (size_t t = 0; t < nt; ++t)
        {
            const uint32_t a = out[3 * t + longest[t]], b = out[3 * t + (longest[t] + 1u) % 3], c = out[3 * t + (longest[t] + 2u) % 3];
            if (edge(a, b) != 2)
            {
                next.insert(next.end(), {a, b, c});
                continue;
            }
            const bool bc = edge(b, c) == 2, ca = edge(c, a) == 2;
            const uint32_t m2 = mid(a, b);
            if (ca)
            {
                const uint32_t n = mid(c, a);
                next.insert(next.end(), {a, m2, n, n, m2, c});
            }
            else
                next.insert(next.end(), {a, m2, c});
            if (bc)
            {
                const uint32_t n = mid(b, c);
                next.insert(next.end(), {m2, b, n, m2, n, c});
            }
            else
                next.insert(next.end(), {m2, b, c});
        }
        out.swap(next);
    }
    o.idx = std::move(out);
    for (Vtx& v : o.v)
    {
        float s[2];
        const float z = Offset(dents, v.p[0], v.p[1], s);
        if (z == 0 && s[0] == 0 && s[1] == 0)
            continue;
        v.p[2] += z;
        // the surface z = z0 + h(u, v) faces (-hu, -hv, 1) on its +z side and the opposite on its -z side
        const float nz = v.n[2];
        v.n[0] -= nz * s[0], v.n[1] -= nz * s[1];
        Unit(v.n);
        for (float* t : {v.t, v.b})
        {
            const float d = t[0] * v.n[0] + t[1] * v.n[1] + t[2] * v.n[2];
            for (int k = 0; k < 3; ++k)
                t[k] -= d * v.n[k];
            Unit(t);
        }
    }
    return o;
}

// A board-space mesh folded by b: its long edges split (each middle shared), its vertices moved along the thin axis and
// their normals tilted with it.
inline Mesh BendMesh(const Mesh& m, const Bend& b)
{
    using namespace dent_detail;
    if (!b.On() || m.idx.empty())
        return m;
    Mesh o = m;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> mids;
    std::vector<uint32_t> work(m.idx.begin(), m.idx.end()), out;
    const float edge = std::max(20.f, 0.22f * b.half);
    while (!work.empty())
    {
        uint32_t t[3];
        for (int k = 2; k >= 0; --k)
            t[k] = work.back(), work.pop_back();
        int w = 0;
        float most = 0;
        for (int k = 0; k < 3; ++k)
        {
            const Vtx &x = o.v[t[k]], &y = o.v[t[(k + 1) % 3]];
            const float l = std::hypot(x.p[0] - y.p[0], x.p[1] - y.p[1]);
            if (l > most)
                most = l, w = k;
        }
        if (most <= edge || (out.size() + work.size()) / 3 > (size_t)kDentMaxTris)
        {
            out.insert(out.end(), {t[0], t[1], t[2]});
            continue;
        }
        const uint32_t p = t[w], q = t[(w + 1) % 3], r = t[(w + 2) % 3];
        const auto key = std::make_pair(std::min(p, q), std::max(p, q));
        auto it = mids.find(key);
        if (it == mids.end())
        {
            o.v.push_back(Lerp(o.v[p], o.v[q], 0.5f));
            it = mids.emplace(key, (uint32_t)o.v.size() - 1).first;
        }
        work.insert(work.end(), {p, it->second, r, it->second, q, r});
    }
    o.idx = std::move(out);
    for (Vtx& v : o.v)
    {
        const float h = 1.f, z = BendOffset(b, v.p[0], v.p[1]);
        const float su = (BendOffset(b, v.p[0] + h, v.p[1]) - z) / h, sv = (BendOffset(b, v.p[0], v.p[1] + h) - z) / h;
        v.p[2] += z;
        const float nz = v.n[2];
        v.n[0] -= nz * su, v.n[1] -= nz * sv;
        Unit(v.n);
        for (float* t : {v.t, v.b})
        {
            const float d = t[0] * v.n[0] + t[1] * v.n[1] + t[2] * v.n[2];
            for (int k = 0; k < 3; ++k)
                t[k] -= d * v.n[k];
            Unit(t);
        }
    }
    return o;
}

}  // namespace nvd
