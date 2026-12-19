// NV Destruction: the cutter (DESIGN.md 2, tech/build.md 3). Plain C++, no game code: host-tested by tests/test_cut.cpp.
//
// A mesh is cut by convex solids: each triangle loses the part inside each solid. Panels are cut by prisms through their
// thin axis (a round hole is an 8-sided prism, an open grid square a box), lumps by ragged convex bites. Openings get a
// rim (panels) or a cavity (lumps) that takes its texture from the object's own surface (the creator, 13 Dec: "shares
// the same texture as the material on its outside").
//
// Example: a plank wall 2 m wide, 1 m high and 4 cm thick, hit by a 5.56 round. The hole is an 8-sided prism of radius
// 0.75 cm through the wall's thin axis; the front and back faces lose an octagon each; a rim of 8 quads joins them.
#pragma once
#include <chrono>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace nvd {

struct Vtx
{
    float p[3] = {0, 0, 0};    // position
    float n[3] = {0, 0, 1};    // normal
    float uv[2] = {0, 0};
    float c[4] = {1, 1, 1, 1}; // vertex colour
    float t[3] = {1, 0, 0};    // tangent (the game's second normal block)
    float b[3] = {0, 1, 0};    // bitangent (the third)
};

inline Vtx Lerp(const Vtx& a, const Vtx& b, float s)
{
    Vtx r;
    const float* fa = &a.p[0];
    const float* fb = &b.p[0];
    float* fr = &r.p[0];
    for (int i = 0; i < 18; ++i)
        fr[i] = fa[i] + (fb[i] - fa[i]) * s;
    return r;
}

struct Mesh
{
    std::vector<Vtx> v;
    std::vector<uint32_t> idx;  // triangles
    bool hasN = true, hasUV = true, hasC = false, hasTB = false;
    size_t Tris() const { return idx.size() / 3; }
};

struct Plane
{
    float n[3];
    float d;  // inside: n . p <= d
    float Side(const float* p) const { return n[0] * p[0] + n[1] * p[1] + n[2] * p[2] - d; }
};

struct Convex
{
    std::vector<Plane> planes;
    float lo[3] = {-1e30f, -1e30f, -1e30f}, hi[3] = {1e30f, 1e30f, 1e30f};  // a box around it (may be loose)
    bool Contains(const float* p, float eps = 0) const
    {
        for (const Plane& pl : planes)
            if (pl.Side(p) > eps)
                return false;
        return true;
    }
};

typedef std::vector<Vtx> Poly;  // convex, in order

// Keeps the part of poly on the inside (keepInside) or the outside of the plane.
inline Poly Clip(const Poly& in, const Plane& pl, bool keepInside)
{
    Poly out;
    const size_t n = in.size();
    if (!n)
        return out;
    out.reserve(n + 2);
    const float sg = keepInside ? 1.f : -1.f;
    for (size_t i = 0; i < n; ++i)
    {
        const Vtx& a = in[i];
        const Vtx& b = in[(i + 1) % n];
        float da = sg * pl.Side(a.p), db = sg * pl.Side(b.p);
        bool ia = da <= 0, ib = db <= 0;
        if (ia)
            out.push_back(a);
        if (ia != ib)
        {
            float s = da / (da - db);
            out.push_back(Lerp(a, b, s));
        }
    }
    return out;
}

inline float Area3(const Poly& p)
{
    float ax = 0, ay = 0, az = 0;
    for (size_t i = 1; i + 1 < p.size(); ++i)
    {
        float e1[3] = {p[i].p[0] - p[0].p[0], p[i].p[1] - p[0].p[1], p[i].p[2] - p[0].p[2]};
        float e2[3] = {p[i + 1].p[0] - p[0].p[0], p[i + 1].p[1] - p[0].p[1], p[i + 1].p[2] - p[0].p[2]};
        ax += e1[1] * e2[2] - e1[2] * e2[1];
        ay += e1[2] * e2[0] - e1[0] * e2[2];
        az += e1[0] * e2[1] - e1[1] * e2[0];
    }
    return 0.5f * std::sqrt(ax * ax + ay * ay + az * az);
}

// poly minus a convex solid: the pieces outside it (each convex). Piece i lies outside plane i and inside planes 0..i-1.
inline void Subtract(const Poly& poly, const Convex& cv, std::vector<Poly>& out)
{
    Poly inside = poly;
    for (const Plane& pl : cv.planes)
    {
        Poly o = Clip(inside, pl, false);
        if (o.size() >= 3)
            out.push_back(std::move(o));
        inside = Clip(inside, pl, true);
        if (inside.size() < 3)
            return;
    }
}

inline bool BoxesOverlap(const float* alo, const float* ahi, const float* blo, const float* bhi)
{
    for (int k = 0; k < 3; ++k)
        if (ahi[k] < blo[k] || bhi[k] < alo[k])
            return false;
    return true;
}

// Builds an output mesh with shared vertices where they are bit-identical.
struct MeshBuilder
{
    Mesh m;
    // vertices by their bytes: an open-addressing table of indices into m.v (compared in full)
    std::vector<uint32_t> table;
    static uint64_t Hash(const Vtx& v)
    {
        const uint32_t* w = (const uint32_t*)&v;
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < sizeof(Vtx) / 4; ++i)
            h = (h ^ w[i]) * 1099511628211ull;
        return h ^ (h >> 29);
    }
    // (Re)builds the table for every vertex in m.v, with room to spare.
    void Grow()
    {
        size_t n = 4096;
        while (n < (m.v.size() + 1) * 4)
            n *= 2;
        table.assign(n, 0xFFFFFFFFu);
        for (uint32_t i = 0; i < (uint32_t)m.v.size(); ++i)
            Place(i);
    }
    void Place(uint32_t i)
    {
        size_t mask = table.size() - 1, k = (size_t)Hash(m.v[i]) & mask;
        while (table[k] != 0xFFFFFFFFu)
            k = (k + 1) & mask;
        table[k] = i;
    }
    uint32_t Add(const Vtx& v)
    {
        if ((m.v.size() + 1) * 2 > table.size())
            Grow();
        size_t mask = table.size() - 1, k = (size_t)Hash(v) & mask;
        while (table[k] != 0xFFFFFFFFu)
        {
            if (std::memcmp(&m.v[table[k]], &v, sizeof(Vtx)) == 0)
                return table[k];
            k = (k + 1) & mask;
        }
        uint32_t i = (uint32_t)m.v.size();
        m.v.push_back(v);
        table[k] = i;
        return i;
    }
    void Fan(const Poly& p, float minArea = 1e-6f)
    {
        if (p.size() < 3 || Area3(p) < minArea)
            return;
        uint32_t a = Add(p[0]);
        uint32_t prev = Add(p[1]);
        for (size_t i = 2; i < p.size(); ++i)
        {
            uint32_t c = Add(p[i]);
            m.idx.push_back(a);
            m.idx.push_back(prev);
            m.idx.push_back(c);
            prev = c;
        }
    }
};

// Every triangle of src minus every solid. Triangles touching no solid's box are copied as they are.
// A grid across a panel (its frame's u and v axes, square size, origin): touched triangles are split along it first, so
// each hole cuts only the few pieces in its squares (lab 13 Dec: without it, 600 bullet holes in a barricade whose
// triangles span whole planks made 440,000 triangles).
struct Grid
{
    int u = -1, v = -1;
    float u0 = 0, v0 = 0, cell = 0;
};

