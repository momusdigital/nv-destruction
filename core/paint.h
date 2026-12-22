// Q35 (22 Dec 2026; the creator, tenth play: "things that were painted onto the side of a blue school bus ... floating in the
// air"): graffiti, posters and flat signs are objects of their own, laid on a bus's side. When the panel under them goes,
// they go with it: each triangle belongs to the board it lies on, and is cut, dented, bent and thrown with that board, by
// the same outlines as the metal under it. Object space is the breakable object's.
#pragma once
#include "loose.h"

namespace nvd
{
constexpr float kPaintReach = 6.f;       // units (9 cm) off the metal's face: still on it
constexpr float kPaintAlong = 0.6f;      // |cos| between its face and the board's
constexpr float kPaintShare = 0.6f;      // this much of its area on boards: it is stuck to the object
constexpr float kPaintThick = 5.f;       // units: thicker than this along its boards, it is a thing of its own (a sheet, a prop)

struct Paint
{
    std::vector<Mesh> local;  // per board: its share of the shape, in the board's space
    Mesh rest;                // of no board (object space): stays while any board that has some of it stands
    float share = 0;          // of its area on boards
    float thick = 0;          // most of it along a board's thin side, units
};

namespace paint_detail
{
inline float Area(const Vtx& a, const Vtx& b, const Vtx& c, float* n)
{
    float e1[3], e2[3];
    for (int k = 0; k < 3; ++k)
        e1[k] = b.p[k] - a.p[k], e2[k] = c.p[k] - a.p[k];
    n[0] = e1[1] * e2[2] - e1[2] * e2[1], n[1] = e1[2] * e2[0] - e1[0] * e2[2], n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l > 1e-9f)
        for (int k = 0; k < 3; ++k)
            n[k] /= l;
    return 0.5f * l;
}
// A convex polygon parted by a plane of the board (its axis ax at d, units from its middle): the part beyond goes to `out`.
inline std::vector<Vtx> Part(const std::vector<Vtx>& p, const Board& B, int ax, float sgn, float d, std::vector<Vtx>& out)
{
    std::vector<Vtx> in;
    out.clear();
    for (size_t i = 0; i < p.size(); ++i)
    {
        const Vtx &a = p[i], &b = p[(i + 1) % p.size()];
        const float da = sgn * B.Along(a.p, ax) - d, db = sgn * B.Along(b.p, ax) - d;
        (da <= 0 ? in : out).push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0))
        {
            const Vtx m = Lerp(a, b, da / (da - db));
            in.push_back(m), out.push_back(m);
        }
    }
    return in;
}
inline void Fan(Mesh& m, const std::vector<Vtx>& p)
{
    if (p.size() < 3)
        return;
    const uint32_t at = (uint32_t)m.v.size();
    m.v.insert(m.v.end(), p.begin(), p.end());
    for (uint32_t i = 2; i < p.size(); ++i)
        m.idx.insert(m.idx.end(), {at, at + i - 1, at + i});
}
}  // namespace paint_detail

