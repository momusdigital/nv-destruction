// Q23 (21 Dec 2026, the creator: the Violet's camp shacks "kind of look like they're just propped together. So you should
// be able to knock over the whole thing with like a grenade ... or ... a sledgehammer ... splitting it apart by sheet
// metal panels"): a shack built of separate sheets and boards, read from its own mesh, each piece with its own health
// and damage grid (core/planks.h, the barricade's machinery), held up in 3D.
//
// The model (WoodShackPile01/02 and their ALT copies, 72 placed): a deck of 6.4 m planks lying on the trailers' roofs,
// posts and a frame on the deck, corrugated sheets leaning on the deck and frame, a roof on the posts; 70 connected
// parts, each sheet modelled twice (one copy a side), flat dirt cards lying on the deck. Here:
//   - every part of any size is a piece: closed boxes are wood (boards, posts), the rest sheet metal (BoardSheet);
//     a part that repeats another (same box within kShackSameCm) is that piece's other side; a thin flat part lying on
//     a piece is a card on it (goes with it), as the barricade's nails
//   - held up (Q23b): the lowest wood (the deck) and anything reaching as low are the ground; a piece is held by the pieces it touches that reach
//     lower or as low (core/planks.h BuildTouch, solid); a piece with nothing holding it falls; once collapseShare of
//     the shack's mass is down, the rest falls with it (PlankStep)
//   - health (Q23c): a sheet kShackSheetHealth (a sledgehammer 2 swings, a super sledge 1), a board kShackBoardHealth
//     a 2.6 m length; rounds take sheetRoundMul of their damage from a sheet (they hole it); blasts as boards' with
//     blastPerKg raised so a frag within about 4 m blows a sheet off
// Plain C++, host-tested (tests/test_core.cpp, tests/shack_real.cpp on the real mesh).
#pragma once
#include "planks.h"
#include <cmath>