inline void SplitAxis(std::vector<Poly>& pieces, int axis, float origin, float cell)
{
    std::vector<Poly> out;
    for (const Poly& p : pieces)
    {
        float lo = 1e30f, hi = -1e30f;
        for (const Vtx& v : p)
            lo = std::min(lo, v.p[axis]), hi = std::max(hi, v.p[axis]);
        int i0 = (int)std::floor((lo - origin) / cell) + 1, i1 = (int)std::ceil((hi - origin) / cell) - 1;
        if (i1 < i0)
        {
            out.push_back(p);
            continue;
        }
        Poly rest = p;
        for (int i = i0; i <= i1 && rest.size() >= 3; ++i)
        {
            Plane pl{};
            pl.n[axis] = 1, pl.d = origin + i * cell;
            Poly below = Clip(rest, pl, true);
            if (below.size() >= 3)
                out.push_back(std::move(below));
            rest = Clip(rest, pl, false);
        }
        if (rest.size() >= 3)
            out.push_back(std::move(rest));
    }
    pieces.swap(out);
}

// Each source triangle's cut pieces, kept between rebuilds with a signature of the solids that overlapped it: a new
// hole re-cuts only the triangles it touches (lab 13 Dec: cutting was 92% of a 13 ms rebuild).
struct CutCache
{
    std::vector<uint64_t> sig;
    std::vector<std::vector<Poly>> pieces;
};

inline uint64_t SolidSig(const Convex& cv, uint64_t h)
{
    const uint32_t* w = (const uint32_t*)cv.planes.data();
    size_t n = cv.planes.size() * sizeof(Plane) / 4;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ w[i]) * 1099511628211ull;
    return (h ^ 0x9E3779B97F4A7C15ull) * 1099511628211ull;
}

inline Mesh Cut(const Mesh& src, const std::vector<Convex>& solids, size_t* trisCut = nullptr, const Grid* grid = nullptr,
                CutCache* cache = nullptr)
{
    const size_t ntris = src.idx.size() / 3;
    if (cache && cache->sig.size() != ntris)
        cache->sig.assign(ntris, ~0ull), cache->pieces.assign(ntris, {});
    MeshBuilder mb;
    mb.m.hasN = src.hasN, mb.m.hasUV = src.hasUV, mb.m.hasC = src.hasC, mb.m.hasTB = src.hasTB;
    size_t cut = 0;
    for (size_t t = 0; t + 2 < src.idx.size(); t += 3)
    {
        const Vtx* tv[3] = {&src.v[src.idx[t]], &src.v[src.idx[t + 1]], &src.v[src.idx[t + 2]]};
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k)
        {
            lo[k] = std::min({tv[0]->p[k], tv[1]->p[k], tv[2]->p[k]});
            hi[k] = std::max({tv[0]->p[k], tv[1]->p[k], tv[2]->p[k]});
        }
        std::vector<Poly> pieces{Poly{*tv[0], *tv[1], *tv[2]}};
        bool touched = false;
        uint64_t sig = 1469598103934665603ull;
        for (const Convex& cv : solids)
            if (BoxesOverlap(lo, hi, cv.lo, cv.hi))
            {
                touched = true;
                if (!cache)
                    break;
                sig = SolidSig(cv, sig);
            }
        const size_t ti = t / 3;
        if (touched && cache && cache->sig[ti] == sig)
        {
            ++cut;
            for (const Poly& p : cache->pieces[ti])
                mb.Fan(p);
            continue;
        }
        if (touched && grid && grid->cell > 0)
        {
            SplitAxis(pieces, grid->u, grid->u0, grid->cell);
            SplitAxis(pieces, grid->v, grid->v0, grid->cell);
        }
        if (touched)
        {
            std::vector<Poly> done;
            for (Poly& piece : pieces)
            {
                float plo[3], phi[3];
                for (int k = 0; k < 3; ++k)
                    plo[k] = 1e30f, phi[k] = -1e30f;
                for (const Vtx& v : piece)
                    for (int k = 0; k < 3; ++k)
                        plo[k] = std::min(plo[k], v.p[k]), phi[k] = std::max(phi[k], v.p[k]);
                std::vector<Poly> cur{std::move(piece)};
                for (const Convex& cv : solids)
                {
                    if (!BoxesOverlap(plo, phi, cv.lo, cv.hi))
                        continue;
                    std::vector<Poly> next;
                    for (Poly& p : cur)
                    {
                        // each piece's own bounds: on a big face, earlier cuts leave many pieces, most nowhere near
                        // this solid (chips: 64 on a jersey barrier took 46 ms without this, 13 Dec)
                        float qlo[3] = {1e30f, 1e30f, 1e30f}, qhi[3] = {-1e30f, -1e30f, -1e30f};
                        for (const Vtx& v : p)
                            for (int k = 0; k < 3; ++k)
                                qlo[k] = std::min(qlo[k], v.p[k]), qhi[k] = std::max(qhi[k], v.p[k]);
                        if (BoxesOverlap(qlo, qhi, cv.lo, cv.hi))
                            Subtract(p, cv, next);
                        else
                            next.push_back(std::move(p));
                    }
                    cur.swap(next);
                    if (cur.empty())
                        break;
                }
                for (Poly& p : cur)
                    done.push_back(std::move(p));
            }
            pieces.swap(done);
        }
        if (touched)
            ++cut;
        for (const Poly& p : pieces)
            mb.Fan(p);
        if (cache)
        {
            cache->sig[ti] = touched ? sig : ~0ull;
            if (touched)
                cache->pieces[ti] = std::move(pieces);
            else
                cache->pieces[ti].clear();
        }
    }
    if (trisCut)
        *trisCut = cut;
    return mb.m;
}

// ---------------------------------------------------------------------------------------------------------------
// Panels: a frame in the object's own space (its thin axis and the two across it) and 2D outlines in that frame.

struct Frame
{
    int k = 2, u = 0, v = 1;      // thin axis, the two across
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};  // bounds in object space
    float Thick() const { return hi[k] - lo[k]; }
};

inline void Bounds(const Mesh& m, float* lo, float* hi)
{
    for (int k = 0; k < 3; ++k)
        lo[k] = 1e30f, hi[k] = -1e30f;
    for (const Vtx& v : m.v)
        for (int k = 0; k < 3; ++k)
            lo[k] = std::min(lo[k], v.p[k]), hi[k] = std::max(hi[k], v.p[k]);
}

