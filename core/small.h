// Q36 (22 Dec 2026, the creator: "things like barrels or radioactive barrels or little wooden crates, like little wooden
// milk crates ... making it so that those can be destructible"; "Build them all"): small standing things whose models are
// one skin or a few: crates and barrels. Nothing in the mesh says where a board ends, so it is cut here:
//   - a crate (a box): its faces, each into slats across it; a face the model leaves open (a milk crate's top) has none;
//     fittings and what lies inside go with the nearest slat
//   - a barrel: staves round its axis (wood many, metal a few wide strips) and its two ends; hoops are cut with the staves.
//     A pile's barrels are found one by one (each connected part that fits a cylinder); its ground stays (restBoxes)
//   - a skin with no inside gets one, a board's thickness in, so a loose board isn't see-through from behind
// Then it is a board model like the shacks (core/planks.h, solid, standing). Each barrel or crate is a unit: once
// unitShare of its weight is off, the rest of it comes apart (PlankStep). Plain C++, host-tested (tests/small_real.cpp).
#pragma once
#include "shack.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace nvd
{
enum class SmallKind { None, WoodBox, MetalBox, WoodBarrel, MetalBarrel };
inline bool SmallMetal(SmallKind k) { return k == SmallKind::MetalBox || k == SmallKind::MetalBarrel; }
inline bool SmallRound(SmallKind k) { return k == SmallKind::WoodBarrel || k == SmallKind::MetalBarrel; }

struct SmallRules
{
    float slatHealth = 30.f;    // [Small] fSlatHealth: a crate's slat (a milk crate's; bigger ones by area, to 4 times)
    float staveHealth = 45.f;   // fStaveHealth: a wooden barrel's stave or end
    float drumHealth = 500.f;   // fDrumHealth: a strip of a metal barrel or crate (a sledge dents it; many swings)
    float woodShare = 0.12f;    // fWoodShare: a wooden thing with this share of its weight off comes apart whole
    float metalShare = 0.45f;   // fMetalShare
    int staves = 10, strips = 6;
};

namespace small_detail
{
inline float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void Cross(const float* a, const float* b, float* o)
{
    const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::copy(r, r + 3, o);
}
inline void Perp(const float* a, float* e0, float* e1)
{
    const float ref[3] = {std::fabs(a[2]) < 0.9f ? 0.f : 1.f, 0.f, std::fabs(a[2]) < 0.9f ? 1.f : 0.f};
    Cross(ref, a, e0);
    Normalize(e0);
    Cross(a, e0, e1);
}

struct Cyl
{
    float c[3] = {0, 0, 0}, a[3] = {0, 0, 1}, e0[3] = {1, 0, 0}, e1[3] = {0, 1, 0};
    float R = 0, H = 0;  // radius, half its height
    float rms = 1e30f;
};

struct Tri
{
    Vtx v[3];
};
inline float TriNormal(const Tri& t, float* n, float* mid = nullptr)  // its area
{
    float a[3], b[3];
    for (int k = 0; k < 3; ++k)
        a[k] = t.v[1].p[k] - t.v[0].p[k], b[k] = t.v[2].p[k] - t.v[0].p[k];
    Cross(a, b, n);
    const float l = std::sqrt(Dot(n, n));
    for (int k = 0; k < 3; ++k)
    {
        n[k] = l > 1e-9f ? n[k] / l : 0.f;
        if (mid)
            mid[k] = (t.v[0].p[k] + t.v[1].p[k] + t.v[2].p[k]) / 3.f;
    }
    return 0.5f * l;
}

// The cylinder a part's side fits, its axis one of six guesses (the axes of its normals' and its surface's spread).
inline Cyl FitCylinder(const std::vector<Tri>& tris)
{
    Cyl best;
    double N[3][3] = {{0}}, P[3][3] = {{0}}, mu[3] = {0, 0, 0}, S = 0;
    for (const Tri& t : tris)
    {
        float n[3], m[3];
        const float ar = TriNormal(t, n, m);
        S += ar;
        for (int i = 0; i < 3; ++i)
        {
            mu[i] += ar * m[i];
            for (int j = 0; j < 3; ++j)
                N[i][j] += ar * n[i] * n[j], P[i][j] += ar * m[i] * m[j];
        }
    }
    if (S < 1e-3)
        return best;
    for (int i = 0; i < 3; ++i)
        mu[i] /= S;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            P[i][j] = P[i][j] / S - mu[i] * mu[j], N[i][j] /= S;
    double V[2][3][3], w[3];
    shack_detail::Eigen3(N, V[0], w);
    shack_detail::Eigen3(P, V[1], w);
    auto fit = [&](const float* a) {
        Cyl c;
        std::copy(a, a + 3, c.a);
        Normalize(c.a);
        Perp(c.a, c.e0, c.e1);
        // a circle through the side's corners (least squares: x^2 + y^2 = 2 x cx + 2 y cy + k), by area
        double A[3][4] = {{0}};
        float lo = 1e30f, hi = -1e30f;
        for (const Tri& t : tris)
        {
            float n[3];
            const float ar = TriNormal(t, n);
            for (const Vtx& v : t.v)
                lo = std::min(lo, Dot(v.p, c.a)), hi = std::max(hi, Dot(v.p, c.a));
            if (std::fabs(Dot(n, c.a)) > 0.5f)
                continue;
            for (const Vtx& v : t.v)
            {
                const double x = Dot(v.p, c.e0), y = Dot(v.p, c.e1), q[4] = {2 * x, 2 * y, 1, x * x + y * y};
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 4; ++j)
                        A[i][j] += ar * q[i] * q[j];
            }
        }
        for (int i = 0; i < 3; ++i)
        {
            int p = i;
            for (int r = i + 1; r < 3; ++r)
                if (std::fabs(A[r][i]) > std::fabs(A[p][i]))
                    p = r;
            if (std::fabs(A[p][i]) < 1e-9)
                return c;
            std::swap(A[i], A[p]);
            for (int r = 0; r < 3; ++r)
                if (r != i)
                {
                    const double f = A[r][i] / A[i][i];
                    for (int j = i; j < 4; ++j)
                        A[r][j] -= f * A[i][j];
                }
        }
        const double cx = A[0][3] / A[0][0], cy = A[1][3] / A[1][1], k = A[2][3] / A[2][2];
        c.R = (float)std::sqrt(std::max(0.0, k + cx * cx + cy * cy)), c.H = 0.5f * (hi - lo);
        double e = 0, s = 0;
        for (const Tri& t : tris)
        {
            float n[3];
            const float ar = TriNormal(t, n);
            if (std::fabs(Dot(n, c.a)) > 0.5f)
                continue;
            for (const Vtx& v : t.v)
            {
                const double d = std::hypot(Dot(v.p, c.e0) - cx, Dot(v.p, c.e1) - cy) - c.R;
                e += ar * d * d, s += ar;
            }
        }
        // most of the surface has to be side: an end seen as a side fits badly, a sliver of side fits anything
        c.rms = s > 1.2 * S ? (float)std::sqrt(e / s) : 1e30f;
        for (int i = 0; i < 3; ++i)
            c.c[i] = (float)cx * c.e0[i] + (float)cy * c.e1[i] + 0.5f * (lo + hi) * c.a[i];
        return c;
    };
    for (auto& M : V)
        for (int j = 0; j < 3; ++j)
        {
            const float a[3] = {(float)M[0][j], (float)M[1][j], (float)M[2][j]};
            const Cyl c = fit(a);
            if (c.rms < best.rms)
                best = c;
        }
    for (float step = 0.12f; step > 0.004f && best.rms < 1e29f; step *= 0.5f)  // and a few degrees round the best
        for (int k = 0; k < 4; ++k)
        {
            const float s = k & 1 ? -step : step;
            const float* e = k & 2 ? best.e1 : best.e0;
            const float a[3] = {best.a[0] + s * e[0], best.a[1] + s * e[1], best.a[2] + s * e[2]};
            const Cyl c = fit(a);
            if (c.rms < best.rms)
                best = c, k = -1;
        }
    return best;
}

// A triangle cut by a plane (n . p = d): what lies on its + side and on its - side.
inline void Clip(const Tri& t, const float* n, float d, std::vector<Tri>& plus, std::vector<Tri>& minus)
{
    float s[3];
    int np = 0, nm = 0;
    for (int k = 0; k < 3; ++k)
    {
        s[k] = Dot(t.v[k].p, n) - d;
        if (std::fabs(s[k]) < 0.02f)
            s[k] = 0;
        np += s[k] > 0, nm += s[k] < 0;
    }
    if (!nm || !np)
    {
        (np || !nm ? plus : minus).push_back(t);
        return;
    }
    std::vector<Vtx> a, b;
    for (int k = 0; k < 3; ++k)
    {
        const Vtx &u = t.v[k], &w = t.v[(k + 1) % 3];
        const float su = s[k], sw = s[(k + 1) % 3];
        if (su >= 0)
            a.push_back(u);
        if (su <= 0)
            b.push_back(u);
        if ((su > 0 && sw < 0) || (su < 0 && sw > 0))
        {
            const Vtx x = Lerp(u, w, su / (su - sw));
            a.push_back(x), b.push_back(x);
        }
    }
    for (auto* poly : {&a, &b})
        for (size_t k = 1; k + 1 < poly->size(); ++k)
            (poly == &a ? plus : minus).push_back(Tri{{(*poly)[0], (*poly)[k], (*poly)[k + 1]}});
}

struct Unit
{
    bool round = false;
    Cyl cyl;
    int staves = 0;
    float c[3], h[3];              // a box: its middle and half sizes (object axes)
    bool face[6] = {};             // +x -x +y -y +z -z: the model has this face
    int slats[6] = {}, stack[6] = {}, base = 0;  // slats a face, the axis they stack along; its first board
    int first[6] = {};
    int boards = 0;
};
}  // namespace small_detail