namespace nvd
{

constexpr float kShackSheetHealth = 100.f;  // [Shacks] fSheetHealth: a 4 m^2 sheet (x0.4 to x1.5 by area)
constexpr float kShackBoardHealth = 110.f;  // [Shacks] fBoardHealth: a 2.6 m board or post (x0.3 to x1.5 by length; nails not deep)
constexpr float kShackSheetRound = 0.3f;    // [Shacks] fSheetRoundMul
constexpr float kShackBlastPerKg = 9000.f;  // [Shacks] fBlastDamage: x kg TNT / m^2 (boards' 800: a frag's 0.24 kg at 4 m, 135)
constexpr float kShackCollapse = 0.4f;      // [Shacks] fCollapseShare
constexpr float kShackGroundCm = 25.f;      // [Shacks] fGroundCm: the deck, lowest within this of the lowest piece
constexpr float kShackSameCm = 4.f;         // two parts whose boxes match within this are one piece (a sheet's two sides)
constexpr float kShackCardCm = 1.5f;        // a part thinner than this, lying flat on a piece (within kShackCardGapCm), is a card on it
constexpr float kShackCardGapCm = 6.f;
constexpr float kShackWoodThickCm = 30.f, kShackWoodAcrossCm = 60.f;  // wood: a closed box no thicker or wider
constexpr float kShackMinCm = 20.f;         // smaller parts are cards (go with the nearest piece)
constexpr float kSheetKgM2 = 10.f;          // corrugated sheet metal, kg a square metre

// Q32 (22 Dec, the creator: the ramps "need to be dynamic as well ... act as sheet metal too", "maybe you should be able
// to destroy shelves"): other models built of separate parts that stand on their own feet: metal (the MetalPlank ramps,
// the MetalGroup sheets, the metal shelving), or wood (wooden shelves).
enum class SheetKind { Shack, Metal, Wood };

struct ShackRules
{
    SheetKind kind = SheetKind::Shack;
    float sheetHealth = kShackSheetHealth, boardHealth = kShackBoardHealth;
};

namespace shack_detail
{
// eigenvectors of a symmetric 3x3 (Jacobi), columns of V, values in w
inline void Eigen3(double A[3][3], double V[3][3], double w[3])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            V[i][j] = i == j;
    for (int sweep = 0; sweep < 50; ++sweep)
    {
        double off = std::fabs(A[0][1]) + std::fabs(A[0][2]) + std::fabs(A[1][2]);
        if (off < 1e-12)
            break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q)
            {
                if (std::fabs(A[p][q]) < 1e-15)
                    continue;
                const double th = 0.5 * std::atan2(2 * A[p][q], A[q][q] - A[p][p]);
                const double c = std::cos(th), s = std::sin(th);
                for (int k = 0; k < 3; ++k)
                {
                    const double akp = A[k][p], akq = A[k][q];
                    A[k][p] = c * akp - s * akq, A[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k)
                {
                    const double apk = A[p][k], aqk = A[q][k];
                    A[p][k] = c * apk - s * aqk, A[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k)
                {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq, V[k][q] = s * vkp + c * vkq;
                }
            }
    }
    for (int i = 0; i < 3; ++i)
        w[i] = A[i][i];
}

// A part's oriented box in 3D: its thin axis the surface's least spread (area-weighted), its long and across axes the
// smallest rectangle round it seen along the thin axis. Right-handed, long first.
inline Board PartBox(const Mesh& m, const std::vector<int>& tris)
{
    double S = 0, mu[3] = {0, 0, 0}, C[3][3] = {{0}};
    for (int t : tris)
    {
        const float *A = m.v[m.idx[3 * t]].p, *B = m.v[m.idx[3 * t + 1]].p, *Cc = m.v[m.idx[3 * t + 2]].p;
        const double e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {Cc[0] - A[0], Cc[1] - A[1], Cc[2] - A[2]};
        const double cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const double ar = 0.5 * std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]) + 1e-9;
        const float* P[3] = {A, B, Cc};
        for (const float* q : P)
        {
            for (int i = 0; i < 3; ++i)
                mu[i] += ar * q[i];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    C[i][j] += ar * q[i] * q[j];
        }
        S += 3 * ar;
    }
    for (int i = 0; i < 3; ++i)
        mu[i] /= S;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            C[i][j] = C[i][j] / S - mu[i] * mu[j];
    double V[3][3], w[3];
    Eigen3(C, V, w);
    int kmin = 0;
    for (int i = 1; i < 3; ++i)
        if (w[i] < w[kmin])
            kmin = i;
    float n[3] = {(float)V[0][kmin], (float)V[1][kmin], (float)V[2][kmin]};
    Normalize(n);
    // a basis in the plane
    float e0[3], e1[3];
    const float ref[3] = {std::fabs(n[2]) < 0.9f ? 0.f : 1.f, 0.f, std::fabs(n[2]) < 0.9f ? 1.f : 0.f};
    e0[0] = ref[1] * n[2] - ref[2] * n[1], e0[1] = ref[2] * n[0] - ref[0] * n[2], e0[2] = ref[0] * n[1] - ref[1] * n[0];
    Normalize(e0);
    e1[0] = n[1] * e0[2] - n[2] * e0[1], e1[1] = n[2] * e0[0] - n[0] * e0[2], e1[2] = n[0] * e0[1] - n[1] * e0[0];
    std::vector<std::pair<float, float>> q;
    float klo = 1e30f, khi = -1e30f;
    for (int t : tris)
        for (int c = 0; c < 3; ++c)
        {
            const float* p = m.v[m.idx[3 * t + c]].p;
            q.push_back({p[0] * e0[0] + p[1] * e0[1] + p[2] * e0[2], p[0] * e1[0] + p[1] * e1[1] + p[2] * e1[2]});
            const float k = p[0] * n[0] + p[1] * n[1] + p[2] * n[2];
            klo = std::min(klo, k), khi = std::max(khi, k);
        }
    float ang, lo[2], hi[2];
    planks_detail::MinRect(q, ang, lo, hi);
    const float cs = std::cos(ang), sn = std::sin(ang);
    float a0[3], a1[3];
    for (int i = 0; i < 3; ++i)
        a0[i] = cs * e0[i] + sn * e1[i], a1[i] = -sn * e0[i] + cs * e1[i];
    float h0 = 0.5f * (hi[0] - lo[0]), h1 = 0.5f * (hi[1] - lo[1]);
    float m0 = 0.5f * (lo[0] + hi[0]), m1 = 0.5f * (lo[1] + hi[1]);
    const float mk = 0.5f * (klo + khi);
    Board b;
    for (int i = 0; i < 3; ++i)
        b.c[i] = a0[i] * m0 + a1[i] * m1 + n[i] * mk;
    if (h1 > h0)
    {
        std::swap(h0, h1);
        float t[3];
        std::copy(a0, a0 + 3, t), std::copy(a1, a1 + 3, a0), std::copy(t, t + 3, a1);
    }
    // right-handed (a turn, never a mirror: board space keeps the triangles' winding)
    const float det = a0[0] * (a1[1] * n[2] - a1[2] * n[1]) - a0[1] * (a1[0] * n[2] - a1[2] * n[0]) +
                      a0[2] * (a1[0] * n[1] - a1[1] * n[0]);
    if (det < 0)
        for (int i = 0; i < 3; ++i)
            a1[i] = -a1[i];
    for (int i = 0; i < 3; ++i)
        b.a[0][i] = a0[i], b.a[1][i] = a1[i], b.a[2][i] = n[i];
    b.h[0] = h0, b.h[1] = h1, b.h[2] = 0.5f * (khi - klo);
    b.tris = (int)tris.size();
    return b;
}