// The thin axis is the smallest extent. Returns how thin: smallest extent / middle extent (panels below 0.3).
inline float MakeFrame(const float* lo, const float* hi, Frame& f)
{
    float e[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    int k = 0;
    for (int i = 1; i < 3; ++i)
        if (e[i] < e[k])
            k = i;
    f.k = k, f.u = (k + 1) % 3, f.v = (k + 2) % 3;
    std::memcpy(f.lo, lo, sizeof f.lo);
    std::memcpy(f.hi, hi, sizeof f.hi);
    float mid = std::max(e[f.u], e[f.v]) > 0 ? std::min(e[f.u], e[f.v]) : 1.f;
    return mid > 0 ? e[k] / mid : 1.f;
}

struct Outline  // convex, counter-clockwise in (u, v)
{
    std::vector<float> u, v;
    size_t N() const { return u.size(); }
    bool Contains(float pu, float pv, float eps = 0) const
    {
        for (size_t i = 0; i < N(); ++i)
        {
            size_t j = (i + 1) % N();
            float ex = u[j] - u[i], ey = v[j] - v[i];
            if (ex * (pv - v[i]) - ey * (pu - u[i]) < -eps)  // right of a CCW edge: outside
                return false;
        }
        return true;
    }
};

inline Outline Ngon(float cu, float cv, float r, int sides, float turn = 0.f)
{
    Outline o;
    for (int i = 0; i < sides; ++i)
    {
        float a = turn + 6.2831853f * i / sides;
        o.u.push_back(cu + r * std::cos(a));
        o.v.push_back(cv + r * std::sin(a));
    }
    return o;
}

inline Outline Rect(float u0, float v0, float u1, float v1)
{
    Outline o;
    o.u = {u0, u1, u1, u0};
    o.v = {v0, v0, v1, v1};
    return o;
}

// The prism through the panel's thin axis over a 2D outline (as a solid for Cut).
inline Convex Prism(const Frame& f, const Outline& o)
{
    Convex cv;
    for (size_t i = 0; i < o.N(); ++i)
    {
        size_t j = (i + 1) % o.N();
        float ex = o.u[j] - o.u[i], ey = o.v[j] - o.v[i];
        float len = std::sqrt(ex * ex + ey * ey);
        if (len < 1e-6f)
            continue;
        Plane pl{};
        pl.n[f.u] = ey / len;   // outward for a CCW outline
        pl.n[f.v] = -ex / len;
        pl.n[f.k] = 0;
        pl.d = pl.n[f.u] * o.u[i] + pl.n[f.v] * o.v[i];
        cv.planes.push_back(pl);
    }
    float ulo = *std::min_element(o.u.begin(), o.u.end()), uhi = *std::max_element(o.u.begin(), o.u.end());
    float vlo = *std::min_element(o.v.begin(), o.v.end()), vhi = *std::max_element(o.v.begin(), o.v.end());
    cv.lo[f.u] = ulo, cv.hi[f.u] = uhi, cv.lo[f.v] = vlo, cv.hi[f.v] = vhi;
    cv.lo[f.k] = -1e30f, cv.hi[f.k] = 1e30f;
    return cv;
}

// Where a line along the thin axis at (pu, pv) meets the mesh: each hit's depth and the surface there (interpolated).
struct DepthHit
{
    float depth;
    Vtx at;
};

// Triangles by the (u, v) squares their bounds cover, so a probe tests only the triangles under its point.
struct ProbeIndex
{
    float u0 = 0, v0 = 0, cell = 14.f;
    int nu = 0, nv = 0;
    std::vector<std::vector<uint32_t>> cells;  // first index of each triangle in m.idx
    void Build(const Mesh& m, const Frame& f)
    {
        u0 = f.lo[f.u] - 1, v0 = f.lo[f.v] - 1;
        nu = std::max(1, std::min(512, (int)std::ceil((f.hi[f.u] - u0 + 1) / cell)));
        nv = std::max(1, std::min(512, (int)std::ceil((f.hi[f.v] - v0 + 1) / cell)));
        cells.assign((size_t)nu * nv, {});
        for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
        {
            float lu = 1e30f, hu = -1e30f, lv = 1e30f, hv = -1e30f;
            for (int k = 0; k < 3; ++k)
            {
                const Vtx& x = m.v[m.idx[t + k]];
                lu = std::min(lu, x.p[f.u]), hu = std::max(hu, x.p[f.u]), lv = std::min(lv, x.p[f.v]), hv = std::max(hv, x.p[f.v]);
            }
            int i0 = Clamp((int)std::floor((lu - u0) / cell), nu), i1 = Clamp((int)std::floor((hu - u0) / cell), nu);
            int j0 = Clamp((int)std::floor((lv - v0) / cell), nv), j1 = Clamp((int)std::floor((hv - v0) / cell), nv);
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i)
                    cells[(size_t)j * nu + i].push_back((uint32_t)t);
        }
    }
    static int Clamp(int i, int n) { return i < 0 ? 0 : i >= n ? n - 1 : i; }
    const std::vector<uint32_t>* At(float pu, float pv) const
    {
        if (cells.empty())
            return nullptr;
        return &cells[(size_t)Clamp((int)std::floor((pv - v0) / cell), nv) * nu + Clamp((int)std::floor((pu - u0) / cell), nu)];
    }
};

inline void ProbeTri(const Mesh& m, const Frame& f, size_t t, float pu, float pv, std::vector<DepthHit>& hits);

inline void Probe(const Mesh& m, const Frame& f, float pu, float pv, std::vector<DepthHit>& hits, const ProbeIndex* index = nullptr)
{
    hits.clear();
    if (const std::vector<uint32_t>* list = index ? index->At(pu, pv) : nullptr)
    {
        for (uint32_t t : *list)
            ProbeTri(m, f, t, pu, pv, hits);
    }
    else
        for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
            ProbeTri(m, f, t, pu, pv, hits);
    std::sort(hits.begin(), hits.end(), [](const DepthHit& a, const DepthHit& b) { return a.depth < b.depth; });
}

inline void ProbeTri(const Mesh& m, const Frame& f, size_t t, float pu, float pv, std::vector<DepthHit>& hits)
{
    {
        const Vtx& a = m.v[m.idx[t]];
        const Vtx& b = m.v[m.idx[t + 1]];
        const Vtx& c = m.v[m.idx[t + 2]];
        float x0 = a.p[f.u], y0 = a.p[f.v], x1 = b.p[f.u], y1 = b.p[f.v], x2 = c.p[f.u], y2 = c.p[f.v];
        float den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
        if (std::fabs(den) < 1e-6f)
            return;  // edge-on to the thin axis (a side face)
        float l0 = ((y1 - y2) * (pu - x2) + (x2 - x1) * (pv - y2)) / den;
        float l1 = ((y2 - y0) * (pu - x2) + (x0 - x2) * (pv - y2)) / den;
        float l2 = 1 - l0 - l1;
        const float e = -1e-4f;
        if (l0 < e || l1 < e || l2 < e)
            return;
        DepthHit h;
        const float* fa = &a.p[0];
        const float* fb = &b.p[0];
        const float* fc = &c.p[0];
        float* fr = &h.at.p[0];
        for (int i = 0; i < 18; ++i)
            fr[i] = fa[i] * l0 + fb[i] * l1 + fc[i] * l2;
        h.depth = h.at.p[f.k];
        hits.push_back(h);
    }
}