// A shape's triangles shared out among an object's boards (its frame sections take none).
inline Paint StickPaint(const Mesh& m, const std::vector<Board>& boards)
{
    using namespace paint_detail;
    Paint P;
    P.local.resize(boards.size());
    auto like = [&](Mesh& x) { x.hasN = m.hasN, x.hasUV = m.hasUV, x.hasC = m.hasC, x.hasTB = m.hasTB; };
    for (Mesh& x : P.local)
        like(x);
    like(P.rest);
    std::vector<float> lo(boards.size(), 1e30f), hi(boards.size(), -1e30f);
    float all = 0, on = 0;
    // 22 Dec: only the boards the shape's own box comes near (the rest are far off each triangle)
    float mlo[3] = {1e30f, 1e30f, 1e30f}, mhi[3] = {-1e30f, -1e30f, -1e30f};
    for (const Vtx& v : m.v)
        for (int k = 0; k < 3; ++k)
            mlo[k] = std::min(mlo[k], v.p[k]), mhi[k] = std::max(mhi[k], v.p[k]);
    std::vector<size_t> reach;
    for (size_t b = 0; b < boards.size(); ++b)
    {
        const Board& B = boards[b];
        bool in = !B.frame;
        for (int k = 0; k < 3 && in; ++k)
        {
            const float h = std::fabs(B.a[0][k]) * B.h[0] + std::fabs(B.a[1][k]) * B.h[1] + std::fabs(B.a[2][k]) * (B.h[2] + kPaintReach) + 0.5f;
            in = mlo[k] <= B.c[k] + h && mhi[k] >= B.c[k] - h;
        }
        if (in)
            reach.push_back(b);
    }
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        std::vector<std::vector<Vtx>> left{{m.v[m.idx[t]], m.v[m.idx[t + 1]], m.v[m.idx[t + 2]]}};
        float n[3];
        const float whole = Area(left[0][0], left[0][1], left[0][2], n);
        if (whole < 1e-6f)
            continue;
        all += whole;
        // the boards it may lie on, nearest first
        std::vector<std::pair<float, size_t>> order;
        for (size_t b : reach)
        {
            const Board& B = boards[b];
            if (B.frame || std::fabs(n[0] * B.a[2][0] + n[1] * B.a[2][1] + n[2] * B.a[2][2]) < kPaintAlong)
                continue;
            float l[3] = {1e30f, 1e30f, 1e30f}, h[3] = {-1e30f, -1e30f, -1e30f}, mid = 0;
            for (const Vtx& v : left[0])
                for (int ax = 0; ax < 3; ++ax)
                {
                    const float s = B.Along(v.p, ax);
                    l[ax] = std::min(l[ax], s), h[ax] = std::max(h[ax], s), mid += ax == 2 ? s / 3.f : 0.f;
                }
            if (h[0] < -B.h[0] || l[0] > B.h[0] || h[1] < -B.h[1] || l[1] > B.h[1] || std::fabs(mid) > B.h[2] + kPaintReach)
                continue;
            order.push_back({std::fabs(mid - B.skinK), b});
        }
        std::sort(order.begin(), order.end());
        for (const auto& o : order)
        {
            const Board& B = boards[o.second];
            std::vector<std::vector<Vtx>> next;
            for (std::vector<Vtx>& p : left)
            {
                std::vector<Vtx> in = p, out;
                for (int s = 0; s < 4 && in.size() >= 3; ++s)
                {
                    in = Part(in, B, s / 2, s % 2 ? -1.f : 1.f, B.h[s / 2], out);
                    if (out.size() >= 3)
                        next.push_back(out);
                }
                if (in.size() < 3)
                    continue;
                float nn[3];
                for (size_t i = 2; i < in.size(); ++i)
                    on += Area(in[0], in[i - 1], in[i], nn);
                for (const Vtx& v : in)
                {
                    const float s = B.Along(v.p, 2);
                    lo[o.second] = std::min(lo[o.second], s), hi[o.second] = std::max(hi[o.second], s);
                }
                Fan(P.local[o.second], in);
            }
            left.swap(next);
            if (left.empty())
                break;
        }
        for (const std::vector<Vtx>& p : left)
            Fan(P.rest, p);
    }
    for (size_t b = 0; b < boards.size(); ++b)
        if (!P.local[b].idx.empty())
        {
            P.local[b] = MeshToBoard(boards[b], P.local[b]);
            P.thick = std::max(P.thick, hi[b] - lo[b]);
        }
    P.share = all > 0 ? on / all : 0.f;
    return P;
}

// What is left of it on the boards that stand, cut as they are. partAll / partLeft: its area on boards, whole and now
// (a board's by its squares).
inline Mesh PaintStanding(const Paint& P, const std::vector<Board>& boards, bool ragged, float* partLeft = nullptr)
{
    Mesh out;
    out.hasN = P.rest.hasN, out.hasUV = P.rest.hasUV, out.hasC = P.rest.hasC, out.hasTB = P.rest.hasTB;
    size_t have = 0, left = 0;
    for (size_t b = 0; b < boards.size() && b < P.local.size(); ++b)
    {
        const Board& B = boards[b];
        const Mesh& local = P.local[b];
        if (local.idx.empty())
            continue;
        ++have;
        if (B.fallen)
            continue;
        ++left;
        Mesh cut = local;
        if (B.rec.OpenCells() || !B.rec.holes.empty())
        {
            Grid grid = PanelGrid(B.rec);
            grid.cell *= BoardGridMul();
            cut = CutPanel(local, B.rec.f, PanelOutlines(B.rec, ragged), kCell, false, nullptr, &grid, nullptr);
        }
        planks_detail::Append(out, MeshFromBoard(B, B.dents.empty() ? cut : DentMesh(cut, B.dents)));
    }
    if (left)
        planks_detail::Append(out, P.rest);
    if (partLeft)
        *partLeft = have ? (float)left / (float)have : 0.f;
    return out;
}

// What goes with a fallen piece (as LooseMesh cuts its metal), object space.
inline Mesh PaintLoose(const Paint& P, const Loose& l, bool ragged)
{
    if (l.board < 0 || (size_t)l.board >= P.local.size() || P.local[(size_t)l.board].idx.empty())
        return Mesh();
    Grid grid = PanelGrid(l.B.rec);
    grid.cell *= BoardGridMul();
    const Mesh cut = CutPanel(P.local[(size_t)l.board], l.B.rec.f, PanelOutlines(l.B.rec, ragged), kCell, false, nullptr, &grid, nullptr);
    return MeshFromBoard(l.B, BendMesh(l.B.dents.empty() ? cut : DentMesh(cut, l.B.dents), l.B.bend));
}
}  // namespace nvd