// What it stands on is wherever it reaches as low as its lowest point (up: object space). thick: a board's, units.
inline Planks FindSmall(const std::vector<const Mesh*>& shapes, const float* up, SmallKind kind, uint32_t seed,
                        const BoardRules& rules, const SmallRules& sr)
{
    using namespace small_detail;
    Planks out;
    out.solid = out.standing = true, out.least = 2;
    out.rules = rules;
    const bool metal = SmallMetal(kind);
    const float thick = metal ? 0.35f : 1.4f;
    auto bm = std::make_shared<BoardMeshes>();
    struct Part
    {
        int shape;
        std::vector<Tri> tris;
        float lo[3], hi[3];
        int unit = -1;
        bool whole = false;  // goes with one board, uncut
    };
    std::vector<Part> parts;
    for (auto& cp : planks_detail::ConnectedParts(shapes))
    {
        Part P;
        P.shape = cp.first;
        const Mesh& m = *shapes[(size_t)cp.first];
        for (int k = 0; k < 3; ++k)
            P.lo[k] = 1e30f, P.hi[k] = -1e30f;
        for (int t : cp.second)
        {
            Tri T{{m.v[m.idx[3 * (size_t)t]], m.v[m.idx[3 * (size_t)t + 1]], m.v[m.idx[3 * (size_t)t + 2]]}};
            for (const Vtx& v : T.v)
                for (int k = 0; k < 3; ++k)
                    P.lo[k] = std::min(P.lo[k], v.p[k]), P.hi[k] = std::max(P.hi[k], v.p[k]);
            P.tris.push_back(T);
        }
        parts.push_back(std::move(P));
    }
    std::vector<Unit> units;
    if (SmallRound(kind))
    {
        for (Part& P : parts)
        {
            if (P.tris.size() < 60)
                continue;
            const Cyl c = FitCylinder(P.tris);
            if (Cm(c.R) < 25 || Cm(c.R) > 60 || Cm(2 * c.H) < 60 || Cm(2 * c.H) > 200 || c.rms > 0.2f * c.R)
                continue;
            Unit u;
            u.round = true, u.cyl = c, u.staves = metal ? sr.strips : sr.staves, u.boards = u.staves + 2;
            P.unit = (int)units.size();
            units.push_back(u);
        }
        for (Part& P : parts)  // hoops, lids, loose goo on a barrel: cut with the barrel they sit on
            for (size_t i = 0; i < units.size() && P.unit < 0; ++i)
            {
                const Cyl& c = units[i].cyl;
                bool in = true;
                for (int q = 0; q < 8 && in; ++q)
                {
                    const float p[3] = {(q & 1 ? P.hi : P.lo)[0] - c.c[0], (q & 2 ? P.hi : P.lo)[1] - c.c[1], (q & 4 ? P.hi : P.lo)[2] - c.c[2]};
                    in = std::fabs(Dot(p, c.a)) < c.H + 4 && std::hypot(Dot(p, c.e0), Dot(p, c.e1)) < 1.5f * c.R + 4;
                }
                if (in)
                    P.unit = (int)i;
            }
    }
    else if (!parts.empty())
    {
        Unit u;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Part& P : parts)
            for (int k = 0; k < 3; ++k)
                lo[k] = std::min(lo[k], P.lo[k]), hi[k] = std::max(hi[k], P.hi[k]);
        for (int k = 0; k < 3; ++k)
            u.c[k] = 0.5f * (lo[k] + hi[k]), u.h[k] = std::max(0.5f, 0.5f * (hi[k] - lo[k]));
        const float big = std::max({u.h[0], u.h[1], u.h[2]});
        // a face is there when flat surface close to it covers enough of it
        float cover[6] = {};
        for (Part& P : parts)
        {
            P.unit = 0;
            P.whole = std::max({P.hi[0] - P.lo[0], P.hi[1] - P.lo[1], P.hi[2] - P.lo[2]}) < 0.8f * big;
            for (const Tri& t : P.tris)
            {
                float n[3], m[3];
                const float ar = TriNormal(t, n, m);
                for (int f = 0; f < 6; ++f)
                {
                    const int k = f / 2;
                    const float s = f & 1 ? -1.f : 1.f;
                    if (n[k] * s > 0.7f && u.h[k] - s * (m[k] - u.c[k]) < std::max(4.f, 0.2f * u.h[k]))
                        cover[f] += ar;
                }
            }
        }
        const float slat = std::min(24.f, std::max(9.f, 2 * big / 6.f));
        for (int f = 0; f < 6; ++f)
        {
            const int k = f / 2, a = (k + 1) % 3, b = (k + 2) % 3;
            u.face[f] = cover[f] > 0.4f * 4 * u.h[a] * u.h[b];
            if (!u.face[f])
                continue;
            // up the sides one over another; the ends across their short side
            u.stack[f] = k != 2 ? 2 : (u.h[0] > u.h[1] ? 0 : 1);
            u.slats[f] = std::max(1, (int)std::lround(2 * u.h[u.stack[f]] / slat));
            u.first[f] = u.boards, u.boards += u.slats[f];
        }
        units.push_back(u);
    }
    int nb = 0;
    for (Unit& u : units)
        u.base = nb, nb += u.boards;
    // every triangle to its board, cut where boards meet
    struct Mine
    {
        Tri t;
        int shape;
        bool inside = false;  // what lies in a crate: it goes with a slat, but the slat is no thicker for it
    };
    std::vector<std::vector<Mine>> of((size_t)nb);
    std::vector<Tri> rest;
    std::vector<std::vector<Tri>> keep(shapes.size());  // of no board
    for (const Part& P : parts)
    {
        if (P.unit < 0)
        {
            for (const Tri& t : P.tris)
                keep[(size_t)P.shape].push_back(t), rest.push_back(t);
            continue;
        }
        const Unit& u = units[(size_t)P.unit];
        if (u.round)
        {
            for (const Tri& t : P.tris)
            {
                float n[3], m[3];
                TriNormal(t, n, m);
                float d[3] = {m[0] - u.cyl.c[0], m[1] - u.cyl.c[1], m[2] - u.cyl.c[2]};
                const float along = Dot(d, u.cyl.a), r = std::hypot(Dot(d, u.cyl.e0), Dot(d, u.cyl.e1));
                if (std::fabs(Dot(n, u.cyl.a)) > 0.7f && r < 0.85f * u.cyl.R && std::fabs(along) > 0.6f * u.cyl.H)
                {
                    of[(size_t)(u.base + u.staves + (along < 0))].push_back({t, P.shape});
                    continue;
                }
                // planes through the axis: staves / 2 of them (an even count), each a seam on either side
                std::vector<Tri> work = {t};
                for (int s = 0; s < u.staves / 2; ++s)
                {
                    const float th = 6.2831853f * (float)s / (float)u.staves;
                    float pn[3];
                    for (int k = 0; k < 3; ++k)
                        pn[k] = -std::sin(th) * u.cyl.e0[k] + std::cos(th) * u.cyl.e1[k];
                    std::vector<Tri> next;
                    for (const Tri& q : work)
                        Clip(q, pn, Dot(pn, u.cyl.c), next, next);
                    work.swap(next);
                }
                for (const Tri& q : work)
                {
                    TriNormal(q, n, m);
                    for (int k = 0; k < 3; ++k)
                        d[k] = m[k] - u.cyl.c[k];
                    float th = std::atan2(Dot(d, u.cyl.e1), Dot(d, u.cyl.e0)) / 6.2831853f;
                    th -= std::floor(th);
                    of[(size_t)(u.base + std::min(u.staves - 1, (int)(th * (float)u.staves)))].push_back({q, P.shape});
                }
            }
            continue;
        }
        auto faceOf = [&](const float* m, const float* n) {
            int best = -1;
            float bd = 1e30f;
            for (int f = 0; f < 6; ++f)
            {
                if (!u.face[f])
                    continue;
                const int k = f / 2;
                const float s = f & 1 ? -1.f : 1.f;
                float d = u.h[k] - s * (m[k] - u.c[k]);
                if (n && std::fabs(n[k]) < 0.7f)
                    d += 3.f;  // a slat's own edges go with it, not with the face they look at
                if (d < bd)
                    bd = d, best = f;
            }
            return best;
        };
        auto slatOf = [&](int f, const float* m) {
            const int s = u.stack[f];
            const float x = (m[s] - u.c[s]) / (2 * u.h[s]) + 0.5f;
            return u.base + u.first[f] + std::min(u.slats[f] - 1, std::max(0, (int)(x * (float)u.slats[f])));
        };
        if (P.whole)
        {
            float m[3];
            for (int k = 0; k < 3; ++k)
                m[k] = 0.5f * (P.lo[k] + P.hi[k]);
            const int f = faceOf(m, nullptr);
            const bool deep = f >= 0 && u.h[f / 2] - std::fabs(m[f / 2] - u.c[f / 2]) > 8.f;
            for (const Tri& t : P.tris)
                if (f >= 0)
                    of[(size_t)slatOf(f, m)].push_back({t, P.shape, deep});
                else
                    keep[(size_t)P.shape].push_back(t);
            continue;
        }
        for (const Tri& t : P.tris)
        {
            float n[3], m[3];
            TriNormal(t, n, m);
            const int f = faceOf(m, n);
            if (f < 0)
            {
                keep[(size_t)P.shape].push_back(t);
                continue;
            }
            std::vector<Tri> work = {t};
            const int s = u.stack[f];
            for (int i = 1; i < u.slats[f]; ++i)
            {
                float pn[3] = {0, 0, 0};
                pn[s] = 1;
                std::vector<Tri> next;
                for (const Tri& q : work)
                    Clip(q, pn, u.c[s] + u.h[s] * (2.f * (float)i / (float)u.slats[f] - 1.f), next, next);
                work.swap(next);
            }
            for (const Tri& q : work)
            {
                TriNormal(q, n, m);
                of[(size_t)slatOf(f, m)].push_back({q, P.shape});
            }
        }
    }
    bm->cut.resize(shapes.size()), bm->owner.resize(shapes.size());
    for (size_t s = 0; s < shapes.size(); ++s)
        bm->cut[s].hasN = shapes[s]->hasN, bm->cut[s].hasUV = shapes[s]->hasUV, bm->cut[s].hasC = shapes[s]->hasC, bm->cut[s].hasTB = shapes[s]->hasTB;
    auto add = [&](size_t s, const Tri& t, int board) {
        Mesh& m = bm->cut[s];
        for (const Vtx& v : t.v)
            m.idx.push_back((uint32_t)m.v.size()), m.v.push_back(v);
        bm->owner[s].push_back(board);
    };
    for (size_t s = 0; s < keep.size(); ++s)
        for (const Tri& t : keep[s])
            add(s, t, -1);
    const float upn0[3] = {up[0], up[1], up[2]};
    for (size_t ui = 0; ui < units.size(); ++ui)
    {
        const Unit& u = units[ui];
        for (int i = 0; i < u.boards; ++i)
        {
            std::vector<Mine>& mine = of[(size_t)(u.base + i)];
            Board B;
            int face = -1;
            if (u.round && i < u.staves)
            {
                const float th = 6.2831853f * ((float)i + 0.5f) / (float)u.staves;
                std::copy(u.cyl.a, u.cyl.a + 3, B.a[0]);
                for (int k = 0; k < 3; ++k)
                    B.a[2][k] = std::cos(th) * u.cyl.e0[k] + std::sin(th) * u.cyl.e1[k];
            }
            else if (u.round)
            {
                std::copy(u.cyl.e0, u.cyl.e0 + 3, B.a[0]);
                for (int k = 0; k < 3; ++k)
                    B.a[2][k] = i == u.staves ? u.cyl.a[k] : -u.cyl.a[k];
            }
            else
            {
                for (int f = 0; f < 6; ++f)
                    if (u.face[f] && i >= u.first[f] && i < u.first[f] + u.slats[f])
                        face = f;
                for (int k = 0; k < 3; ++k)
                    B.a[0][k] = k == 3 - face / 2 - u.stack[face], B.a[2][k] = k == face / 2 ? (face & 1 ? -1.f : 1.f) : 0.f;
            }
            Cross(B.a[2], B.a[0], B.a[1]);
            float out1 = 0, in1 = 0, lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (const Mine& q : mine)
            {
                if (q.inside)
                    continue;
                float n[3];
                const float ar = TriNormal(q.t, n), d = Dot(n, B.a[2]);
                if (std::fabs(d) > 0.5f)
                    (d > 0 ? out1 : in1) += ar;
                for (const Vtx& v : q.t.v)
                    for (int ax = 0; ax < 3; ++ax)
                        lo[ax] = std::min(lo[ax], Dot(v.p, B.a[ax])), hi[ax] = std::max(hi[ax], Dot(v.p, B.a[ax]));
            }
            if (hi[0] < lo[0] || Cm(hi[0] - lo[0]) < 4 || Cm(hi[1] - lo[1]) < 2)
            {
                for (const Mine& q : mine)  // (a sliver: it stays with nothing; none in the models listed)
                    add((size_t)q.shape, q.t, -1);
                continue;
            }
            const int b = (int)out.planks.size();
            const bool skin = in1 < 0.4f * out1;  // no inside of its own
            if (skin)
                lo[2] -= thick;
            for (int k = 0; k < 3; ++k)
                B.c[k] = 0;
            for (int ax = 0; ax < 3; ++ax)
            {
                B.h[ax] = std::max(ax == 2 ? 0.35f : 0.5f, 0.5f * (hi[ax] - lo[ax]));
                for (int k = 0; k < 3; ++k)
                    B.c[k] += 0.5f * (lo[ax] + hi[ax]) * B.a[ax][k];
            }
            if (B.h[1] > B.h[0])  // long side first
            {
                for (int k = 0; k < 3; ++k)
                {
                    const float x = B.a[0][k];
                    B.a[0][k] = B.a[1][k], B.a[1][k] = -x;
                }
                std::swap(B.h[0], B.h[1]);
            }
            B.sheet = metal, B.unit = (int)ui, B.lip = thick;
            const float m2 = std::max(out1, in1) / (kUnitsPerM * kUnitsPerM);
            B.kg = std::max(0.3f, metal ? m2 * kSheetKgM2 : m2 * 0.02f * 500.f);
            for (const Mine& q : mine)
            {
                add((size_t)q.shape, q.t, b);
                float n[3];
                TriNormal(q.t, n);
                if (!skin || q.inside || Dot(n, B.a[2]) < 0.2f)
                    continue;
                Tri back = q.t;
                std::swap(back.v[1], back.v[2]);
                for (Vtx& v : back.v)
                    for (int k = 0; k < 3; ++k)
                        v.p[k] -= thick * B.a[2][k], v.n[k] = -v.n[k];
                add((size_t)q.shape, back, b);
            }
            out.planks.push_back(B);
        }
    }
    const size_t n = out.planks.size();
    bm->local.assign(n, std::vector<Mesh>(shapes.size()));
    out.unitKg.assign(units.size(), 0.f);
    out.unitShare = metal ? sr.metalShare : sr.woodShare;
    for (size_t b = 0; b < n; ++b)
    {
        Board& B = out.planks[b];
        out.unitKg[(size_t)B.unit] += B.kg;
        Frame bf;
        bf.k = 2, bf.u = 0, bf.v = 1;
        for (int ax = 0; ax < 3; ++ax)
            bf.lo[ax] = -kBoardScale * B.h[ax], bf.hi[ax] = kBoardScale * B.h[ax];
        InitPanel(B.rec, bf, B.sheet ? BoardSheet() : BoardWood(), seed * 2654435761u + (uint32_t)b * 40503u + 1u);
        B.rec.tough = rules.tough;
        for (size_t s = 0; s < shapes.size(); ++s)
        {
            Mesh own = Filter(bm->cut[s], bm->owner[s], [&](int w) { return w == (int)b; });
            if (!own.idx.empty())
                bm->local[b][s] = MeshToBoard(B, own);
        }
        BoardPiece p;
        p.board = (int)b;
        for (int c = 0; c < (int)B.rec.state.size(); ++c)
            p.cells.push_back(c);
        PieceSpan(B, p);
        const float area = Cm(2 * B.h[0]) * Cm(2 * B.h[1]) / 660.f;  // a milk crate's slat: 44 x 15 cm
        p.hp = p.hpMax = rules.tough * (metal ? sr.drumHealth : SmallRound(kind) ? sr.staveHealth : sr.slatHealth * std::min(4.f, std::max(1.f, area)));
        out.pieces.push_back(p);
        B.splitAt = B.rec.version;
    }
    // a pile's ground: boxes under its surface, a metre and a half each way, so it stays solid once its barrels go
    if (!rest.empty() && units.size() > 1)
    {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Tri& t : rest)
            for (const Vtx& v : t.v)
                for (int k = 0; k < 3; ++k)
                    lo[k] = std::min(lo[k], v.p[k]), hi[k] = std::max(hi[k], v.p[k]);
        const int nx = std::max(1, (int)((hi[0] - lo[0]) / 75.f)), ny = std::max(1, (int)((hi[1] - lo[1]) / 75.f));
        const float dx = (hi[0] - lo[0]) / (float)nx, dy = (hi[1] - lo[1]) / (float)ny;
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i)
            {
                float sum = 0;
                int hit = 0;
                for (int q = 0; q < 9; ++q)
                {
                    const float x = lo[0] + ((float)i + (float)(q % 3 + 0.5f) / 3.f) * dx, y = lo[1] + ((float)j + (float)(q / 3 + 0.5f) / 3.f) * dy;
                    float top = -1e30f;
                    for (const Tri& t : rest)
                    {
                        const float *a = t.v[0].p, *b = t.v[1].p, *c = t.v[2].p;
                        const float den = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
                        if (std::fabs(den) < 1e-6f)
                            continue;
                        const float l0 = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / den;
                        const float l1 = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / den;
                        if (l0 >= 0 && l1 >= 0 && l0 + l1 <= 1)
                            top = std::max(top, l0 * a[2] + l1 * b[2] + (1 - l0 - l1) * c[2]);
                    }
                    if (top > -1e29f)
                        sum += top, ++hit;
                }
                if (hit < 5 || sum / (float)hit < lo[2] + 3.f)
                    continue;
                OBox o;
                const float top = sum / (float)hit;
                o.c[0] = lo[0] + ((float)i + 0.5f) * dx, o.c[1] = lo[1] + ((float)j + 0.5f) * dy, o.c[2] = 0.5f * (top + lo[2]);
                o.h[0] = 0.5f * dx, o.h[1] = 0.5f * dy, o.h[2] = 0.5f * (top - lo[2]);
                out.restBoxes.push_back(o);
            }
    }
    out.mesh = bm;
    float upn[3] = {upn0[0], upn0[1], upn0[2]};
    Normalize(upn);
    SetGround3(out, upn, Units(12.f));
    for (int k = 0; k < 4; ++k)  // whole, nothing falls: a piece the touch rule leaves in the air stands by itself
    {
        Planks whole = out;
        const std::vector<int> bad = Unsupported(whole);
        if (bad.empty())
            break;
        for (int i : bad)
            out.pieces[(size_t)i].ground = out.planks[(size_t)out.pieces[(size_t)i].board].ground = true;
    }
    return out;
}

}  // namespace nvd