inline void Normalize(float* v)
{
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

// Rims: for each outline edge, quads from the near face to the far face of the original mesh, facing into the hole.
// Skipped where the edge lies inside another opening or off the object. The texture is the surface's own, read where
// the edge meets the near and far faces. maxSeg: edges longer than this are split (one grid square).
inline void AddRims(const Mesh& orig, const Frame& f, const std::vector<Outline>& holes, MeshBuilder& mb,
                    float maxSeg, size_t* quads = nullptr)
{
    ProbeIndex index;
    index.Build(orig, f);
    std::vector<DepthHit> ha, hb, hm;
    size_t nq = 0;
    // the openings by the squares (maxSeg wide) their bounds cover, so an edge checks only its neighbours for cover
    std::vector<std::array<float, 4>> bb(holes.size());  // ulo, vlo, uhi, vhi
    float gu0 = 1e30f, gv0 = 1e30f, gu1 = -1e30f, gv1 = -1e30f;
    for (size_t k = 0; k < holes.size(); ++k)
    {
        const Outline& h = holes[k];
        std::array<float, 4> b{1e30f, 1e30f, -1e30f, -1e30f};
        for (size_t q = 0; q < h.N(); ++q)
            b[0] = std::min(b[0], h.u[q]), b[1] = std::min(b[1], h.v[q]), b[2] = std::max(b[2], h.u[q]), b[3] = std::max(b[3], h.v[q]);
        bb[k] = b;
        gu0 = std::min(gu0, b[0]), gv0 = std::min(gv0, b[1]), gu1 = std::max(gu1, b[2]), gv1 = std::max(gv1, b[3]);
    }
    const float gc = std::max(maxSeg, 1.f);
    int gnu = holes.empty() ? 1 : std::max(1, std::min(512, (int)std::ceil((gu1 - gu0) / gc) + 1));
    int gnv = holes.empty() ? 1 : std::max(1, std::min(512, (int)std::ceil((gv1 - gv0) / gc) + 1));
    std::vector<std::vector<uint32_t>> bucket((size_t)gnu * gnv);
    auto cellOf = [&](float x, float x0, int n) { return std::max(0, std::min(n - 1, (int)std::floor((x - x0) / gc))); };
    for (size_t k = 0; k < holes.size(); ++k)
        for (int a = cellOf(bb[k][0], gu0, gnu); a <= cellOf(bb[k][2], gu0, gnu); ++a)
            for (int b = cellOf(bb[k][1], gv0, gnv); b <= cellOf(bb[k][3], gv0, gnv); ++b)
                bucket[(size_t)b * gnu + a].push_back((uint32_t)k);
    std::vector<uint32_t> cand;  // (not "near": a macro in the Windows headers)
    std::vector<uint32_t> mark(holes.size(), 0);
    uint32_t stamp = 0;
    for (size_t hi = 0; hi < holes.size(); ++hi)
    {
        const Outline& o = holes[hi];
        for (size_t i = 0; i < o.N(); ++i)
        {
            size_t j = (i + 1) % o.N();
            float ex = o.u[j] - o.u[i], ey = o.v[j] - o.v[i];
            float len = std::sqrt(ex * ex + ey * ey);
            if (len < 1e-5f)
                continue;
            // the part of the edge over the object's bounds (a hole off the edge has no rim out there)
            float ta = 0, tb = 1;
            const float eu[2] = {ex, ey}, ou[2] = {o.u[i], o.v[i]};
            const float blo[2] = {f.lo[f.u], f.lo[f.v]}, bhi[2] = {f.hi[f.u], f.hi[f.v]};
            for (int ax = 0; ax < 2; ++ax)
            {
                if (std::fabs(eu[ax]) < 1e-9f)
                {
                    if (ou[ax] < blo[ax] || ou[ax] > bhi[ax])
                        ta = 1, tb = 0;
                    continue;
                }
                float t1 = (blo[ax] - ou[ax]) / eu[ax], t2 = (bhi[ax] - ou[ax]) / eu[ax];
                ta = std::max(ta, std::min(t1, t2));
                tb = std::min(tb, std::max(t1, t2));
            }
            if (tb - ta < 1e-6f)
                continue;
            float inU = -ey / len, inV = ex / len;  // into the hole (left of a CCW edge)
            // the parts of the edge inside other openings have no wall: each opening is convex, so it covers one
            // interval of the edge (overlapping openings: the ragged teeth over open squares, 13 Dec)
            std::vector<std::pair<float, float>> cov;
            float elo[2] = {std::min(o.u[i], o.u[j]), std::min(o.v[i], o.v[j])};
            float ehi[2] = {std::max(o.u[i], o.u[j]), std::max(o.v[i], o.v[j])};
            cand.clear();
            ++stamp;
            for (int a = cellOf(elo[0], gu0, gnu); a <= cellOf(ehi[0], gu0, gnu); ++a)
                for (int b = cellOf(elo[1], gv0, gnv); b <= cellOf(ehi[1], gv0, gnv); ++b)
                    for (uint32_t k2 : bucket[(size_t)b * gnu + a])
                        if (mark[k2] != stamp)
                            mark[k2] = stamp, cand.push_back(k2);
            for (uint32_t k2 : cand)
            {
                if (k2 == hi)
                    continue;
                const Outline& h = holes[k2];
                const float hlo[2] = {bb[k2][0], bb[k2][1]}, hhi[2] = {bb[k2][2], bb[k2][3]};
                if (hlo[0] > ehi[0] + 1e-4f || hhi[0] < elo[0] - 1e-4f || hlo[1] > ehi[1] + 1e-4f || hhi[1] < elo[1] - 1e-4f)
                    continue;
                float lo = ta, hi2 = tb;
                for (size_t q = 0; q < h.N() && lo < hi2; ++q)
                {
                    size_t q2 = (q + 1) % h.N();
                    float hx = h.u[q2] - h.u[q], hy = h.v[q2] - h.v[q];
                    float hl = std::sqrt(hx * hx + hy * hy);
                    if (hl < 1e-6f)
                        continue;
                    // inside: left of the edge, by more than a hair (an edge it only touches stays a wall)
                    float c0 = (hx * (o.v[i] - h.v[q]) - hy * (o.u[i] - h.u[q])) / hl - 1e-4f;
                    float c1 = (hx * ey - hy * ex) / hl;
                    if (std::fabs(c1) < 1e-9f)
                    {
                        if (c0 < 0)
                            lo = hi2;
                        continue;
                    }
                    float t = -c0 / c1;
                    if (c1 > 0)
                        lo = std::max(lo, t);
                    else
                        hi2 = std::min(hi2, t);
                }
                if (hi2 - lo > 1e-6f)
                    cov.push_back({lo, hi2});
            }
            std::sort(cov.begin(), cov.end());
            std::vector<std::pair<float, float>> open;  // the parts that are a wall
            float at = ta;
            for (const auto& c : cov)
            {
                if (c.first > at)
                    open.push_back({at, std::min(c.first, tb)});
                at = std::max(at, c.second);
                if (at >= tb)
                    break;
            }
            if (at < tb)
                open.push_back({at, tb});
            for (const auto& span : open)
            {
                float sa = span.first, sb = span.second;
                if ((sb - sa) * len < 1e-4f)
                    continue;
                int segs = std::max(1, (int)std::ceil(len * (sb - sa) / maxSeg - 0.01f));
                for (int s = 0; s < segs; ++s)
                {
                    float t0 = sa + (sb - sa) * s / segs, t1 = sa + (sb - sa) * (s + 1) / segs, tm = (t0 + t1) * 0.5f;
                    float au = o.u[i] + ex * t0, av = o.v[i] + ey * t0, bu = o.u[i] + ex * t1, bv = o.v[i] + ey * t1;
                    float mu = o.u[i] + ex * tm, mv = o.v[i] + ey * tm;
                    // just outside the hole, where the material is
                    const float back = 1e-3f;
                    Probe(orig, f, mu - inU * back, mv - inV * back, hm, &index);
                    if (hm.size() < 2 || hm.back().depth - hm.front().depth < 1e-3f)
                        continue;
                    Probe(orig, f, au - inU * back, av - inV * back, ha, &index);
                    Probe(orig, f, bu - inU * back, bv - inV * back, hb, &index);
                    const std::vector<DepthHit>& A = ha.size() >= 2 ? ha : hm;
                    const std::vector<DepthHit>& B = hb.size() >= 2 ? hb : hm;
                    Vtx q[4] = {A.front().at, A.back().at, B.back().at, B.front().at};
                    // exact positions on the outline (the probes sat a hair outside it)
                    q[0].p[f.u] = q[1].p[f.u] = au, q[0].p[f.v] = q[1].p[f.v] = av;
                    q[2].p[f.u] = q[3].p[f.u] = bu, q[2].p[f.v] = q[3].p[f.v] = bv;
                    for (Vtx& x : q)
                    {
                        x.n[f.u] = inU, x.n[f.v] = inV, x.n[f.k] = 0;
                        x.t[f.u] = ex / len, x.t[f.v] = ey / len, x.t[f.k] = 0;
                        x.b[0] = x.b[1] = x.b[2] = 0;
                        x.b[f.k] = 1;
                    }
                    Poly quad{q[0], q[1], q[2], q[3]};
                    mb.Fan(quad, 1e-8f);
                    ++nq;
                }
            }
        }
    }
    if (quads)
        *quads += nq;
}

// A panel with its openings: the original cut by every outline's prism, plus rims.
inline Mesh CutPanel(const Mesh& orig, const Frame& f, const std::vector<Outline>& holes, float maxSeg, bool rims = true,
                     size_t* rimQuads = nullptr, const Grid* grid = nullptr, CutCache* cache = nullptr)
{
    std::vector<Convex> solids;
    solids.reserve(holes.size());
    for (const Outline& o : holes)
        solids.push_back(Prism(f, o));
    Mesh cut = Cut(orig, solids, nullptr, grid, cache);
    if (!rims)
        return cut;
    MeshBuilder mb;
    mb.m = cut;
    mb.m.hasTB = orig.hasTB;
    mb.Grow();
    AddRims(orig, f, holes, mb, maxSeg, rimQuads);
    return mb.m;
}

// ---------------------------------------------------------------------------------------------------------------
// Lumps: bites.

struct Rng  // the object's own seed, so the same hits give the same shapes after a load
{
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x9E3779B9u) {}
    uint32_t Next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float F() { return (Next() & 0xFFFFFF) / 16777216.f; }  // 0..1
};

