// Q24 (21 Dec, the creator after the first shack test: "after a shack or a piece of metal falls, you can still shoot
// it and blow it apart, or shoot holes through it"): a fallen piece of a board model stays wood or sheet metal. It
// keeps its board's geometry (object space, as it stood) and its own record (only its squares), so a round on it is
// found on its board's grid as on a standing board: holed, through or stopped, its health taken. A piece out of
// health breaks apart along its length; parts shorter than kLooseMinCm are splinters (no body).
#pragma once
#include "planks.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace nvd
{

constexpr float kLooseMinCm = 25.f;  // a part shorter than this is splinters
constexpr float kLooseHpShare = 0.5f;  // a piece blown off (out of health) lies with this share of its full health

struct Loose
{
    int board = -1;  // its board in the model (its triangles: BoardMeshes::local[board])
    Board B;         // the board as it stood, with only this piece's squares solid
    BoardPiece P;    // its squares, span and health
    bool obliterated = false;  // a blast left nothing of it (LooseBlast): it goes without parts
};

inline Loose MakeLoose(const Board& B, const BoardPiece& p)
{
    Loose l;
    l.board = p.board;
    l.B = B;
    std::vector<int> solid;
    for (int c : p.cells)
        if (l.B.rec.state[(size_t)c] != kOpen)  // the piece's squares (the fall marked them fallen on the board)
            solid.push_back(c);
    l.B.rec = PieceOnly(l.B.rec, solid);
    l.B.fallen = false;
    l.P = p;
    l.P.cells = solid;
    l.P.fallen = false;
    if (l.P.hp <= 0)
        l.P.hp = kLooseHpShare * l.P.hpMax;
    l.P.broken = false;
    if (p.bend.On())  // Q29: folded: its slab lies between the fold and its ends
    {
        l.B.bend = p.bend;
        const float a = p.bend.amp / kBoardScale;
        const float h = l.B.skinH > 0 ? l.B.skinH : l.B.h[2];
        l.B.skinK += 0.35f * a, l.B.skinH = std::max(h, std::min(h + 0.3f * std::fabs(a), Units(8.f)));
        l.B.h[2] += std::fabs(a);
    }
    return l;
}

inline OBox LooseBounds(const Loose& l) { return PieceBounds(l.B, l.P); }

struct LooseRoundResult
{
    bool struck = false;   // it met the piece's wood or metal (else it passed through an opening)
    bool through = true;   // it came out
    float damage = 0;      // health taken
    int opened = 0;
    bool holed = false;    // its record changed (the mesh is cut again)
    float at[3] = {0, 0, 0};
};

// A round along p + t d (object space) on a fallen piece.
inline LooseRoundResult LooseRound(Loose& l, const float* p, const float* d, Round rd, const BoardRules& rules,
                                   bool ragged = true)
{
    LooseRoundResult out;
    float t0, t1;
    if (!planks_detail::RayBox(LooseBounds(l), p, d, 0.5f, t0, t1))
        return out;
    float q[3], u[3];
    for (int k = 0; k < 3; ++k)
        q[k] = p[k] + d[k] * std::max(0.f, t0);
    std::copy(q, q + 3, out.at);
    l.B.ToLocal(q, u);
    if (OpenAt(l.B.rec, u[0], u[1], ragged))
        return out;  // through an opening
    const int v0 = l.B.rec.version;
    const size_t holes0 = l.B.rec.holes.size();
    PanelHit ph = BoardHit(l.B.rec, u[0], u[1], rd, -1);
    if (rd.energy >= kBlastHoleJ)
        ph.opened += OpenWorn(l.B.rec, u[0], u[1], kBoardScale * kCell * 3.f * std::cbrt(rd.energy / 40000.f));
    out.struck = true;
    out.through = ph.through;
    out.opened = ph.opened;
    out.holed = l.B.rec.version != v0 || l.B.rec.holes.size() != holes0 || ph.opened > 0 || ph.holeR > 0;
    out.damage = rules.roundDamage * std::sqrt(std::max(0.f, rd.energy)) * (float)std::max(1, rd.pellets) *
                 (l.B.sheet ? rules.sheetRoundMul : 1.f);
    l.P.hp -= out.damage;
    std::copy(d, d + 3, l.P.push);
    return out;
}

// A blast's damage to a fallen piece (as BoardsBlast's: blastPerKg x kg over the distance squared to its nearest point,
// in metres). Returns the damage. A blast that obliterates leaves nothing of it (obliterated set, health out): the
// pressure at its nearest point at least rules.obliterateKPa (as a standing panel), or at its farthest corner at least
// wipeKPa (all of a vehicle's piece in a blast that wipes vehicles out, as the standing wipe; 0: not one). (21 Dec, the creator after 3 Fat Man shots into
// Violet's camp: the RV panels already down stayed, each blast only broke them in two.)
inline float LooseBlast(Loose& l, const float* c, float kg, const BoardRules& rules, float wipeKPa = 0.f)
{
    const OBox bx = LooseBounds(l);
    float e[3], closest[3];
    for (int ax = 0; ax < 3; ++ax)
        e[ax] = std::min(std::max(bx.Along(c, ax), -bx.h[ax]), bx.h[ax]);
    for (int k = 0; k < 3; ++k)
        closest[k] = bx.c[k] + bx.a[0][k] * e[0] + bx.a[1][k] * e[1] + bx.a[2][k] * e[2];
    float d[3] = {closest[0] - c[0], closest[1] - c[1], closest[2] - c[2]};
    const float dm = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / kUnitsPerM;
    const float dmg = rules.blastPerKg * kg / std::max(0.25f, dm * dm);
    l.P.hp -= dmg;
    float far2 = 0;
    for (int k = 0; k < 8; ++k)
    {
        float q[3];
        for (int j = 0; j < 3; ++j)
            q[j] = bx.c[j] - c[j] + bx.a[0][j] * bx.h[0] * (k & 1 ? 1 : -1) + bx.a[1][j] * bx.h[1] * (k & 2 ? 1 : -1) +
                   bx.a[2][j] * bx.h[2] * (k & 4 ? 1 : -1);
        far2 = std::max(far2, q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    }
    const float farM = std::sqrt(far2) / kUnitsPerM;
    if ((rules.obliterateKPa > 0 && Pressure(kg, dm) >= rules.obliterateKPa * rules.tough * (l.B.frame ? kFrameTough : 1.f)) || (wipeKPa > 0 && Pressure(kg, farM) >= wipeKPa))
        l.obliterated = true, l.P.hp = std::min(l.P.hp, -1.f);
    float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (n > 1e-3f)
        for (int k = 0; k < 3; ++k)
            l.P.push[k] = d[k] / n;
    return dmg;
}

// A piece out of health breaks into 2 parts along its length (3 past 3 m), each of its still solid squares; parts
// shorter than kLooseMinCm are splinters (left out). Each part has its share of the health (kLooseHpShare of full).
inline std::vector<Loose> LooseBreak(const Loose& l)
{
    std::vector<Loose> out;
    const Record& r = l.B.rec;
    int i0 = r.nu, i1 = -1;
    for (int c : l.P.cells)
        if (r.state[(size_t)c] == kSolid)
            i0 = std::min(i0, c % r.nu), i1 = std::max(i1, c % r.nu);
    if (i1 < 0)
        return out;
    const int cols = i1 - i0 + 1;
    const float lenCm = Cm(cols * kCell / kBoardScale);
    const int n = std::min(cols, lenCm > 300.f ? 3 : 2);
    for (int k = 0; k < n; ++k)
    {
        const int a = i0 + cols * k / n, b = i0 + cols * (k + 1) / n;  // columns [a, b)
        std::vector<int> cells;
        for (int c : l.P.cells)
            if (r.state[(size_t)c] == kSolid && c % r.nu >= a && c % r.nu < b)
                cells.push_back(c);
        if (cells.empty() || Cm((b - a) * kCell / kBoardScale) < kLooseMinCm)
            continue;
        Loose p = l;
        p.B.rec = PieceOnly(l.B.rec, cells);
        p.P.cells = cells;
        PieceSpan(p.B, p.P);
        const float share = (p.P.x1 - p.P.x0) / std::max(1e-3f, l.P.x1 - l.P.x0);
        p.P.hpMax = l.P.hpMax * share;
        p.P.hp = kLooseHpShare * p.P.hpMax;
        out.push_back(p);
    }
    return out;
}

// A fallen piece's triangles in one shape, as its record stands (object space).
inline Mesh LooseMesh(const Loose& l, const BoardMeshes& bm, size_t shape, bool rims, bool ragged)
{
    if (l.board < 0 || (size_t)l.board >= bm.local.size() || shape >= bm.local[(size_t)l.board].size())
        return Mesh();
    const Mesh& local = bm.local[(size_t)l.board][shape];
    if (local.idx.empty())
        return Mesh();
    Grid grid = PanelGrid(l.B.rec);
    grid.cell *= BoardGridMul();
    const Mesh cut = CutPanel(local, l.B.rec.f, PanelOutlines(l.B.rec, ragged), kCell, rims, nullptr, &grid, nullptr);
    Mesh out = MeshFromBoard(l.B, BendMesh(l.B.dents.empty() ? cut : DentMesh(cut, l.B.dents), l.B.bend));  // Q26 stretch, Q29
    AddLips(out, l.B.lip);
    return out;
}

}  // namespace nvd
