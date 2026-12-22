// Q34 (the creator, 22 Dec: "the really thin sheet metal looks almost invisible if you look at it from the side ... add a
// bit of a rim"): a sheet's mesh is one skin with nothing along its border. A lip, as a folded edge: from every open edge a
// narrow strip turned inward (away from the side the sheet faces, so its face stays flush), seen from both sides. An edge
// is open when no other triangle joins it, or when the only one is the same sheet's back (two skins in one place). Runs on
// the finished mesh, so a lip follows dents, folds and torn borders.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "cut.h"

namespace nvd
{
constexpr float kLipMinEdge = 1.f;       // units (1.4 cm): a bullet hole's own edges are shorter, and get none
constexpr float kLipMinPartM2 = 0.08f;   // a part smaller than this is a card (rivets, a decal): none
constexpr size_t kLipMaxEdges = 1500;    // in one shape: the longest (6,000 triangles)

// lip: per triangle of m, how wide (units; 0: none). want: asked of an open edge's middle, whether it shows. Returns the
// edges that got one.
template <class Want>
inline int AddLips(Mesh& m, const std::vector<float>& lip, Want want)
{
    const size_t nt = std::min(m.Tris(), lip.size());
    if (std::none_of(lip.begin(), lip.end(), [](float x) { return x > 0; }))
        return 0;
    // corners at one place are one point
    struct H3
    {
        size_t operator()(const std::array<int, 3>& k) const
        {
            return (size_t)((uint32_t)k[0] * 73856093u ^ (uint32_t)k[1] * 19349663u ^ (uint32_t)k[2] * 83492791u);
        }
    };
    std::unordered_map<std::array<int, 3>, int, H3> at;
    at.reserve(m.v.size());
    std::vector<int> pt(m.v.size());
    for (size_t i = 0; i < m.v.size(); ++i)
    {
        const float* p = m.v[i].p;
        pt[i] = at.emplace(std::array<int, 3>{(int)std::lround(p[0] * 32), (int)std::lround(p[1] * 32), (int)std::lround(p[2] * 32)}, (int)at.size()).first->second;
    }
    std::vector<std::array<float, 3>> tn(nt);  // twice the area long
    std::vector<int> up(at.size());
    for (size_t i = 0; i < up.size(); ++i)
        up[i] = (int)i;
    auto find = [&](int a) {
        while (up[(size_t)a] != a)
            a = up[(size_t)a] = up[(size_t)up[(size_t)a]];
        return a;
    };
    std::vector<std::vector<int>> round(at.size());  // the triangles at each point
    std::unordered_map<uint64_t, std::array<int, 2>> edges;  // the first two triangles on it; -2: more
    edges.reserve(nt * 2);
    for (size_t t = 0; t < nt; ++t)
    {
        const uint32_t* q = &m.idx[3 * t];
        const float *a = m.v[q[0]].p, *b = m.v[q[1]].p, *c = m.v[q[2]].p;
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        tn[t] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        if (m.hasN)  // the side it faces is its normals', whichever way it is wound
        {
            float s = 0;
            for (int k = 0; k < 3; ++k)
                s += tn[t][(size_t)k] * (m.v[q[0]].n[k] + m.v[q[1]].n[k] + m.v[q[2]].n[k]);
            if (s < 0)
                for (float& x : tn[t])
                    x = -x;
        }
        if (tn[t][0] * tn[t][0] + tn[t][1] * tn[t][1] + tn[t][2] * tn[t][2] < 1e-6f)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            const int i = pt[q[k]], j = pt[q[(k + 1) % 3]];
            round[(size_t)i].push_back((int)t);
            up[(size_t)find(i)] = find(j);
            if (i == j)
                continue;
            auto e = edges.emplace(((uint64_t)std::min(i, j) << 32) | (uint32_t)std::max(i, j), std::array<int, 2>{(int)t, -1});
            if (!e.second)
                e.first->second[1] = e.first->second[1] == -1 ? (int)t : -2;
        }
    }
    std::vector<float> area(at.size(), 0.f);
    for (size_t t = 0; t < nt; ++t)
        area[(size_t)find(pt[m.idx[3 * t]])] += 0.5f * std::sqrt(tn[t][0] * tn[t][0] + tn[t][1] * tn[t][1] + tn[t][2] * tn[t][2]);
    struct Open
    {
        uint32_t a, b;
        int t;
        float len;
    };
    std::vector<Open> open;
    for (size_t t = 0; t < nt; ++t)
    {
        if (lip[t] <= 0 || area[(size_t)find(pt[m.idx[3 * t]])] < kLipMinPartM2 * kUnitsPerM * kUnitsPerM)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            const uint32_t a = m.idx[3 * t + (size_t)k], b = m.idx[3 * t + (size_t)((k + 1) % 3)];
            const int i = pt[a], j = pt[b];
            const auto e = edges.find(((uint64_t)std::min(i, j) << 32) | (uint32_t)std::max(i, j));
            if (i == j || e == edges.end() || e->second[0] != (int)t || e->second[1] == -2)
                continue;
            if (const int o = e->second[1]; o >= 0)
            {
                const auto &x = tn[t], &y = tn[(size_t)o];
                const float d = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
                if (d > -0.98f * std::sqrt((x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) * (y[0] * y[0] + y[1] * y[1] + y[2] * y[2])))
                    continue;  // a neighbour, not its own back
            }
            const float *p = m.v[a].p, *q = m.v[b].p;
            const float len = std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
            const float mid[3] = {0.5f * (p[0] + q[0]), 0.5f * (p[1] + q[1]), 0.5f * (p[2] + q[2])};
            if (len >= kLipMinEdge && want(mid))
                open.push_back({a, b, (int)t, len});
        }
    }
    if (open.size() > kLipMaxEdges)
    {
        std::nth_element(open.begin(), open.begin() + (long)kLipMaxEdges, open.end(), [](const Open& x, const Open& y) { return x.len > y.len; });
        open.resize(kLipMaxEdges);
    }
    // inward at a corner: against the mean of the triangles round it that face the edge's own way, so lips meet
    auto inward = [&](int p, const std::array<float, 3>& n, float* out) {
        float s[3] = {n[0], n[1], n[2]};
        for (int t : round[(size_t)p])
            if (tn[(size_t)t][0] * n[0] + tn[(size_t)t][1] * n[1] + tn[(size_t)t][2] * n[2] > 0)
                for (int k = 0; k < 3; ++k)
                    s[k] += tn[(size_t)t][(size_t)k];
        const float l = std::max(1e-9f, std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]));
        for (int k = 0; k < 3; ++k)
            out[k] = -s[k] / l;
    };
    for (const Open& e : open)
    {
        const std::array<float, 3> n = tn[(size_t)e.t];
        float ia[3], ib[3];
        inward(pt[e.a], n, ia), inward(pt[e.b], n, ib);
        const Vtx A = m.v[e.a], B = m.v[e.b];
        float al[3] = {(B.p[0] - A.p[0]) / e.len, (B.p[1] - A.p[1]) / e.len, (B.p[2] - A.p[2]) / e.len};
        // out of the sheet's border: along the sheet, across the edge, away from the triangle's third corner
        float o[3] = {al[1] * n[2] - al[2] * n[1], al[2] * n[0] - al[0] * n[2], al[0] * n[1] - al[1] * n[0]};
        const float ol = std::max(1e-9f, std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]));
        float side = 0;
        for (int k = 0; k < 3; ++k)
        {
            o[k] /= ol;
            const float mid = (m.v[m.idx[3 * (size_t)e.t]].p[k] + m.v[m.idx[3 * (size_t)e.t + 1]].p[k] + m.v[m.idx[3 * (size_t)e.t + 2]].p[k]) / 3.f;
            side += o[k] * (mid - A.p[k]);
        }
        if (side > 0)
            o[0] = -o[0], o[1] = -o[1], o[2] = -o[2];
        const float w = lip[(size_t)e.t];
        for (int f = 0; f < 2; ++f)  // seen from outside, then from over the sheet's back
        {
            const float s = f ? -1.f : 1.f;
            Vtx q[4] = {A, B, B, A};
            for (int k = 0; k < 3; ++k)
                q[2].p[k] += ib[k] * w, q[3].p[k] += ia[k] * w;
            for (Vtx& x : q)
                for (int k = 0; k < 3; ++k)
                    x.n[k] = o[k] * s, x.t[k] = al[k], x.b[k] = -n[(size_t)k] / std::max(1e-9f, std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
            const uint32_t base = (uint32_t)m.v.size();
            m.v.insert(m.v.end(), q, q + 4);
            // wound to face its normal
            const float u[3] = {q[1].p[0] - q[0].p[0], q[1].p[1] - q[0].p[1], q[1].p[2] - q[0].p[2]};
            const float g[3] = {q[2].p[0] - q[0].p[0], q[2].p[1] - q[0].p[1], q[2].p[2] - q[0].p[2]};
            const float c = (u[1] * g[2] - u[2] * g[1]) * q[0].n[0] + (u[2] * g[0] - u[0] * g[2]) * q[0].n[1] + (u[0] * g[1] - u[1] * g[0]) * q[0].n[2];
            if (c >= 0)
                m.idx.insert(m.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            else
                m.idx.insert(m.idx.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    }
    return (int)open.size();
}
inline int AddLips(Mesh& m, const std::vector<float>& lip)
{
    return AddLips(m, lip, [](const float*) { return true; });
}
inline void AddLips(Mesh& m, float lip)
{
    if (lip > 0)
        AddLips(m, std::vector<float>(m.Tris(), lip));
}
}  // namespace nvd