// A ragged convex bite: planes tangent to a sphere of radius r around c, normals spread over the sphere and jittered,
// each at 0.85-1.15 r. n planes (14 by default).
inline Convex Bite(const float* c, float r, uint32_t seed, int n = 14)
{
    Rng g(seed);
    Convex cv;
    const float golden = 2.39996323f;
    for (int i = 0; i < n; ++i)
    {
        float y = 1 - 2 * (i + 0.5f) / n;
        float rad = std::sqrt(std::max(0.f, 1 - y * y));
        float a = golden * i + g.F() * 0.6f;
        float nv[3] = {std::cos(a) * rad + (g.F() - 0.5f) * 0.3f, y + (g.F() - 0.5f) * 0.3f,
                       std::sin(a) * rad + (g.F() - 0.5f) * 0.3f};
        Normalize(nv);
        Plane pl;
        std::memcpy(pl.n, nv, sizeof nv);
        float off = r * (0.85f + 0.3f * g.F());
        pl.d = nv[0] * c[0] + nv[1] * c[1] + nv[2] * c[2] + off;
        cv.planes.push_back(pl);
    }
    for (int k = 0; k < 3; ++k)
        cv.lo[k] = c[k] - 1.2f * r, cv.hi[k] = c[k] + 1.2f * r;
    return cv;
}

// Triangles by the squares their bounds cover across each axis, so a ray along that axis tests only the triangles in its
// path. NV Ballistics' patch (14 Dec: a car lump's rebuild took 3.7-4.7 s): AddCavity asks InsideMesh for every cavity
// triangle, and without this each of its six rays tested every triangle of the shape.
struct AxisIndex
{
    float lo[3] = {0, 0, 0}, cell = 8.f;
    int n[3] = {1, 1, 1};
    std::vector<std::vector<uint32_t>> cells[3];  // cells[axis]: (u, v) = the two other axes; first index in m.idx
    static int Clamp(int i, int k) { return i < 0 ? 0 : i >= k ? k - 1 : i; }
    int Cell(int k, float x) const { return Clamp((int)std::floor((x - lo[k]) / cell), n[k]); }
    void Build(const Mesh& m)
    {
        float hi[3] = {-1e30f, -1e30f, -1e30f};
        for (int k = 0; k < 3; ++k)
            lo[k] = 1e30f;
        for (const Vtx& v : m.v)
            for (int k = 0; k < 3; ++k)
                lo[k] = std::min(lo[k], v.p[k]), hi[k] = std::max(hi[k], v.p[k]);
        const float span = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1.f});
        cell = std::max(4.f, span / 96.f);
        for (int k = 0; k < 3; ++k)
            lo[k] -= 1, n[k] = std::max(1, std::min(256, (int)std::ceil((hi[k] - lo[k] + 1) / cell)));
        for (int a = 0; a < 3; ++a)
        {
            const int u = (a + 1) % 3, v = (a + 2) % 3;
            cells[a].assign((size_t)n[u] * n[v], {});
            for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
            {
                float lu = 1e30f, hu = -1e30f, lv = 1e30f, hv = -1e30f;
                for (int q = 0; q < 3; ++q)
                {
                    const Vtx& x = m.v[m.idx[t + q]];
                    lu = std::min(lu, x.p[u]), hu = std::max(hu, x.p[u]), lv = std::min(lv, x.p[v]), hv = std::max(hv, x.p[v]);
                }
                for (int j = Cell(v, lv); j <= Cell(v, hv); ++j)
                    for (int i = Cell(u, lu); i <= Cell(u, hu); ++i)
                        cells[a][(size_t)j * n[u] + i].push_back((uint32_t)t);
            }
        }
    }
    const std::vector<uint32_t>& At(int a, const float* p) const
    {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        return cells[a][(size_t)Cell(v, p[v]) * n[u] + Cell(u, p[u])];
    }
};

// Inside a (possibly open) mesh: six rays along the axes vote; a ray whose first hit faces away from it (by the surface's
// own normal) was inside. Rock meshes are often open underneath, so one ray missing doesn't decide. With an index (built
// from the same mesh) each ray tests only the triangles in its path; the answer is the same.
inline bool InsideMesh(const Mesh& m, const float* p, const AxisIndex* index = nullptr)
{
    int inside = 0, votes = 0;
    for (int axis = 0; axis < 3; ++axis)
        for (int sg = -1; sg <= 1; sg += 2)
        {
            float d[3] = {0, 0, 0};
            d[axis] = (float)sg;
            float best = 1e30f;
            float bestDot = 0;
            auto test = [&](size_t t)
            {
                const Vtx& a = m.v[m.idx[t]];
                const Vtx& b = m.v[m.idx[t + 1]];
                const Vtx& c = m.v[m.idx[t + 2]];
                // Moller-Trumbore
                float e1[3] = {b.p[0] - a.p[0], b.p[1] - a.p[1], b.p[2] - a.p[2]};
                float e2[3] = {c.p[0] - a.p[0], c.p[1] - a.p[1], c.p[2] - a.p[2]};
                float h[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
                float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
                if (std::fabs(det) < 1e-9f)
                    return;
                float inv = 1 / det;
                float s[3] = {p[0] - a.p[0], p[1] - a.p[1], p[2] - a.p[2]};
                float uu = inv * (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]);
                if (uu < 0 || uu > 1)
                    return;
                float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
                float vv = inv * (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]);
                if (vv < 0 || uu + vv > 1)
                    return;
                float tt = inv * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]);
                if (tt <= 1e-5f || tt >= best)
                    return;
                best = tt;
                float w = 1 - uu - vv;
                float nn[3];
                for (int k = 0; k < 3; ++k)
                    nn[k] = a.n[k] * w + b.n[k] * uu + c.n[k] * vv;
                bestDot = nn[0] * d[0] + nn[1] * d[1] + nn[2] * d[2];
            };
            if (index)
                for (uint32_t t : index->At(axis, p))
                    test(t);
            else
                for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
                    test(t);
            if (best < 1e30f)
            {
                ++votes;
                if (bestDot > 0)
                    ++inside;
            }
        }
    return votes >= 3 && inside * 2 > votes;
}

// Texture scale of a mesh: the median of |uv step| / |position step| over its edges (for the cavity's projected UVs).
inline float TexelScale(const Mesh& m)
{
    std::vector<float> r;
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
        for (int e = 0; e < 3; ++e)
        {
            const Vtx& a = m.v[m.idx[t + e]];
            const Vtx& b = m.v[m.idx[t + (e + 1) % 3]];
            float dp = std::sqrt((a.p[0] - b.p[0]) * (a.p[0] - b.p[0]) + (a.p[1] - b.p[1]) * (a.p[1] - b.p[1]) +
                                 (a.p[2] - b.p[2]) * (a.p[2] - b.p[2]));
            float du = std::sqrt((a.uv[0] - b.uv[0]) * (a.uv[0] - b.uv[0]) + (a.uv[1] - b.uv[1]) * (a.uv[1] - b.uv[1]));
            if (dp > 1e-4f && du > 0)
                r.push_back(du / dp);
        }
    if (r.empty())
        return 0.01f;
    std::nth_element(r.begin(), r.begin() + r.size() / 2, r.end());
    return r[r.size() / 2];
}