inline bool Same(const Board& a, const Board& b, float tol)
{
    for (int i = 0; i < 3; ++i)
        if (std::fabs(a.c[i] - b.c[i]) > tol || std::fabs(a.h[i] - b.h[i]) > tol)
            return false;
    return std::fabs(a.a[2][0] * b.a[2][0] + a.a[2][1] * b.a[2][1] + a.a[2][2] * b.a[2][2]) > 0.97f;
}
inline float PartArea(const Mesh& m, const std::vector<int>& tris)
{
    float a = 0;
    for (int t : tris)
    {
        const float *A = m.v[m.idx[3 * t]].p, *B = m.v[m.idx[3 * t + 1]].p, *C = m.v[m.idx[3 * t + 2]].p;
        const float u[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, v[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        const float x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
        a += 0.5f * std::sqrt(x * x + y * y + z * z);
    }
    return a;
}
}  // namespace shack_detail

// A shack's pieces from its meshes (object space, one per shape). up: world up in object space. Returns Planks with
// solid set (Ok() when it found at least 3 pieces).
inline Planks FindShack(const std::vector<const Mesh*>& shapes, const float* up, float woodDensity, uint32_t seed,
                        const BoardRules& rules, const ShackRules& sr, float groundUnits)
{
    using namespace shack_detail;
    Planks out;
    out.solid = true;
    out.rules = rules;
    if (sr.kind != SheetKind::Shack)
        out.standing = true, out.least = 1;
    auto bm = std::make_shared<BoardMeshes>();
    bm->owner.resize(shapes.size());
    for (size_t s = 0; s < shapes.size(); ++s)
        bm->owner[s].assign(shapes[s]->Tris(), -1);
    struct Part
    {
        int shape;
        std::vector<int> tris;
        Board box;
        int piece = -1;  // the board (piece) it is, or goes with
        bool card = false;
    };
    std::vector<Part> parts;
    for (auto& cp : planks_detail::ConnectedParts(shapes))
    {
        Part P;
        P.shape = cp.first, P.tris = std::move(cp.second);
        P.box = PartBox(*shapes[(size_t)P.shape], P.tris);
        parts.push_back(std::move(P));
    }
    float upn[3] = {up[0], up[1], up[2]};
    Normalize(upn);
    // pieces first: big enough, not flat lying on something; one piece per repeated box
    const float same = Units(kShackSameCm);
    for (size_t i = 0; i < parts.size(); ++i)
    {
        Part& P = parts[i];
        const Board& b = P.box;
        const bool small = Cm(2 * b.h[0]) < kShackMinCm;
        const bool flat = Cm(2 * b.h[2]) < kShackCardCm &&
                          std::fabs(b.a[2][0] * upn[0] + b.a[2][1] * upn[1] + b.a[2][2] * upn[2]) > 0.9f;
        if (small)
        {
            P.card = true;
            continue;
        }
        if (flat)
        {
            // lying on a piece (its centre within a piece's box grown by a few cm)? then a card on it
            bool on = false;
            for (size_t j = 0; j < parts.size() && !on; ++j)
            {
                if (j == i || parts[j].card || Cm(2 * parts[j].box.h[2]) < kShackCardCm)
                    continue;
                const Board& o = parts[j].box;
                bool in = true;
                for (int ax = 0; ax < 3; ++ax)
                    in &= std::fabs(o.Along(b.c, ax)) <= o.h[ax] + Units(kShackCardGapCm);
                on = in;
            }
            if (on)
            {
                P.card = true;
                continue;
            }
        }
        for (size_t b2 = 0; b2 < out.planks.size(); ++b2)
            if (Same(out.planks[b2], b, same))
            {
                P.piece = (int)b2;
                break;
            }
        if (P.piece >= 0)
            continue;
        Board B = b;
        const float boxV = 8.f * B.h[0] * B.h[1] * std::max(1e-3f, B.h[2]);
        const float fill = planks_detail::Volume(*shapes[(size_t)P.shape], P.tris) / boxV;
        // a closed box the size of a board or post is wood (a bent sheet's open surface can fill its box by chance)
        B.sheet = !(fill > 0.3f && fill < 1.3f && Cm(2 * B.h[2]) >= 2.f && Cm(2 * B.h[2]) <= kShackWoodThickCm &&
                    Cm(2 * B.h[1]) <= kShackWoodAcrossCm);
        if (sr.kind != SheetKind::Shack)
            B.sheet = sr.kind == SheetKind::Metal;
        const float L = 2 * B.h[0] / kUnitsPerM, W = 2 * B.h[1] / kUnitsPerM, T = 2 * B.h[2] / kUnitsPerM;
        B.kg = B.sheet ? L * W * kSheetKgM2 : L * W * T * woodDensity;
        if (sr.kind == SheetKind::Wood)  // boards 2 cm thick, both faces modelled (the uprights and back are one open part)
            B.kg = std::max(1.f, 0.5f * PartArea(*shapes[(size_t)P.shape], P.tris) / (kUnitsPerM * kUnitsPerM) * 0.02f * woodDensity);
        B.h[2] = std::max(B.h[2], Units(0.5f));  // flat quads (a roof plane) get some depth for their box
        P.piece = (int)out.planks.size();
        out.planks.push_back(B);
    }
    if (out.planks.size() < out.least)
    {
        out.mesh = bm;
        return out;
    }
    // cards go with the piece whose box (grown) holds their centre, nearest in depth; else the nearest piece
    for (Part& P : parts)
    {
        if (!P.card)
            continue;
        int own = -1;
        float best = 1e30f;
        for (size_t b = 0; b < out.planks.size(); ++b)
        {
            const Board& o = out.planks[b];
            float e2 = 0, d = 0;
            for (int ax = 0; ax < 3; ++ax)
            {
                const float x = std::max(0.f, std::fabs(o.Along(P.box.c, ax)) - o.h[ax]);
                e2 += x * x;
            }
            d = std::sqrt(e2);
            if (d < best)
                best = d, own = (int)b;
        }
        P.piece = own;
        ++out.details;
    }
    for (const Part& P : parts)
        if (P.piece >= 0)
            for (int t : P.tris)
                bm->owner[(size_t)P.shape][(size_t)t] = P.piece;
    const size_t nb = out.planks.size();
    bm->local.assign(nb, std::vector<Mesh>(shapes.size()));
    for (size_t b = 0; b < nb; ++b)
    {
        Board& B = out.planks[b];
        Frame bf;
        bf.k = 2, bf.u = 0, bf.v = 1;
        for (int ax = 0; ax < 3; ++ax)
            bf.lo[ax] = -kBoardScale * B.h[ax], bf.hi[ax] = kBoardScale * B.h[ax];
        InitPanel(B.rec, bf, B.sheet ? BoardSheet() : BoardWood(), seed * 2654435761u + (uint32_t)b * 40503u + 1u);
        B.rec.tough = rules.tough;
        for (size_t s = 0; s < shapes.size(); ++s)
        {
            Mesh own = Filter(*shapes[s], bm->owner[s], [&](int w) { return w == (int)b; });
            if (!own.idx.empty())
                bm->local[b][s] = MeshToBoard(B, own);
        }
        BoardPiece p;
        p.board = (int)b;
        for (int c = 0; c < (int)B.rec.state.size(); ++c)
            p.cells.push_back(c);
        PieceSpan(B, p);
        const float area = (2 * B.h[0] / kUnitsPerM) * (2 * B.h[1] / kUnitsPerM);
        p.hp = p.hpMax = rules.tough * (B.sheet ? sr.sheetHealth * std::min(1.5f, std::max(0.4f, area / 4.f))
                                 : sr.boardHealth * std::min(1.5f, std::max(0.3f, Cm(2 * B.h[0]) / kBoardRefCm)));
        out.pieces.push_back(p);
        B.splitAt = B.rec.version;
    }
    out.mesh = bm;
    SetGround3(out, upn, groundUnits);
    return out;
}

// How many sheets a shack's pieces have (the rest are boards and posts).
inline int Sheets(const Planks& pl)
{
    int n = 0;
    for (const Board& b : pl.planks)
        n += b.sheet;
    return n;
}

}  // namespace nvd