// The point of triangle abc nearest to p, as barycentric weights (Ericson, Real-Time Collision Detection 5.1.5).
inline void NearestOnTriangle(const float* p, const float* a, const float* b, const float* c, float w[3])
{
    auto sub = [](const float* x, const float* y, float* o) { o[0] = x[0] - y[0], o[1] = x[1] - y[1], o[2] = x[2] - y[2]; };
    auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    float ab[3], ac[3], ap[3], bp[3], cp[3];
    sub(b, a, ab), sub(c, a, ac), sub(p, a, ap);
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        { w[0] = 1, w[1] = 0, w[2] = 0; return; }
    sub(p, b, bp);
    float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        { w[0] = 0, w[1] = 1, w[2] = 0; return; }
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
    {
        float v = d1 / (d1 - d3);
        { w[0] = 1 - v, w[1] = v, w[2] = 0; return; }
    }
    sub(p, c, cp);
    float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        { w[0] = 0, w[1] = 0, w[2] = 1; return; }
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
    {
        float t = d2 / (d2 - d6);
        { w[0] = 1 - t, w[1] = 0, w[2] = t; return; }
    }
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
    {
        float t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        { w[0] = 0, w[1] = 1 - t, w[2] = t; return; }
    }
    float den = 1.f / (va + vb + vc);
    w[1] = vb * den, w[2] = vc * den, w[0] = 1 - w[1] - w[2];
}

// Patch (NV Ballistics, 14 Dec): where a cavity face takes its texture. Before, its UVs were the plane's world
// coordinates times the texel scale, so they landed anywhere on the texture: fine for a tiling texture (a car's paint),
// but a rock's texture is one painted sheet for the whole rock (RockCanyon10: UVs 0..1 over 400 units), and the walls
// of a hole into it showed whatever part of the sheet that was, often the unpainted gaps between its pieces (flat, pale
// walls, the creator's note on the Gauss demo). Now each face starts from the UV (and vertex colour) of the original
// surface nearest to its middle and spreads from there at the same texel scale: rock texture from next to the hole.
struct CavityAnchor
{
    bool ok = false;
    float uv[2] = {0, 0}, c[4] = {1, 1, 1, 1};
};
inline CavityAnchor AnchorNear(const Mesh& orig, const std::vector<uint32_t>& around, const float* p)
{
    CavityAnchor a;
    float best = 1e30f;
    for (uint32_t t : around)
    {
        const Vtx& A = orig.v[orig.idx[t]];
        const Vtx& B = orig.v[orig.idx[t + 1]];
        const Vtx& C = orig.v[orig.idx[t + 2]];
        float w[3];
        NearestOnTriangle(p, A.p, B.p, C.p, w);
        float q[3], d = 0;
        for (int k = 0; k < 3; ++k)
            q[k] = A.p[k] * w[0] + B.p[k] * w[1] + C.p[k] * w[2], d += (q[k] - p[k]) * (q[k] - p[k]);
        if (d < best)
        {
            best = d, a.ok = true;
            for (int k = 0; k < 2; ++k)
                a.uv[k] = A.uv[k] * w[0] + B.uv[k] * w[1] + C.uv[k] * w[2];
            for (int k = 0; k < 4; ++k)
                a.c[k] = A.c[k] * w[0] + B.c[k] * w[1] + C.c[k] * w[2];
        }
    }
    return a;
}

// The bite's faces that lie inside the original object, facing outward from the solid (into the cavity), split to
// about cell size, each piece kept if its middle is inside the mesh and not inside another bite.
inline void AddCavity(const Mesh& orig, const std::vector<Convex>& bites, size_t which, float cell, float texel,
                      MeshBuilder& mb, size_t* tris = nullptr, const AxisIndex* index = nullptr,
                      std::vector<Poly>* keep = nullptr, std::vector<uint8_t>* keepDepth = nullptr)
{
    const Convex& cv = bites[which];
    size_t nt = 0;
    float c[3] = {(cv.lo[0] + cv.hi[0]) / 2, (cv.lo[1] + cv.hi[1]) / 2, (cv.lo[2] + cv.hi[2]) / 2};
    float big = (cv.hi[0] - cv.lo[0]) * 2;
    // the original triangles around the bite: where its faces take their texture from (CavityAnchor)
    std::vector<uint32_t> around;
    for (size_t t = 0; t + 2 < orig.idx.size(); t += 3)
    {
        float tlo[3] = {1e30f, 1e30f, 1e30f}, thi[3] = {-1e30f, -1e30f, -1e30f};
        for (int e = 0; e < 3; ++e)
            for (int k = 0; k < 3; ++k)
                tlo[k] = std::min(tlo[k], orig.v[orig.idx[t + e]].p[k]), thi[k] = std::max(thi[k], orig.v[orig.idx[t + e]].p[k]);
        bool overlap = true;
        for (int k = 0; k < 3 && overlap; ++k)
            overlap = tlo[k] <= cv.hi[k] + cell && thi[k] >= cv.lo[k] - cell;
        if (overlap)
            around.push_back((uint32_t)t);
    }
    for (size_t i = 0; i < cv.planes.size(); ++i)
    {
        const Plane& pl = cv.planes[i];
        // a large square on the plane, clipped by the other planes: this face of the solid
        float a[3] = {1, 0, 0};
        if (std::fabs(pl.n[0]) > 0.8f)
            a[0] = 0, a[1] = 1;
        float t1[3] = {pl.n[1] * a[2] - pl.n[2] * a[1], pl.n[2] * a[0] - pl.n[0] * a[2], pl.n[0] * a[1] - pl.n[1] * a[0]};
        Normalize(t1);
        float t2[3] = {pl.n[1] * t1[2] - pl.n[2] * t1[1], pl.n[2] * t1[0] - pl.n[0] * t1[2], pl.n[0] * t1[1] - pl.n[1] * t1[0]};
        float dc = pl.Side(c);
        float o[3] = {c[0] - pl.n[0] * dc, c[1] - pl.n[1] * dc, c[2] - pl.n[2] * dc};
        Poly face(4);
        const float sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
        for (int q = 0; q < 4; ++q)
            for (int k = 0; k < 3; ++k)
                face[q].p[k] = o[k] + (t1[k] * sx[q] + t2[k] * sy[q]) * big;
        for (size_t j = 0; j < cv.planes.size() && face.size() >= 3; ++j)
            if (j != i)
                face = Clip(face, cv.planes[j], true);
        if (face.size() < 3)
            continue;
        // fan into triangles, each split until about a cell across
        std::vector<Poly> work;
        for (size_t q = 1; q + 1 < face.size(); ++q)
            work.push_back(Poly{face[0], face[q], face[q + 1]});
        for (int guard = 0; guard < 6; ++guard)
        {
            std::vector<Poly> next;
            bool split = false;
            for (const Poly& t : work)
            {
                float longest = 0;
                for (int e = 0; e < 3; ++e)
                {
                    const float* p0 = t[e].p;
                    const float* p1 = t[(e + 1) % 3].p;
                    longest = std::max(longest, (p0[0] - p1[0]) * (p0[0] - p1[0]) + (p0[1] - p1[1]) * (p0[1] - p1[1]) +
                                                    (p0[2] - p1[2]) * (p0[2] - p1[2]));
                }
                if (std::sqrt(longest) > cell)
                {
                    split = true;
                    Vtx m01 = Lerp(t[0], t[1], .5f), m12 = Lerp(t[1], t[2], .5f), m20 = Lerp(t[2], t[0], .5f);
                    next.push_back(Poly{t[0], m01, m20});
                    next.push_back(Poly{m01, t[1], m12});
                    next.push_back(Poly{m20, m12, t[2]});
                    next.push_back(Poly{m01, m12, m20});
                }
                else
                    next.push_back(t);
            }
            work.swap(next);
            if (!split)
                break;
        }
        // projected texture on the plane's two axes (the cavity faces the opposite way from the solid's face), from the
        // texture of the surface next to this face (CavityAnchor)
        float fm[3] = {0, 0, 0};
        for (const Vtx& x : face)
            for (int k = 0; k < 3; ++k)
                fm[k] += x.p[k] / face.size();
        const CavityAnchor an = AnchorNear(orig, around, fm);
        const float u0 = an.ok ? an.uv[0] - (fm[0] * t1[0] + fm[1] * t1[1] + fm[2] * t1[2]) * texel : 0;
        const float v0 = an.ok ? an.uv[1] - (fm[0] * t2[0] + fm[1] * t2[1] + fm[2] * t2[2]) * texel : 0;
        // Patch (NV Ballistics, 14 Dec): a piece is kept if its middle is in the rock and in no other bite. A piece
        // across the rim (the rock's surface or another bite's wall) was kept or dropped whole, and a dropped one left a
        // gap in the wall: you saw out through the hole into the world behind (the creator's note on the Gauss demo;
        // host: 1.7% of a wall's area missing). Such pieces are now split again (down to
        // 3 units, at most four times) and each part judged.
        constexpr float kMinRimPiece = 3.f;  // units (4 cm): pieces this small are judged whole (64 chips on a barrier
                                             // stay under 6,000 triangles)
        auto keepAt = [&](const float* q) {
            if (!InsideMesh(orig, q, index))
                return false;
            for (size_t b = 0; b < bites.size(); ++b)
                if (b != which && bites[b].Contains(q, -1e-4f))
                    return false;
            return true;
        };
        std::vector<Poly> kept;
        std::vector<uint8_t> keptDepth;  // nv-visuals patch 12: how often each kept piece was split (RejudgeCavity)
        std::vector<std::pair<Poly, int>> todo;
        for (Poly& t : work)
            todo.push_back({t, 0});
        while (!todo.empty())
        {
            Poly t = todo.back().first;
            const int depth = todo.back().second;
            todo.pop_back();
            float mid[3] = {(t[0].p[0] + t[1].p[0] + t[2].p[0]) / 3, (t[0].p[1] + t[1].p[1] + t[2].p[1]) / 3,
                            (t[0].p[2] + t[1].p[2] + t[2].p[2]) / 3};
            const bool in = keepAt(mid);
            bool mixed = false;
            float longest = 0;
            for (int e = 0; e < 3; ++e)
            {
                const float* p0 = t[e].p;
                const float* p1 = t[(e + 1) % 3].p;
                longest = std::max(longest, (p0[0] - p1[0]) * (p0[0] - p1[0]) + (p0[1] - p1[1]) * (p0[1] - p1[1]) +
                                                (p0[2] - p1[2]) * (p0[2] - p1[2]));
            }
            if (depth < 4 && longest > kMinRimPiece * kMinRimPiece)
                for (int e = 0; e < 3 && !mixed; ++e)
                {
                    // a point just inside each corner: corners sit on the rim themselves
                    float q[3];
                    for (int k = 0; k < 3; ++k)
                        q[k] = t[e].p[k] * 0.9f + mid[k] * 0.1f;
                    mixed = keepAt(q) != in;
                }
            if (mixed)
            {
                Vtx m01 = Lerp(t[0], t[1], .5f), m12 = Lerp(t[1], t[2], .5f), m20 = Lerp(t[2], t[0], .5f);
                todo.push_back({Poly{t[0], m01, m20}, depth + 1});
                todo.push_back({Poly{m01, t[1], m12}, depth + 1});
                todo.push_back({Poly{m20, m12, t[2]}, depth + 1});
                todo.push_back({Poly{m01, m12, m20}, depth + 1});
            }
            else if (in)
                kept.push_back(t), keptDepth.push_back((uint8_t)depth);
        }
        for (size_t kk = 0; kk < kept.size(); ++kk)
        {
            Poly& t = kept[kk];
            for (Vtx& x : t)
            {
                for (int k = 0; k < 3; ++k)
                    x.n[k] = -pl.n[k], x.t[k] = t1[k], x.b[k] = t2[k];
                x.uv[0] = u0 + (x.p[0] * t1[0] + x.p[1] * t1[1] + x.p[2] * t1[2]) * texel;
                x.uv[1] = v0 + (x.p[0] * t2[0] + x.p[1] * t2[1] + x.p[2] * t2[2]) * texel;
                for (int k = 0; k < 4; ++k)
                    x.c[k] = an.c[k];
            }
            std::swap(t[1], t[2]);  // facing into the cavity
            mb.Fan(t, 1e-8f);
            if (keep)
                keep->push_back(t);
            if (keepDepth)
                keepDepth->push_back(keptDepth[kk]);
            ++nt;
        }
    }
    if (tris)
        *tris += nt;
}

// nv-visuals patch 12 (19 Dec, the creator's grenade launcher: every blast into the same rock froze the game longer,
// 125-392 ms, and a bench rock went from 15 ms at the first blast to 189 ms at the tenth): a cavity met by newer bites
// was made again from nothing, and blasts in one spot meet every cavity there. Its kept pieces are judged again
// instead: a piece none of whose test points (its middle and the points just inside its corners, as AddCavity tests
// them) lies in a newer bite gets the same answer as before and stays; the others go through AddCavity's splitting
// again from where they were. The pieces stay as AddCavity made them (texture, normals, facing into the cavity); a
// split keeps that, as it only takes midpoints. Bites only ever take away, so a piece once dropped stays dropped.
inline void RejudgeCavity(const Mesh& orig, const std::vector<Convex>& bites, size_t which, size_t from,
                          const std::vector<Poly>& oldKeep, const std::vector<uint8_t>& oldDepth, MeshBuilder& mb,
                          size_t* tris, const AxisIndex* index, std::vector<Poly>& keep, std::vector<uint8_t>& keepDepth)
{
    constexpr float kMinRimPiece = 3.f;  // as AddCavity
    size_t nt = 0;
    auto keepAt = [&](const float* q) {
        if (!InsideMesh(orig, q, index))
            return false;
        for (size_t b = 0; b < bites.size(); ++b)
            if (b != which && bites[b].Contains(q, -1e-4f))
                return false;
        return true;
    };
    auto inNew = [&](const float* q) {
        for (size_t b = from; b < bites.size(); ++b)
            if (b != which && bites[b].Contains(q, -1e-4f))
                return true;
        return false;
    };
    auto emit = [&](const Poly& t, int depth) {
        mb.Fan(t, 1e-8f);
        keep.push_back(t);
        keepDepth.push_back((uint8_t)depth);
        ++nt;
    };
    for (size_t k = 0; k < oldKeep.size(); ++k)
    {
        const Poly& t0 = oldKeep[k];
        const int d0 = k < oldDepth.size() ? oldDepth[k] : 4;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Vtx& x : t0)
            for (int q = 0; q < 3; ++q)
                lo[q] = std::min(lo[q], x.p[q]), hi[q] = std::max(hi[q], x.p[q]);
        bool reach = false;  // (not "near": windows.h defines it)
        for (size_t b = from; b < bites.size() && !reach; ++b)
            reach = b != which && BoxesOverlap(lo, hi, bites[b].lo, bites[b].hi);
        float mid[3] = {(t0[0].p[0] + t0[1].p[0] + t0[2].p[0]) / 3, (t0[0].p[1] + t0[1].p[1] + t0[2].p[1]) / 3,
                        (t0[0].p[2] + t0[1].p[2] + t0[2].p[2]) / 3};
        bool touched = reach && inNew(mid);
        for (int e = 0; e < 3 && reach && !touched; ++e)
        {
            float q[3];
            for (int c = 0; c < 3; ++c)
                q[c] = t0[e].p[c] * 0.9f + mid[c] * 0.1f;
            touched = inNew(q);
        }
        if (!touched)
        {
            emit(t0, d0);
            continue;
        }
        std::vector<std::pair<Poly, int>> todo{{t0, d0}};
        while (!todo.empty())
        {
            Poly t = todo.back().first;
            const int depth = todo.back().second;
            todo.pop_back();
            float m[3] = {(t[0].p[0] + t[1].p[0] + t[2].p[0]) / 3, (t[0].p[1] + t[1].p[1] + t[2].p[1]) / 3,
                          (t[0].p[2] + t[1].p[2] + t[2].p[2]) / 3};
            const bool in = keepAt(m);
            bool mixed = false;
            float longest = 0;
            for (int e = 0; e < 3; ++e)
            {
                const float* p0 = t[e].p;
                const float* p1 = t[(e + 1) % 3].p;
                longest = std::max(longest, (p0[0] - p1[0]) * (p0[0] - p1[0]) + (p0[1] - p1[1]) * (p0[1] - p1[1]) +
                                                (p0[2] - p1[2]) * (p0[2] - p1[2]));
            }
            if (depth < 4 && longest > kMinRimPiece * kMinRimPiece)
                for (int e = 0; e < 3 && !mixed; ++e)
                {
                    float q[3];
                    for (int c = 0; c < 3; ++c)
                        q[c] = t[e].p[c] * 0.9f + m[c] * 0.1f;
                    mixed = keepAt(q) != in;
                }
            if (mixed)
            {
                Vtx m01 = Lerp(t[0], t[1], .5f), m12 = Lerp(t[1], t[2], .5f), m20 = Lerp(t[2], t[0], .5f);
                todo.push_back({Poly{t[0], m01, m20}, depth + 1});
                todo.push_back({Poly{m01, t[1], m12}, depth + 1});
                todo.push_back({Poly{m20, m12, t[2]}, depth + 1});
                todo.push_back({Poly{m01, m12, m20}, depth + 1});
            }
            else if (in)
                emit(t, depth);
        }
    }
    if (tris)
        *tris += nt;
}

// NV Ballistics' patch (14 Dec, car rebuilds): one shape's cavities between rebuilds. A bite's cavity depends only on the
// shape's own mesh and on the bites that overlap it, and a lump's bites only grow (appended in order), so a bite's cavity
// is kept until a newer bite meets its box. The ray index is built once per shape.
struct LumpCache
{
    AxisIndex index;
    bool indexed = false;
    std::vector<std::array<float, 6>> box;  // each bite's box when its cavity was made
    std::vector<std::vector<Poly>> cav;
    std::vector<std::vector<uint8_t>> depth;  // nv-visuals patch 12: each kept piece's split depth (RejudgeCavity)
    CutCache cut;                             // nv-visuals patch 12: the surface cut, triangle by triangle (Cut)
    size_t reused = 0, made = 0, rejudged = 0;
};

// nv-visuals patch 19: deferNew (with a cache): the walls of bites not cached yet are left for the next cut (the surface
// is cut at once; *deferred says some were left), and the cached ones aren't judged again meanwhile. A new bite's walls
// took 45-330 ms on a mobile home's shell, so the whole trailer stayed as it was that long after a grenade.
inline Mesh CutLump(const Mesh& orig, const std::vector<Convex>& bites, float cell, size_t* cavityTris = nullptr,
                    double* cutMs = nullptr, double* cavityMs = nullptr, LumpCache* cache = nullptr, bool deferNew = false,
                    bool* deferred = nullptr)
{
    auto t0 = std::chrono::steady_clock::now();
    // nv-visuals patch 12: triangles no new bite reaches keep last time's pieces (the cache panels use)
    Mesh cut = Cut(orig, bites, nullptr, nullptr, cache ? &cache->cut : nullptr);
    auto t1 = std::chrono::steady_clock::now();
    MeshBuilder mb;
    mb.m = cut;
    mb.Grow();
    float texel = TexelScale(orig);
    AxisIndex local;  // patch: rays against the triangles in their path only (car rebuilds, 14 Dec)
    const AxisIndex* index = &local;
    if (cache)
    {
        if (!cache->indexed)
            cache->index.Build(orig), cache->indexed = true;
        index = &cache->index;
    }
    else
        local.Build(orig);
    auto boxOf = [](const Convex& c) { return std::array<float, 6>{c.lo[0], c.lo[1], c.lo[2], c.hi[0], c.hi[1], c.hi[2]}; };
    size_t known = 0;  // bites whose cavities are cached, in the same order as now
    if (cache)
        while (known < cache->box.size() && known < bites.size() && cache->box[known] == boxOf(bites[known]))
            ++known;
    std::vector<std::vector<Poly>> cav(bites.size());
    std::vector<std::vector<uint8_t>> dep(bites.size());
    // nv-visuals patch 12: when every cached bite is still the same and the new ones were only added after them, a
    // cavity they meet is judged again (RejudgeCavity) instead of made again
    const bool appended = cache && known == cache->box.size() && cache->depth.size() == known;
    // patch 19: only when the cached ones are a clean prefix (bites only grow), so the next cut finds them again
    const bool defer = deferNew && appended && known < bites.size();
    if (defer && deferred)
        *deferred = true;
    const size_t upTo = defer ? known : bites.size();
    for (size_t i = 0; i < upTo; ++i)
    {
        bool fresh = i >= known;
        for (size_t j = known; j < bites.size() && !fresh && !defer; ++j)
            fresh = BoxesOverlap(bites[i].lo, bites[i].hi, bites[j].lo, bites[j].hi);
        if (fresh && i < known && appended)
        {
            RejudgeCavity(orig, bites, i, known, cache->cav[i], cache->depth[i], mb, cavityTris, index, cav[i], dep[i]);
            ++cache->rejudged;
        }
        else if (!fresh)
        {
            for (const Poly& t : cache->cav[i])
                mb.Fan(t, 1e-8f);
            if (cavityTris)
                *cavityTris += cache->cav[i].size();
            cav[i] = std::move(cache->cav[i]);
            if (i < cache->depth.size())
                dep[i] = std::move(cache->depth[i]);
            ++cache->reused;
        }
        else
        {
            AddCavity(orig, bites, i, cell, texel, mb, cavityTris, index, cache ? &cav[i] : nullptr, cache ? &dep[i] : nullptr);
            if (cache)
                ++cache->made;
        }
    }
    if (cache)
    {
        cav.resize(upTo), dep.resize(upTo);  // patch 19: deferred bites stay out of the cache, fresh next time
        cache->cav = std::move(cav);
        cache->depth = std::move(dep);
        cache->box.clear();
        for (size_t i = 0; i < upTo; ++i)
            cache->box.push_back(boxOf(bites[i]));
    }
    auto t2 = std::chrono::steady_clock::now();
    if (cutMs)
        *cutMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    if (cavityMs)
        *cavityMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    return mb.m;
}

// ---------------------------------------------------------------------------------------------------------------
// Tests' helpers: open area of a mesh along the thin axis, by sampling (what a probe along the thin axis would see).

inline bool Blocked(const Mesh& m, const Frame& f, float pu, float pv)
{
    std::vector<DepthHit> h;
    Probe(m, f, pu, pv, h);
    return !h.empty();
}

inline Mesh Box(float x0, float y0, float z0, float x1, float y1, float z1, float uvScale = 0.01f)
{
    // 6 faces, 4 vertices each, normals outward, UVs planar
    Mesh m;
    m.hasTB = true;
    const float lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
    for (int axis = 0; axis < 3; ++axis)
        for (int sg = 0; sg < 2; ++sg)
        {
            int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
            float w = sg ? hi[axis] : lo[axis];
            uint32_t base = (uint32_t)m.v.size();
            const float cu[4] = {0, 1, 1, 0}, cv[4] = {0, 0, 1, 1};
            for (int q = 0; q < 4; ++q)
            {
                Vtx x;
                x.p[axis] = w;
                x.p[a1] = cu[q] ? hi[a1] : lo[a1];
                x.p[a2] = cv[q] ? hi[a2] : lo[a2];
                x.n[0] = x.n[1] = x.n[2] = 0;
                x.n[axis] = sg ? 1.f : -1.f;
                x.uv[0] = x.p[a1] * uvScale, x.uv[1] = x.p[a2] * uvScale;
                m.v.push_back(x);
            }
            if (sg)
                m.idx.insert(m.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            else
                m.idx.insert(m.idx.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    return m;
}

}  // namespace nvd
