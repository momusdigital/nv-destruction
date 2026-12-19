// Host tests for the cutter, the rules and the damage record (no game). tests/run.sh builds and runs them.
#include "../core/tiles.h"
#include "../core/openings.h"
#include "../core/cut.h"
#include "../core/record.h"
#include "../core/pieces.h"
#include "../core/rules.h"
#include "../core/shell.h"
#include <chrono>
#include <cstdio>
#include <tuple>

using namespace nvd;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                     \
    do                                                       \
    {                                                        \
        if (cond)                                            \
            ++g_pass;                                        \
        else                                                 \
        {                                                    \
            ++g_fail;                                        \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                        \
            std::printf("\n");                               \
        }                                                    \
    } while (0)

// A plank wall: 2 m wide (x), 4 cm thick (y), 1 m high (z): 140 x 2.8 x 70 units.
static Mesh Plank() { return Box(0, 0, 0, 140, 2.8f, 70); }

static Frame FrameOf(const Mesh& m)
{
    float lo[3], hi[3];
    Bounds(m, lo, hi);
    Frame f;
    MakeFrame(lo, hi, f);
    return f;
}

// Fraction of sample points on a grid inside [u0,u1]x[v0,v1] that a line along the thin axis is blocked at.
static float BlockedShare(const Mesh& m, const Frame& f, float u0, float v0, float u1, float v1, int n = 12)
{
    int b = 0, all = 0;
    for (int a = 0; a < n; ++a)
        for (int c = 0; c < n; ++c)
        {
            float pu = u0 + (u1 - u0) * (a + 0.5f) / n, pv = v0 + (v1 - v0) * (c + 0.5f) / n;
            b += Blocked(m, f, pu, pv);
            ++all;
        }
    return (float)b / all;
}

// No gaps: every edge used by one triangle only (an open border) lies along another such edge. The cutter leaves
// T-junctions where a face's pieces meet a rim edge split differently; those close the surface all the same.
static bool Watertight(const Mesh& m)
{
    struct E { float a[3], b[3]; };
    std::unordered_map<std::string, int> count;
    std::unordered_map<std::string, E> edge;
    auto key = [&](const float* pa, const float* pb) {
        long q[6] = {std::lround(pa[0] * 1000), std::lround(pa[1] * 1000), std::lround(pa[2] * 1000),
                     std::lround(pb[0] * 1000), std::lround(pb[1] * 1000), std::lround(pb[2] * 1000)};
        if (std::make_tuple(q[0], q[1], q[2]) > std::make_tuple(q[3], q[4], q[5]))
            std::swap(q[0], q[3]), std::swap(q[1], q[4]), std::swap(q[2], q[5]);
        char buf[128];
        std::snprintf(buf, sizeof buf, "%ld,%ld,%ld|%ld,%ld,%ld", q[0], q[1], q[2], q[3], q[4], q[5]);
        return std::string(buf);
    };
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
        for (int e = 0; e < 3; ++e)
        {
            const float* pa = m.v[m.idx[t + e]].p;
            const float* pb = m.v[m.idx[t + (e + 1) % 3]].p;
            std::string k = key(pa, pb);
            count[k]++;
            E x;
            std::memcpy(x.a, pa, 12), std::memcpy(x.b, pb, 12);
            edge[k] = x;
        }
    std::vector<E> open;
    for (auto& kv : count)
        if (kv.second == 1)
            open.push_back(edge[kv.first]);
    auto onSeg = [](const float* p, const E& s) {
        float d[3] = {s.b[0] - s.a[0], s.b[1] - s.a[1], s.b[2] - s.a[2]};
        float l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (l2 < 1e-12f)
            return false;
        float t = ((p[0] - s.a[0]) * d[0] + (p[1] - s.a[1]) * d[1] + (p[2] - s.a[2]) * d[2]) / l2;
        if (t < -1e-4f || t > 1 + 1e-4f)
            return false;
        float q[3] = {s.a[0] + d[0] * t - p[0], s.a[1] + d[1] * t - p[1], s.a[2] + d[2] * t - p[2]};
        return q[0] * q[0] + q[1] * q[1] + q[2] * q[2] < 1e-5f;
    };
    for (size_t i = 0; i < open.size(); ++i)
    {
        // the middle of this open edge must lie on another open edge (the other side of a T-junction)
        float mid[3] = {(open[i].a[0] + open[i].b[0]) / 2, (open[i].a[1] + open[i].b[1]) / 2, (open[i].a[2] + open[i].b[2]) / 2};
        bool ok = false;
        for (size_t j = 0; j < open.size() && !ok; ++j)
            ok = j != i && onSeg(mid, open[j]);
        if (!ok)
            return false;
    }
    return true;
}

static void TestFrame()
{
    Mesh p = Plank();
    Frame f = FrameOf(p);
    CHECK(f.k == 1, "thin axis %d", f.k);
    float lo[3], hi[3];
    Bounds(p, lo, hi);
    Frame g;
    CHECK(MakeFrame(lo, hi, g) < 0.3f, "a plank is a panel");
    Mesh rock = Box(0, 0, 0, 100, 90, 80);
    Bounds(rock, lo, hi);
    CHECK(MakeFrame(lo, hi, g) > 0.3f, "a rock is a lump");
}

static void TestRoundHole()
{
    Mesh p = Plank();
    Frame f = FrameOf(p);
    // u is z? f.u = (k+1)%3 = 2 (z), f.v = 0 (x)
    std::vector<Outline> holes{Ngon(35, 70, 5, 8)};  // (u=z 35, v=x 70)
    size_t rims = 0;
    Mesh c = CutPanel(p, f, holes, kCell, true, &rims);
    CHECK(!Blocked(c, f, 35, 70), "a line through the hole's middle passes");
    CHECK(Blocked(c, f, 35, 80), "10 units off it is blocked");
    CHECK(Blocked(c, f, 35, 64.5f), "just outside the octagon (r 5, apothem 4.6) is blocked");
    CHECK(rims == 8, "8 rim quads, got %zu", rims);
    CHECK(Watertight(c), "the cut plank is closed (front, back, sides and rim meet)");
    CHECK(c.v.size() < 65535, "fits a 16-bit mesh");
    // the rim's texture comes from the wall's own surface: its UVs sit inside the wall's UV range
    float ulo = 1e9, uhi = -1e9;
    for (const Vtx& v : p.v)
        ulo = std::min(ulo, v.uv[0]), uhi = std::max(uhi, v.uv[0]);
    bool inRange = true;
    for (const Vtx& v : c.v)
        inRange &= v.uv[0] >= ulo - 1e-4f && v.uv[0] <= uhi + 1e-4f;
    CHECK(inRange, "rim UVs from the surface");
}

static void TestEdgeAndOverlap()
{
    Mesh p = Plank();
    Frame f = FrameOf(p);
    // a hole half off the bottom edge (z = 0): the side face gets cut, rims only where there is wall
    // (turned a little: a corner exactly on the edge leaves a hair-thin open seam; rounds' holes are turned at random)
    std::vector<Outline> holes{Ngon(1.3f, 30, 6, 8, 0.2f)};
    size_t rims = 0;
    Mesh c = CutPanel(p, f, holes, kCell, true, &rims);
    CHECK(!Blocked(c, f, 1, 30), "the notch passes");
    CHECK(rims >= 4 && rims <= 6, "rims only on the part in the wall: %zu", rims);
    CHECK(Watertight(c), "notched plank closed");
    // two overlapping holes: no rim inside the other
    std::vector<Outline> two{Ngon(35, 60, 5, 8), Ngon(35, 66, 5, 8)};
    rims = 0;
    Mesh d = CutPanel(p, f, two, kCell, true, &rims);
    CHECK(rims < 16 && rims >= 10, "overlapping holes share no rim: %zu", rims);
    CHECK(!Blocked(d, f, 35, 63), "between them passes");
}

static Record PlankRecord(const char* mat = "thin wood")
{
    Mesh p = Plank();
    Frame f = FrameOf(p);
    Record r;
    InitPanel(r, f, MaterialByName(mat), 1234);
    // up is z = the frame's u axis
    r.upU = 1, r.upV = 0;
    return r;
}

static Round R556() { Round r; r.energy = 1770; r.cls = 3; r.diameterMm = 5.56f; return r; }
static Round R9() { Round r; r.energy = 550; r.cls = 1; r.diameterMm = 9; return r; }
static Round R308() { Round r; r.energy = 3430; r.cls = 4; r.diameterMm = 7.62f; return r; }
static Round RGauss() { Round r; r.energy = 40000; r.cls = 6; r.diameterMm = 2; return r; }
static Round RBuck() { Round r; r.energy = 280; r.cls = 0; r.diameterMm = 8.4f; r.pellets = 9; return r; }

static void TestRules()
{
    CHECK(std::fabs(Pressure(0.25f, 1.f) - 356) < 2, "frag at 1 m %.1f", Pressure(0.25f, 1.f));
    CHECK(std::fabs(Pressure(0.25f, 2.f) - 73) < 2, "frag at 2 m %.1f", Pressure(0.25f, 2.f));
    CHECK(std::fabs(Pressure(0.25f, 0.8f) - 594) < 6, "frag at 0.8 m %.1f", Pressure(0.25f, 0.8f));
    // the shipped thresholds (retuned 17 Dec: DESIGN.md 4)
    auto kpa = [](const char* m) { return MaterialByName(m)->kPa; };
    float wood = OpensWithin(0.25f, kpa("thin wood")), metal = OpensWithin(0.25f, kpa("sheet metal")),
          rock = OpensWithin(0.25f, kpa("rock"));
    CHECK(wood > 1.0f && wood < 1.25f, "frag opens thin wood within about 1.1 m: %.2f", wood);
    CHECK(metal > 0.9f && metal < 1.1f, "sheet metal 1 m: %.2f", metal);
    CHECK(OpensWithin(0.25f, kpa("sandbag")) < 0.8f && OpensWithin(0.25f, kpa("cinder block")) < 0.7f,
          "sandbags and cinder block: a frag against them only");
    CHECK(rock > 0.55f && rock < 0.8f, "rock touching only (0.7 m): %.2f", rock);
    float mw = OpensWithin(1.5f, kpa("thin wood"));
    CHECK(mw > 1.8f && mw < 2.2f, "missile opens wood within about 2 m: %.2f", mw);
    CHECK(std::fabs(OpensWithin(0.25f, 35) - 2.9f) < 0.3f, "the old 35 kPa: frag within about 3 m (the fit itself)");
    float fat = OpensWithin(100.f, 700);
    CHECK(fat > 4.5f && fat < 6.5f, "Fat Man opens rock within 5.5 m: %.2f", fat);
    CHECK(MaterialFor(9, Shape::Panel) && std::string(MaterialFor(9, Shape::Panel)->name) == "thin wood", "wood");
    CHECK(MaterialFor(0, Shape::Lump) && std::string(MaterialFor(0, Shape::Lump)->name) == "rock", "stone lump: rock");
    CHECK(MaterialFor(0, Shape::Panel) && std::string(MaterialFor(0, Shape::Panel)->name) == "cinder block", "stone panel");
    // the 16 Dec crash: dirt, sand and cloth hits on a lump (a canyon rubble pile) threw from a null name
    bool threw = false;
    try
    {
        threw = MaterialFor(2, Shape::Lump) || MaterialFor(18, Shape::Lump) || MaterialFor(1, Shape::Lump);
    }
    catch (...)
    {
        threw = true;
    }
    CHECK(!threw, "dirt, sand and cloth lumps: no material, no throw");
    CHECK(!MaterialFor(5, Shape::Panel), "thick metal never breaks");
    CHECK(MaterialFor(9, Shape::Lump) && std::string(MaterialFor(9, Shape::Lump)->name) == "solid wood", "D21: wood lumps are solid wood");
    CHECK(MaterialFor(12, Shape::Lump) && std::string(MaterialFor(12, Shape::Lump)->name) == "solid wood", "D21: heavy wood lumps too");
    CHECK(!MaterialByName("solid wood")->panelOk, "solid wood is for lumps only");
    // concrete is STONE in New Vegas (audit/CONCRETE.md C1): a stone lump is rock only if its model is one
    auto sorted = [](int havok, Shape s, const char* path) { const Material* m = MaterialFor(SortStone(havok, s, path), s); return std::string(m ? m->name : "none"); };
    CHECK(sorted(0, Shape::Lump, "architecture\\paradisefalls\\parkinglot\\jerseybarricade01.nif") == "concrete", "jersey barrier (STONE): concrete");
    CHECK(sorted(0, Shape::Lump, "clutter\\junk\\cinderblock01static.nif") == "concrete", "cinder block lump (STONE): concrete");
    CHECK(sorted(10, Shape::Lump, "architecture\\urban\\pillar01.nif") == "concrete", "heavy stone lump: concrete");
    CHECK(sorted(0, Shape::Lump, "landscape\\rocks\\rockcanyon12.nif") == "rock", "canyon rock: rock");
    CHECK(sorted(0, Shape::Lump, "landscape\\boulders\\desertboulder01.nif") == "rock", "boulder: rock");
    CHECK(sorted(0, Shape::Lump, "architecture\\cliffs\\cliffwall01.nif") == "rock", "cliff: rock");
    CHECK(sorted(0, Shape::Panel, "architecture\\urban\\lowwall01.nif") == "cinder block", "stone panel: cinder block");
    CHECK(sorted(9, Shape::Panel, "architecture\\doornoenter\\doorbarricade.nif") == "thin wood", "wood unchanged");
    float hr = HoleRadius(R556());
    CHECK(hr >= kMinHoleRadius && hr < 1.5f, "5.56 hole radius %.2f units", hr);  // patch 4: floor 1.4
}


// D21 (the creator, 19 Dec): wood lumps chip and bite like concrete; posts and beams are panels; what grows never breaks.
static void TestWoodLumps()
{
    CHECK(PlantModel("landscape\\plants\\joshuatree01.nif") && PlantModel("plants\\yucca01.nif") &&
              PlantModel("nv\\trees\\deadtree02.nif") && PlantModel("clutter\\treestump01.nif"),
          "trees, yuccas and stumps are plants");
    CHECK(!PlantModel("clutter\\woodplanksgroup01.nif") && !PlantModel("architecture\\goodsprings\\nv_fencepickburntpost01.nif"),
          "plank piles and fence posts are not");
    CHECK(PostShape(10, 10, 117), "a fence post 10 x 10 x 117: a post");
    CHECK(PostShape(13, 16, 194), "a rail 13 x 16 x 194: a beam");
    CHECK(!PostShape(40, 90, 140), "a plank pile 40 x 90 x 140: a lump");
    CHECK(!PostShape(44, 60, 290), "too thick for a post (60 units middle): a lump");
    Mesh pile = Box(-45, -70, 0, 45, 70, 40);
    float lo[3], hi[3];
    Bounds(pile, lo, hi);
    Frame f;
    MakeFrame(lo, hi, f);
    auto round = [](int cls, float j) { Round rd; rd.cls = cls; rd.energy = j; return rd; };
    float nrm[3] = {1, 0, 0}, a[3] = {45, -40, 20}, c[3] = {45, 30, 20};
    Record r;
    InitLump(r, f, MaterialByName("solid wood"), 3);
    LumpHit p9 = HitLump(r, a, nrm, round(1, 548), 1);
    CHECK(p9.chip && !p9.bite, "9mm (class 1, 548 J) splinters a dent, radius %.1f", p9.r);
    Record r2;
    InitLump(r2, f, MaterialByName("solid wood"), 3);
    LumpHit p308 = HitLump(r2, a, nrm, round(4, 3430), 1);
    CHECK(p308.chip && !p308.bite && p308.r > p9.r, ".308 a bigger dent (%.1f over %.1f), no bite", p308.r, p9.r);
    LumpHit p50 = HitLump(r2, c, nrm, round(5, 16600), 2);
    CHECK(p50.bite && p50.r > 11.f && p50.r < 15.f, ".50 (class 5, 16,600 J) bites, radius %.1f", p50.r);
    Round laser = round(3, 3000);
    laser.heat = true;
    Record r3;
    InitLump(r3, f, MaterialByName("solid wood"), 3);
    CHECK(!HitLump(r3, a, nrm, laser, 1).chip, "heat: nothing on a lump (D9)");
    Swing sw = MeleeSwing(2, 24, false);
    CHECK(SwingLump(r3, a, nrm, sw, 4).chip, "a sledgehammer chips solid wood");
}

static void TestGrid()
{
    {   // four 5.56 in one spot open the square (DESIGN.md 3)
        Record r = PlankRecord();
        int opened = 0;
        for (int i = 0; i < 3; ++i)
            opened += HitPanel(r, 35, 70, R556()).opened;
        CHECK(opened == 0, "three 5.56 don't open a square");
        PanelHit h = HitPanel(r, 35, 70, R556());
        CHECK(h.through && h.opened == 1, "the fourth opens it (opened %d)", h.opened);
        CHECK(std::fabs(h.taken - 1770 * 0.33f) < 1, "a through round leaves a third: %.0f J", h.taken);
        CHECK(r.holes.size() == 4, "four holes");
    }
    {   // 9mm stops: five open a square, no holes
        Record r = PlankRecord();
        int opened = 0;
        for (int i = 0; i < 4; ++i)
            opened += HitPanel(r, 35, 70, R9()).opened;
        CHECK(opened == 0 && r.holes.empty(), "four 9mm: dents only");
        CHECK(HitPanel(r, 35, 70, R9()).opened == 1, "the fifth 9mm opens the square");
    }
    {
        Record r = PlankRecord();
        HitPanel(r, 35, 70, R308());
        CHECK(HitPanel(r, 35, 70, R308()).opened == 1, ".308: two open a square");
    }
    {   // gauss: 13,300 J opens a cluster about 30 cm wide
        Record r = PlankRecord();
        PanelHit h = HitPanel(r, 35, 70, RGauss());
        int w = LargestOpening(r);
        CHECK(h.opened >= 5 && w >= 3 && w <= 5, "gauss cluster: %d squares, %d across", h.opened, w);
    }
    {   // buckshot close up: 9 x 280 J stopped = 2,520 J into one square opens it
        Record r = PlankRecord();
        PanelHit h = HitPanel(r, 35, 70, RBuck());
        CHECK(!h.through && h.opened == 1, "buckshot opens the square hit (%d)", h.opened);
    }
    {   // sheet metal: 5.56 class 3 goes through; 9mm class 1 doesn't
        Record r = PlankRecord("sheet metal");
        CHECK(HitPanel(r, 35, 70, R556()).through, "5.56 through sheet metal");
        CHECK(!HitPanel(r, 35, 70, R9()).through, "9mm stopped by sheet metal");
    }
    {   // sandbags: nothing goes through
        Record r = PlankRecord("sandbag");
        CHECK(!HitPanel(r, 35, 70, R308()).through, ".308 stopped by sandbags");
    }
}

static void TestPanelMesh()
{
    Record r = PlankRecord();
    for (int i = 0; i < 4; ++i)
        HitPanel(r, 38.5f, 73.5f, R556());
    PruneHoles(r);
    CHECK(r.holes.empty(), "the four holes are inside the open square: pruned (%zu left)", r.holes.size());
    Mesh p = Plank();
    std::vector<Outline> o = PanelOutlines(r, false);  // plain squares (bRagged=0)
    size_t rims = 0;
    Mesh c = CutPanel(p, r.f, o, kCell, true, &rims);
    int i, j;
    r.CellAt(38.5f, 73.5f, i, j);
    float cu = r.u0 + (i + 0.5f) * kCell, cv = r.v0 + (j + 0.5f) * kCell;
    CHECK(BlockedShare(c, r.f, cu - 3, cv - 3, cu + 3, cv + 3) == 0, "the open square passes everywhere inside");
    CHECK(BlockedShare(c, r.f, cu + 4, cv - 3, cu + 10, cv + 3) == 1, "the square beside it is whole");
    CHECK(Watertight(c), "closed");
    CHECK(rims == 4, "4 rim quads round a square: %zu", rims);
}

// Ragged edges (record.h RaggedShapes; the creator, 13 Dec: square openings looked "too artificial"). One open square
// in the plank: inside open, a band up to 6 cm deep round it partly bitten (uneven bumps, not a line), the wood past the
// bumps whole, the surface closed, the same shapes every time, and InRagged (rounds and rays) agreeing with the mesh.
static void TestRagged()
{
    Record r = PlankRecord();
    for (int i = 0; i < 4; ++i)
        HitPanel(r, 38.5f, 73.5f, R556());
    PruneHoles(r);
    int i, j;
    r.CellAt(38.5f, 73.5f, i, j);
    float cu = r.u0 + (i + 0.5f) * kCell, cv = r.v0 + (j + 0.5f) * kCell, h = kCell * 0.5f;
    std::vector<Outline> o = PanelOutlines(r), o2 = PanelOutlines(r);
    bool same = o.size() == o2.size();
    for (size_t k = 0; same && k < o.size(); ++k)
        same = o[k].u == o2[k].u && o[k].v == o2[k].v;
    CHECK(same, "the same teeth at every rebuild");
    CHECK(o.size() == 1, "one square: its ragged shape only: %zu", o.size());
    size_t rims = 0;
    Mesh c = CutPanel(Plank(), r.f, o, kCell, true, &rims);
    CHECK(BlockedShare(c, r.f, cu - 3, cv - 3, cu + 3, cv + 3) == 0, "inside the square open");
    float deep = kCell * (kBulgeMax + kCornerOut) + 0.05f;
    // each side's band: the first 4.5 cm into the neighbour (sampled away from the corners)
    float band[4] = {BlockedShare(c, r.f, cu + h, cv - h + 0.5f, cu + h + deep, cv + h - 0.5f, 24),
                     BlockedShare(c, r.f, cu - h - deep, cv - h + 0.5f, cu - h, cv + h - 0.5f, 24),
                     BlockedShare(c, r.f, cu - h + 0.5f, cv + h, cu + h - 0.5f, cv + h + deep, 24),
                     BlockedShare(c, r.f, cu - h + 0.5f, cv - h - deep, cu + h - 0.5f, cv - h, 24)};
    bool ragged = true;
    for (float b : band)
        ragged = ragged && b > 0.2f && b < 0.9f;
    CHECK(ragged, "each side bitten in part: %.2f %.2f %.2f %.2f", band[0], band[1], band[2], band[3]);
    CHECK(BlockedShare(c, r.f, cu + h + deep + 0.1f, cv - h, cu + h + kCell, cv + h) == 1, "the wood past the teeth whole");
    CHECK(Watertight(c), "closed");
    CHECK(rims > 4 && rims < 40, "rims follow the bumps: %zu", rims);
    int bad = 0, all = 0;
    for (float pu = cu - 2 * kCell; pu <= cu + 2 * kCell; pu += 0.37f)
        for (float pv = cv - 2 * kCell; pv <= cv + 2 * kCell; pv += 0.37f)
        {
            int a, b;
            bool open = (r.CellAt(pu, pv, a, b) && r.state[r.Index(a, b)] != kSolid) || InRagged(r, pu, pv);
            bad += (Blocked(c, r.f, pu, pv) == open);
            ++all;
        }
    CHECK(bad * 100 < all, "InRagged agrees with the cut mesh: %d of %d points differ", bad, all);
}

// The lab's stress case (13 Dec: 117 ms rebuilds with the first ragged try): a barricade-sized panel (205 x 175 units,
// 750 squares) with about half its squares open, scattered, as 600 rounds spread over it leave it. Long plank triangles.
static void TestRaggedScattered()
{
    Mesh p;
    for (int side = 0; side < 2; ++side)
        for (int b = 0; b < 9; ++b)
        {
            uint32_t base = (uint32_t)p.v.size();
            for (int q = 0; q < 4; ++q)
            {
                Vtx x;
                x.p[0] = (q == 1 || q == 2) ? 205.f : 0.f;
                x.p[2] = (b * 175.f / 9 + ((q >= 2) ? 175.f / 9 : 0));
                x.p[1] = side ? 2.8f : 0;
                x.n[1] = side ? 1.f : -1.f;
                p.v.push_back(x);
            }
            p.idx.insert(p.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    Frame f = FrameOf(p);
    Record r;
    InitPanel(r, f, MaterialByName("thin wood"), 77);
    Rng g(5);
    for (size_t c = 0; c < r.state.size(); ++c)
        if (g.F() < 0.48f)
            r.state[c] = 1;  // open
    auto o = PanelOutlines(r);
    Grid grid = PanelGrid(r);
    auto t0 = std::chrono::steady_clock::now();
    size_t rims = 0;
    Mesh c = CutPanel(p, r.f, o, kCell, true, &rims, &grid);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    auto op = PanelOutlines(r, false);
    t0 = std::chrono::steady_clock::now();
    Mesh c0 = CutPanel(p, r.f, op, kCell, true, nullptr, &grid);
    double ms0 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    t0 = std::chrono::steady_clock::now();
    Mesh cn = CutPanel(p, r.f, o, kCell, false, nullptr, &grid);
    double msn = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("ragged scattered: cut only %.1f ms (%zu tris), so rims %.1f ms\n", msn, cn.Tris(), ms - msn);
    std::printf("ragged scattered: %d of %zu open, %zu outlines -> %zu tris, %zu rims in %.1f ms (plain: %zu outlines, %zu tris, %.1f ms)\n",
                r.OpenCells(), r.state.size(), o.size(), c.Tris(), rims, ms, op.size(), c0.Tris(), ms0);
    CHECK(c.Tris() < 20000, "tris %zu", c.Tris());
    CHECK(ms < 3 * ms0 + 5, "cut in %.1f ms (plain %.1f)", ms, ms0);
}

static void TestPieces()
{
    // cut the base of the plank (up = u, the bottom row is i = 0): the whole top falls as one piece (the creator, 13 Dec)
    Record r = PlankRecord();
    for (int j = 0; j < r.nv; ++j)
        r.state[r.Index(0, j)] = kOpen;
    auto pieces = Collapse(r);
    CHECK(pieces.size() == 1, "cut base: one piece: %zu", pieces.size());
    if (pieces.size() != 1)
        return;
    PieceShape s = ShapeOf(r, pieces[0]);
    CHECK(s.squares == (r.nu - 1) * r.nv, "the whole top: %d", s.squares);
    const Frame& f = r.f;
    // nv-visuals patch 10: 1 unit in from its squares' edges
    CHECK(std::fabs((s.box.c[f.u] - s.box.h[f.u]) - (r.u0 + kCell + 1.f)) < 0.01f, "its box starts above the cut row");
    CHECK(std::fabs((s.box.c[f.u] + s.box.h[f.u]) - (f.hi[f.u] - 1.f)) < 0.01f, "and ends at the top");
    CHECK(std::fabs(s.box.h[f.k] * 2 - f.Thick()) < 0.01f || f.Thick() < 1.f, "full thickness");
    CHECK(s.kg > kPieceMinKg && s.kg < 200.f, "thin wood top weighs %.1f kg", s.kg);
    // a barricade-deep panel (20 cm bounds, 14 units) of thin wood: 1.5 inch boards, not the bounds' depth
    {
        Record d = r;
        d.f.hi[d.f.k] = d.f.lo[d.f.k] + 14.f;
        PieceShape ds = ShapeOf(d, pieces[0]);
        float area = ds.squares * kCell * kCell / (70.f * 70.f);
        CHECK(std::fabs(ds.kg - area * 0.0381f * 500.f) < 0.5f, "deep thin wood: %.1f kg for %.2f m2 at 1.5 in", ds.kg, area);
        CHECK(ds.box.h[d.f.k] * 2 > 13.f, "its box keeps the full depth");
    }
    Record only = PieceOnly(r, pieces[0]);
    int solid = 0;
    for (uint8_t st : only.state)
        solid += st == kSolid;
    CHECK(solid == s.squares, "piece-only record: %d solid", solid);
    CHECK(StandingBoxes(r).empty(), "nothing left standing");
    // a hole in the middle: what stands is 4 boxes covering every solid square
    Record h = PlankRecord();
    int ci = h.nu / 2, cj = h.nv / 2;
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b)
            h.state[h.Index(ci + a, cj + b)] = kOpen;
    auto rects = MergeRects(h, [&](int c) { return h.state[c] == kSolid; });
    int area = 0;
    for (const SqRect& q : rects)
        area += (q.i1 - q.i0 + 1) * (q.j1 - q.j0 + 1);
    CHECK(rects.size() == 4, "hole: 4 boxes: %zu", rects.size());
    CHECK(area == (int)h.state.size() - 4, "boxes cover the solid squares: %d", area);
    // heavier materials weigh more; the cap holds
    Record c = PlankRecord("concrete");
    for (int j = 0; j < c.nv; ++j)
        c.state[c.Index(0, j)] = kOpen;
    auto cp = Collapse(c);
    CHECK(cp.size() == 1 && ShapeOf(c, cp[0]).kg > s.kg, "concrete top heavier");
    float in[3];
    float hh[3] = {1, 2, 3};
    BoxInertia(6, hh, in);
    CHECK(std::fabs(in[0] - 26.f) < 0.01f && std::fabs(in[2] - 10.f) < 0.01f, "box inertia");
}

static void TestCollapse()
{
    // shoot a line across the plank at 50 cm high (u = z): the part above falls
    Record r = PlankRecord();
    int row = 5;
    for (int i = 0; i < r.nv; ++i)
    {
        int c = r.Index(row, i);
        r.state[c] = kOpen;
    }
    auto pieces = Collapse(r);
    CHECK(pieces.size() == 1, "one piece falls: %zu", pieces.size());
    int fallen = 0;
    for (uint8_t s : r.state)
        fallen += s == kFallen;
    CHECK(fallen == (r.nu - row - 1) * r.nv, "everything above the line: %d of %d", fallen, (r.nu - row - 1) * r.nv);
    // a hole in the middle only: nothing falls
    Record q = PlankRecord();
    q.state[q.Index(5, 10)] = kOpen;
    CHECK(Collapse(q).empty(), "a hole alone drops nothing");
    // chop the bottom row except one square at the left edge: the top gives way (D18, the creator 18 Dec; was Q5's
    // "a few squares can stay up")
    Record b = PlankRecord();
    for (int i = 1; i < b.nv; ++i)
        b.state[b.Index(0, i)] = kOpen;
    CHECK(Collapse(b).size() == 1, "held up by one square of the base: it falls (D18)");
    // half the base left: it stands
    Record hb = PlankRecord();
    for (int i = hb.nv / 2; i < hb.nv; ++i)
        hb.state[hb.Index(0, i)] = kOpen;
    CHECK(Collapse(hb).empty(), "half the base: it stands");
    // a row 5 squares up shot to a fifth of its width: what's above falls, what's below stays
    Record m = PlankRecord();
    for (int i = 0; i < m.nv; ++i)
        if (i % 5)
            m.state[m.Index(5, i)] = kOpen;
    auto mp = Collapse(m);
    int mf = 0, below = 0;
    for (size_t c = 0; c < m.state.size(); ++c)
        mf += m.state[c] == kFallen, below += m.state[c] == kSolid && (int)c % m.nu < 5;
    CHECK(!mp.empty() && mf >= (m.nu - 6) * m.nv, "a row shot to a fifth: the top falls (%d fell)", mf);
    CHECK(below == 5 * m.nv, "below the row stands: %d", below);
    Record allb = PlankRecord();
    for (int i = 0; i < allb.nv; ++i)
        allb.state[allb.Index(0, i)] = kOpen;
    CHECK(Collapse(allb).size() == 1, "chop the whole base: it falls (D11)");
    // lying flat: never
    Record flat = PlankRecord();
    flat.upU = 0, flat.upV = 0;
    for (int i = 0; i < flat.nv; ++i)
        flat.state[flat.Index(5, i)] = kOpen;
    CHECK(Collapse(flat).empty(), "flat panels don't fall");
}

// The creator, 18 Dec (a minigun into a barricade's middle board): splinters hung in the air and the boards above
// spanned the gap. Support now runs through the wood really left (D18).
static void TestFloating()
{
    // a line of round holes across the plank 5 squares up, close enough to cut it through: the top falls
    Record r = PlankRecord();
    float u = r.u0 + 5.5f * kCell;
    for (float v = r.v0 + 0.5f; v < r.v0 + r.nv * kCell; v += 1.6f)
        r.holes.push_back({u, v, 1.4f});
    auto t0 = std::chrono::steady_clock::now();
    auto p = Collapse(r);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int fell = 0;
    for (uint8_t st : r.state)
        fell += st == kFallen;
    CHECK(!p.empty() && fell >= (r.nu - 7) * r.nv, "round holes cut a row through: the top falls (%d fell, %.1f ms)", fell, ms);
    // the same holes spread out (a hole every 10 cm): it stands with only the holes counted (fSplinter 1); with patch
    // 10's splintering (3: 6 cm around each) a full line of them across the plank cuts it; every 20 cm still stands
    {
        const float keep = SupportSplinter();
        SupportSplinter() = 1.f;
        Record s2 = PlankRecord();
        for (float v = s2.v0 + 3.f; v < s2.v0 + s2.nv * kCell; v += 7.f)
            s2.holes.push_back({u, v, 1.4f});
        CHECK(Collapse(s2).empty(), "scattered holes, fSplinter 1: it stands");
        SupportSplinter() = 3.f;
        Record s3 = PlankRecord();
        for (float v = s3.v0 + 3.f; v < s3.v0 + s3.nv * kCell; v += 7.f)
            s3.holes.push_back({u, v, 1.4f});
        CHECK(!Collapse(s3).empty(), "a hole every 10 cm across, fSplinter 3: the top falls (patch 10)");
        Record s4 = PlankRecord();
        for (float v = s4.v0 + 3.f; v < s4.v0 + s4.nv * kCell; v += 14.f)
            s4.holes.push_back({u, v, 1.4f});
        CHECK(Collapse(s4).empty(), "a hole every 20 cm across, fSplinter 3: it stands");
        SupportSplinter() = keep;
    }
    // a model with gaps: two boards (u 0-30 and 34-60, a 4-unit gap), up = u. Intact: nothing falls, the gap holds no
    // wood; cut the lower board's top edge... a ragged hole row across the upper board's bottom: the upper board falls
    Mesh m;
    auto quad = [&](float z0, float z1) {
        uint32_t b0 = (uint32_t)m.v.size();
        float pts[4][2] = {{z0, 0}, {z1, 0}, {z1, 60}, {z0, 60}};
        for (auto& q : pts)
        {
            Vtx x;
            x.p[0] = q[0], x.p[1] = q[1], x.p[2] = 0;
            m.v.push_back(x);
            Vtx y = x;
            y.p[2] = 2;
            m.v.push_back(y);
        }
        uint32_t f[6] = {0, 2, 4, 0, 4, 6};
        for (uint32_t k : f)
            m.idx.push_back(b0 + k);
        for (uint32_t k : f)
            m.idx.push_back(b0 + k + 1);
    };
    quad(0, 30), quad(34, 60);
    Frame f = FrameOf(m);
    Record g;
    InitPanel(g, f, MaterialByName("thin wood"), 9);
    g.upU = f.u == 0 ? 1.f : 0.f, g.upV = f.v == 0 ? 1.f : 0.f;
    AddWood(g, m);
    FinishWood(g);
    int air = 0, wood = 0;
    for (size_t c = 0; c < g.state.size(); ++c)
        air += Bits(WoodBits(g, (int)c)) < 16, wood += Bits(WoodBits(g, (int)c));
    CHECK(air > 0 && wood > 0, "the wood map sees the gap: %d squares part air", air);
    CHECK(Collapse(g).empty(), "two boards with a gap, intact: nothing falls");
    // an L: a full-width lower board (up 0-30) and a half-width upper one (up 30-60, across 0-30): air beside the upper
    // board. Intact: no standing box over the air. A row of the lower board cut: the top falls, air and all (18 Dec:
    // air left standing kept boxes in thin air that pinned the fallen top)
    m = Mesh();
    auto quad2 = [&](float z0, float z1, float y0, float y1) {
        uint32_t b0 = (uint32_t)m.v.size();
        float pts[4][2] = {{z0, y0}, {z1, y0}, {z1, y1}, {z0, y1}};
        for (auto& q : pts)
        {
            Vtx x;
            x.p[0] = q[0], x.p[1] = q[1], x.p[2] = 0;
            m.v.push_back(x);
            Vtx y = x;
            y.p[2] = 2;
            m.v.push_back(y);
        }
        uint32_t fi[6] = {0, 2, 4, 0, 4, 6};
        for (uint32_t k : fi)
            m.idx.push_back(b0 + k);
        for (uint32_t k : fi)
            m.idx.push_back(b0 + k + 1);
    };
    quad2(0, 30, 0, 60), quad2(30, 60, 0, 30);
    Frame fl = FrameOf(m);
    Record el;
    InitPanel(el, fl, MaterialByName("thin wood"), 9);
    el.upU = fl.u == 0 ? 1.f : 0.f, el.upV = fl.v == 0 ? 1.f : 0.f;
    AddWood(el, m);
    FinishWood(el);
    CHECK(Collapse(el).empty(), "an L of boards, intact: nothing falls");
    size_t nb = StandingBoxes(el).size();
    CHECK(nb >= 2 && nb <= 3, "an L of boards: its standing boxes leave the air out (%zu boxes)", nb);
    std::vector<float> hl;
    float low = SquareHeights(el, hl);
    for (size_t c = 0; c < el.state.size(); ++c)
        if ((int)std::floor((hl[c] - low) / kCell + 0.25f) == 2)
            el.state[c] = kOpen;
    auto pl = Collapse(el);
    int above = 0, standingAbove = 0, airFell = 0;
    for (size_t c = 0; c < el.state.size(); ++c)
        if ((int)std::floor((hl[c] - low) / kCell + 0.25f) > 2)
            ++above, standingAbove += el.state[c] == kSolid, airFell += el.state[c] == kFallen && WoodBits(el, (int)c) == 0;
    CHECK(pl.size() == 1 && standingAbove == 0 && airFell > 0, "an L cut below: one piece, nothing above stands (%d of %d), air went with it (%d)",
          standingAbove, above, airFell);
}

static void TestCollisionBoxes()
{
    Record r = PlankRecord();
    auto boxes = SolidBoxes(r);
    CHECK(boxes.size() == 1, "an unhurt plank is one box: %zu", boxes.size());
    for (int c = 0; c < 4; ++c)
        r.state[r.Index(4 + c % 2, 9 + c / 2)] = kOpen;
    boxes = SolidBoxes(r);
    CHECK(boxes.size() >= 3 && boxes.size() <= 5, "a 20 cm gap: a few boxes: %zu", boxes.size());
    CHECK(LargestOpening(r) == 2, "opening 2 squares across");
}

static void TestLump()
{
    Mesh rock = Box(0, 0, 0, 100, 90, 80);  // about 1.4 x 1.3 x 1.1 m
    float lo[3], hi[3];
    Bounds(rock, lo, hi);
    Frame f;
    MakeFrame(lo, hi, f);
    Record r;
    InitLump(r, f, MaterialByName("rock"), 77);
    float edge[3] = {100, 45, 60}, nrm[3] = {1, 0, 0};
    LumpHit h9 = BiteLump(r, edge, nrm, 550, 1);
    CHECK(!h9.bite, "9mm: no bite on rock");
    LumpHit hg = BiteLump(r, edge, nrm, 40000, 2);
    CHECK(hg.bite && hg.r > 20 && hg.r < 28, "gauss bite radius %.1f units (about 20 cm)", hg.r);
    size_t cav = 0;
    auto t0 = std::chrono::steady_clock::now();
    Mesh c = CutLump(rock, LumpBites(r), kCell * 1.5f, &cav);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(cav > 10, "a cavity: %zu triangles", cav);
    CHECK(!InsideMesh(c, r.bites[0].c), "the bite's middle is now outside the rock");
    float mid[3] = {50, 45, 40};
    CHECK(InsideMesh(c, mid), "the rock's middle is still inside");
    CHECK(ms < 200, "bite cut in %.1f ms", ms);
    {
        // NV Ballistics' patch: InsideMesh with the axis index gives the old answer at every point (a car's rebuild went
        // from seconds to milliseconds with it, 14 Dec)
        AxisIndex ix;
        ix.Build(c);
        int same = 0, total = 0, in = 0;
        float lo[3], hi[3];
        Bounds(c, lo, hi);
        uint32_t seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; };
        for (int i = 0; i < 4000; ++i)
        {
            float p[3];
            for (int k = 0; k < 3; ++k)
                p[k] = lo[k] - 5 + (hi[k] - lo[k] + 10) * rnd();
            const bool a = InsideMesh(c, p), b = InsideMesh(c, p, &ix);
            same += a == b, in += a, ++total;
        }
        CHECK(same == total && in > 200, "patch: indexed InsideMesh agrees at %d of %d points (%d inside)", same, total, in);
    }
    {
        // NV Ballistics' patch: cavities kept between rebuilds give the same mesh as cutting afresh, bite after bite
        // (bites near each other remake the cavities they meet, far ones are reused)
        Record rr = r;
        LumpCache lc;
        bool sameAll = true;
        size_t n0 = rr.bites.size();
        const float spots[5][3] = {{edge[0], edge[1], edge[2]}, {edge[0] + 4, edge[1], edge[2] + 3}, {0, 45, 40}, {100, 45, 40}, {50, 0, 40}};
        for (int k = 0; k < 5; ++k)
        {
            float nk[3] = {0, 0, 0};
            const float* sp = spots[k];
            int ax = k < 2 ? 0 : k < 4 ? 0 : 1;
            nk[ax] = (k == 3) ? 1.f : -1.f;
            BiteLump(rr, sp, nk, 40000, 2);
            std::vector<Convex> bs = LumpBites(rr);
            Mesh fresh = CutLump(rock, bs, kCell * 1.5f);
            Mesh kept = CutLump(rock, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &lc);
            sameAll = sameAll && fresh.idx == kept.idx && fresh.v.size() == kept.v.size() &&
                      std::memcmp(fresh.v.data(), kept.v.data(), fresh.v.size() * sizeof(Vtx)) == 0;
        }
        CHECK(sameAll, "patch: cached and fresh cavities give the same mesh");
        CHECK(rr.bites.size() > n0 + 1 && lc.reused > 0,
              "patch: cached cavities give the same mesh over %zu bites (%zu reused, %zu made)", rr.bites.size(), lc.reused, lc.made);
    }
    {
        // nv-visuals patch 12: blasts into one spot (the creator's grenades into a rock): cavities that newer bites meet are
        // judged again, not made again. The mesh matches cutting afresh (same area within 0.5%, same inside/outside at
        // sample points), each blast makes one new cavity, and the tenth costs about what the first did.
        Mesh big = Box(0, 0, 0, 300, 240, 180);
        float blo[3], bhi[3];
        Bounds(big, blo, bhi);
        Frame bf;
        MakeFrame(blo, bhi, bf);
        Record br;
        InitLump(br, bf, MaterialByName("rock"), 9);
        LumpCache lc;
        auto area = [](const Mesh& m) {
            double a = 0;
            for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
            {
                const float* p0 = m.v[m.idx[t]].p;
                const float* p1 = m.v[m.idx[t + 1]].p;
                const float* p2 = m.v[m.idx[t + 2]].p;
                float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
                float c[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                a += 0.5 * std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
            }
            return a;
        };
        bool close = true;
        int agree = 0, total = 0;
        double firstMs = 0, lastMs = 0, worstDiff = 0;
        for (int k = 0; k < 10; ++k)
        {
            float c[3] = {-30.f + (k % 3) * 12.f, 120.f + (k % 2) * 18.f, 90.f + (k % 4) * 9.f};
            BlastLump(br, c, 0.6f, 200 + k);
            std::vector<Convex> bs = LumpBites(br);
            auto t0 = std::chrono::steady_clock::now();
            Mesh kept = CutLump(big, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &lc);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            (k == 0 ? firstMs : lastMs) = ms;
            Mesh fresh = CutLump(big, bs, kCell * 1.5f);
            double af = area(fresh), ak = area(kept), diff = std::fabs(af - ak) / af;
            worstDiff = std::max(worstDiff, diff);
            close = close && diff < 0.005;
            AxisIndex ixf, ixk;
            ixf.Build(fresh), ixk.Build(kept);
            uint32_t seed = 777 + k;
            auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; };
            for (int i = 0; i < 1500; ++i)
            {
                float q[3] = {-40 + 140 * rnd(), 60 + 120 * rnd(), 40 + 100 * rnd()};
                agree += InsideMesh(fresh, q, &ixf) == InsideMesh(kept, q, &ixk), ++total;
            }
        }
        CHECK(br.bites.size() >= 4 && lc.rejudged > 0 && lc.made == br.bites.size(),
              "patch 12: %zu blasts in one spot: %zu cavities made, %zu judged again", br.bites.size(), lc.made, lc.rejudged);
        CHECK(close, "patch 12: judged-again cavities match fresh ones (worst area difference %.3f%%)", worstDiff * 100);
        CHECK(agree >= total * 0.997, "patch 12: inside/outside agrees at %d of %d points", agree, total);
        std::printf("patch 12: first blast %.1f ms, last %.1f ms\n", firstMs, lastMs);
    }
    {
        // bite walls take the model's own vertex colour (canyon rocks darken by vertex colour: bites came out pale)
        Mesh tinted = rock;
        tinted.hasC = true;
        for (Vtx& x : tinted.v)
            x.c[0] = x.c[1] = x.c[2] = 0.7f, x.c[3] = 1;
        Mesh tc = CutLump(tinted, LumpBites(r), kCell * 1.5f);
        bool allTinted = tc.v.size() > tinted.v.size();
        for (const Vtx& x : tc.v)
            allTinted = allTinted && std::fabs(x.c[0] - 0.7f) < 1e-4f;
        CHECK(allTinted, "bite walls take the model's vertex colour (%zu verts)", tc.v.size());
    }
    {
        // a Gauss round into a jersey barrier's end (44 x 135 x 57 units): a bite made to fit what's left of the 40%,
        // not refused (NV Ballistics' play test, 14 Dec: "core (none)" every time end-on)
        float jlo[3] = {0, 0, 0}, jhi[3] = {135, 44, 57};
        Frame jf;
        MakeFrame(jlo, jhi, jf);
        Record jr;
        InitLump(jr, jf, MaterialByName("concrete"), 4);
        float endP[3] = {0, 22, 28}, endN[3] = {-1, 0, 0};
        LumpHit je = BiteLump(jr, endP, endN, 40000, 1);
        float budget = 0.4f * 0.6f * 135 * 44 * 57;
        CHECK(je.bite && jr.removed <= budget * 1.001f, "end-on Gauss into a jersey barrier bites, radius %.1f, %.0f of %.0f units^3",
              je.r, jr.removed, budget);
        LumpHit je2 = BiteLump(jr, endP, endN, 40000, 2);
        CHECK(!je2.bite && je2.core, "and the next one there finds the 40%% used up");
    }
    {
        // NV Ballistics' patch (14 Dec, the Gauss demo's rock holes): a cavity wall has no gaps along the rim, and it
        // takes its texture from the surface around the bite, wherever that sits on the texture sheet
        Mesh sheet = rock;
        for (Vtx& x : sheet.v)
            x.uv[0] = 0.6f + x.uv[0] * 0.05f, x.uv[1] = 0.3f + x.uv[1] * 0.05f, x.c[0] = 0.4f;
        sheet.hasC = true;
        Record rs;
        InitLump(rs, f, MaterialByName("rock"), 77);
        const float sp[3][3] = {{100, 45, 60}, {100, 20, 30}, {60, 90, 70}}, sn[3][3] = {{1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        for (int i = 0; i < 3; ++i)
            BiteLump(rs, sp[i], sn[i], 40000, 2 + i);
        std::vector<Convex> bs = LumpBites(rs);
        long tot = 0, cov = 0;
        bool uvNear = true, tint = true;
        uint32_t seed = 7;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; };
        for (size_t w = 0; w < bs.size(); ++w)
        {
            MeshBuilder mb;
            std::vector<Poly> keep;
            AddCavity(sheet, bs, w, kCell * 1.5f, TexelScale(sheet), mb, nullptr, nullptr, &keep);
            for (const Poly& t : keep)
                for (const Vtx& x : t)
                    uvNear &= x.uv[0] > 0.55f && x.uv[0] < 0.7f && x.uv[1] > 0.25f && x.uv[1] < 0.4f, tint &= std::fabs(x.c[0] - 0.4f) < 1e-3f;
            const Convex& cv = bs[w];
            for (int k = 0; k < 40000; ++k)
            {
                const Plane& pl = cv.planes[k % cv.planes.size()];
                float p[3];
                for (int a = 0; a < 3; ++a)
                    p[a] = cv.lo[a] + (cv.hi[a] - cv.lo[a]) * rnd();
                float d = pl.Side(p);
                for (int a = 0; a < 3; ++a)
                    p[a] -= pl.n[a] * d;
                bool well = cv.Contains(p, 1e-3f) && p[0] > 1 && p[0] < 99 && p[1] > 1 && p[1] < 89 && p[2] > 1 && p[2] < 79;
                for (size_t o = 0; o < bs.size() && well; ++o)
                    well = o == w || !bs[o].Contains(p, 0.5f);
                if (!well)
                    continue;
                ++tot;
                for (const Poly& t : keep)
                {
                    if (std::fabs(pl.Side(t[0].p)) > 1e-2f)
                        continue;
                    int pos = 0, neg = 0;
                    for (int e = 0; e < 3; ++e)
                    {
                        const float* a0 = t[e].p;
                        const float* a1 = t[(e + 1) % 3].p;
                        float ab[3] = {a1[0] - a0[0], a1[1] - a0[1], a1[2] - a0[2]}, ap[3] = {p[0] - a0[0], p[1] - a0[1], p[2] - a0[2]};
                        float c3 = (ab[1] * ap[2] - ab[2] * ap[1]) * pl.n[0] + (ab[2] * ap[0] - ab[0] * ap[2]) * pl.n[1] +
                                   (ab[0] * ap[1] - ab[1] * ap[0]) * pl.n[2];
                        pos += c3 >= -1e-3f, neg += c3 <= 1e-3f;
                    }
                    if (pos == 3 || neg == 3)
                    {
                        ++cov;
                        break;
                    }
                }
            }
        }
        CHECK(tot > 5000 && cov * 1000 >= tot * 999, "patch: cavity walls cover %ld of %ld points inside the rock", cov, tot);
        CHECK(uvNear && tint, "patch: cavity walls take the texture and colour of the surface around the bite");
    }
    // the core: bites stop short of the middle third, and stop after 40% of the volume
    for (int i = 0; i < 40; ++i)
    {
        float p[3] = {100, 10.f + (i % 7) * 12, 10.f + (i / 7) * 12};
        BiteLump(r, p, nrm, 40000, 10 + i);
    }
    bool clear = true;
    for (const BiteRec& b : r.bites)
        clear &= CoreDistance(r, b.c) >= b.r * 1.15f - 1e-3f;
    CHECK(clear, "no bite reaches the core");
    float vol = 100 * 90 * 80;
    CHECK(r.removed <= 0.4f * vol * 0.6f + 1, "volume cap: %.0f of %.0f", r.removed, vol);
    // blasts: a frag grenade touching the rock bites it, at 2 m it doesn't
    Record b;
    InitLump(b, f, MaterialByName("rock"), 5);
    float far[3] = {100 + 140, 45, 40}, near[3] = {100 + 20, 45, 40};
    CHECK(BlastLump(b, far, 0.25f, 1) == 0, "frag at 2 m: nothing on rock");
    CHECK(BlastLump(b, near, 0.25f, 2) == 1, "frag at 0.3 m: a bite");
}

// Chips on concrete (the creator, 13 Dec: 5.56 and .308 take small visible chips).
static void TestChips()
{
    Mesh jersey = Box(-22, -68, 0, 22, 67, 57);  // a jersey barrier's bounds
    float lo[3], hi[3];
    Bounds(jersey, lo, hi);
    Frame f;
    MakeFrame(lo, hi, f);
    Record r;
    InitLump(r, f, MaterialByName("concrete"), 9);
    auto round = [](int cls, float j) { Round rd; rd.cls = cls; rd.energy = j; return rd; };
    float nrm[3] = {1, 0, 0};
    float a[3] = {22, -40, 20}, b[3] = {22, -10, 20}, c[3] = {22, 20, 20}, d[3] = {22, 45, 40};
    CHECK(!HitLump(r, a, nrm, round(1, 548), 1).chip && r.bites.empty(), "9mm (class 1): only the game's mark");
    {
        // NV Ballistics' patch: class 2 chips from 300 J; class 3+ bites from 4,000 J (the .45-70), else chips
        Record r2;
        InitLump(r2, f, MaterialByName("concrete"), 9);
        CHECK(HitLump(r2, a, nrm, round(2, 1552), 1).chip, "patch: 12.7mm (class 2) chips");
        LumpHit hs = HitLump(r2, c, nrm, round(3, 4600), 2);
        CHECK(hs.bite && hs.r > 9.f, "patch: the Sequoia's .45-70 (class 3, 4,600 J) bites, radius %.1f", hs.r);
        Record r3;
        InitLump(r3, f, MaterialByName("rock"), 9);
        LumpHit r50 = HitLump(r3, c, nrm, round(5, 16000), 1);
        CHECK(r50.bite, "patch: a .50 (class 5, 16,000 J) bites rock, radius %.1f", r50.r);
        Record r4;
        InitLump(r4, f, MaterialByName("rock"), 9);
        LumpHit rs = HitLump(r4, c, nrm, round(3, 4600), 1);
        Record r5;
        InitLump(r5, f, MaterialByName("rock"), 9);
        LumpHit rg = HitLump(r5, c, nrm, round(6, 40000), 1);
        (void)rg;
        const float bigG = BiteRadius(40000.f, 4000.f) * 1.5f, b50 = BiteRadius(16000.f, 4000.f);
        CHECK(rs.bite && rs.r >= 9.5f && rs.r <= 11.5f && bigG > 1.8f * b50,
              "patch: the Sequoia bites rock (radius %.1f, the old .50 size); Gauss %.1f, much bigger than the .50's %.1f", rs.r, bigG, b50);
        Record pnl;
        float plo[3] = {-2, -100, 0}, phi[3] = {2, 100, 150};
        Frame pf;
        MakeFrame(plo, phi, pf);
        InitPanel(pnl, pf, MaterialByName("thin wood"), 3);
        int op = OpenAround(pnl, 0, 75, 40000.f);
        CHECK(op >= 25 && OpenAround(pnl, 50, 75, 16000.f) == 0, "patch: a Gauss round opens %d squares around it; a .50 none", op);
        Record car;
        InitLump(car, f, MaterialByName("car"), 5);
        CHECK(HitLump(car, c, nrm, round(6, 40000), 1).bite && !HitLump(car, a, nrm, round(5, 16000), 2).bite,
              "patch: a Gauss round bites a car; a plain .50 doesn't");
        // M4 (19 Dec): small arms put a bullet hole the round's own size in a car body; heat and a BB gun nothing
        Record car2;
        InitLump(car2, f, MaterialByName("car"), 6);
        Round laser = round(2, 900);
        laser.heat = true;
        LumpHit h9 = HitLump(car2, a, nrm, round(1, 500), 1);
        CHECK(h9.chip && !h9.bite && std::fabs(h9.r - kMinHoleRadius) < 0.01f && !HitLump(car2, b, nrm, laser, 2).chip &&
                  !HitLump(car2, c, nrm, round(0, 50), 3).chip,
              "M4: a 9mm holes a car (radius %.1f), a laser and a BB gun don't", h9.r);
    }
    LumpHit h556 = HitLump(r, a, nrm, round(3, 1767), 2);
    CHECK(h556.chip && !h556.bite && h556.r > 2.5f && h556.r < 3.5f, "5.56: a chip, radius %.1f units", h556.r);
    LumpHit h308 = HitLump(r, b, nrm, round(4, 3432), 3);
    CHECK(h308.chip && h308.r > h556.r && h308.r <= kChipRMax, ".308: a bigger chip, radius %.1f", h308.r);
    float r0 = r.bites[0].r;
    LumpHit again = HitLump(r, a, nrm, round(3, 1767), 4);
    CHECK(again.chip && r.chips == 2 && r.bites[0].r > r0, "a round into the same dent widens it: %.1f -> %.1f", r0, r.bites[0].r);
    for (int i = 0; i < 10; ++i)
        HitLump(r, a, nrm, round(3, 1767), 40 + i);
    CHECK(r.bites[0].r <= kChipGrown + 1e-4f && r.chips == 2, "a dent stops growing at %.1f units", r.bites[0].r);
    LumpHit h50 = HitLump(r, c, nrm, round(5, 16634), 5);
    CHECK(h50.bite && !h50.chip, ".50 MG: still a bite");
    CHECK(!HitLump(r, d, nrm, [] { Round x; x.cls = 4; x.energy = 5000; x.heat = true; return x; }(), 6).chip, "lasers: no chip");
    CHECK(r.chips == 2 && r.bites.size() == 3, "2 chips and 1 bite: %d, %zu", r.chips, r.bites.size());
    // shallow: cut through at the .308 chip's middle, 1 unit in is gone, 3.5 units in is still concrete
    Mesh cut = CutLump(jersey, LumpBites(r), kCell * 1.5f);
    float in1[3] = {21, -10, 20}, in3[3] = {18.5f, -10, 20};
    CHECK(!InsideMesh(cut, in1) && InsideMesh(cut, in3), "a chip is shallow: 1 unit in is gone, 3 units in is still concrete");
    // a light machine gun's worth: capped, and the cut stays quick
    Record m;
    InitLump(m, f, MaterialByName("concrete"), 11);
    Rng g(3);
    for (int i = 0; i < 400; ++i)
    {
        float p[3] = {22, -60 + 120 * g.F(), 5 + 47 * g.F()};
        HitLump(m, p, nrm, round(3, 1767), 100 + i);
    }
    auto t0 = std::chrono::steady_clock::now();
    Mesh mc = CutLump(jersey, LumpBites(m), kCell * 1.5f);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(m.chips == kMaxChips, "400 rounds: %d chips (cap %d)", m.chips, kMaxChips);
    CHECK(ms < 8 && mc.Tris() < 6000, "cut with %d chips: %.1f ms, %zu triangles", m.chips, ms, mc.Tris());
}

static void TestBlastPanel()
{
    // retuned 17 Dec (thin wood 280 kPa): a frag 1 m in front of a 2 x 1 m plank opens a patch about 1 m across
    Record r = PlankRecord();
    float c[3] = {70, -70, 35};  // 1 m in front of the plank's middle
    int n = BlastPanel(r, c, 0.25f);
    CHECK(n > 20 && n < r.nu * r.nv / 2, "frag at 1 m: a patch, not the plank: %d of %d", n, r.nu * r.nv);
    Record t = PlankRecord();
    float c0[3] = {70, -21, 35};  // 0.3 m: about 2 m across, most of the plank
    int n0 = BlastPanel(t, c0, 0.25f);
    CHECK(n0 > n && n0 > t.nu * t.nv / 2, "frag touching: most of the plank: %d", n0);
    Record m = PlankRecord("sheet metal");
    float c2[3] = {70, -84, 35};  // 1.2 m from sheet metal (350 kPa): out of reach
    CHECK(BlastPanel(m, c2, 0.25f) == 0, "frag 1.2 m from sheet metal opens nothing");
    Record s = PlankRecord("sheet metal");
    float c3[3] = {70, -35, 35};  // 0.5 m
    int n3 = BlastPanel(s, c3, 0.25f);
    CHECK(n3 > 10 && n3 < n0, "frag at 0.5 m opens a patch in sheet metal: %d", n3);
    Record sb = PlankRecord("cinder block");
    CHECK(BlastPanel(sb, c, 0.25f) == 0, "frag 1 m from cinder block: nothing");
    CHECK(BlastPanel(sb, c, 1.5f) > 0, "missile 1 m from cinder block: an opening");
    // the lab's switch (nvd blastmul): times 1/8 gives back the old 35 kPa, where the frag at 1 m opened the plank
    PanelBlastMul() = 1.f / 8;
    Record w = PlankRecord();
    int n4 = BlastPanel(w, c, 0.25f);
    PanelBlastMul() = 1.f;
    CHECK(n4 == w.nu * w.nv, "blastmul 1/8 (the old 35 kPa): the whole plank, %d of %d", n4, w.nu * w.nv);
}

// Q4 (the creator, 17 Dec): squares just outside a new opening are weakened, falling off from the edge
static int EdgeCell(const Record& r)
{
    for (int j = 1; j + 1 < r.nv; ++j)
        for (int i = 1; i + 1 < r.nu; ++i)
        {
            int c = r.Index(i, j);
            if (r.state[c] == kSolid && (r.state[c + 1] != kSolid || r.state[c - 1] != kSolid ||
                                         r.state[c + r.nu] != kSolid || r.state[c - r.nu] != kSolid))
                return c;
        }
    return -1;
}

static void TestWeakenedEdges()
{
    Record r = PlankRecord();
    float c[3] = {70, -70, 35};
    int n = BlastPanel(r, c, 0.25f);
    int e = EdgeCell(r);
    CHECK(n > 0 && e >= 0, "a frag's hole has an edge: %d open", n);
    float left = 1.f - r.energy[e] / r.mat->cellJ;
    CHECK(left > 0.35f && left < 0.5f, "the square at the hole's edge has about 40%% left: %.2f", left);
    float maxSolid = 0, farE = 0;
    int ei = e % r.nu, ej = e / r.nu;
    for (size_t k = 0; k < r.state.size(); ++k)
        if (r.state[k] == kSolid)
        {
            maxSolid = std::max(maxSolid, r.energy[k]);
            int ki = (int)k % r.nu, kj = (int)k / r.nu;
            if (std::abs(ki - ei) + std::abs(kj - ej) > 12)
                farE = std::max(farE, r.energy[k] * (std::abs(ki - ei) > 12 ? 1.f : 0.f));
        }
    CHECK(maxSolid <= kWeakFloor * r.mat->cellJ + 1, "weakening alone opens nothing: most taken %.0f J", maxSolid);
    const float eu = r.u0 + (ei + 0.5f) * kCell, ev = r.v0 + (ej + 0.5f) * kCell;
    PanelHit h1 = HitPanel(r, eu, ev, R556());
    PanelHit h2 = HitPanel(r, eu, ev, R556());
    CHECK(h1.opened == 0 && h2.opened >= 1, "two 5.56 rounds at the edge open it (%d, %d)", h1.opened, h2.opened);
    Record w = PlankRecord();
    int wi = ei, wj = ej;
    const float wu = w.u0 + (wi + 0.5f) * kCell, wv = w.v0 + (wj + 0.5f) * kCell;
    int k4 = 0, opened = 0;
    while (!opened && k4 < 8)
        opened = HitPanel(w, wu, wv, R556()).opened, ++k4;
    CHECK(k4 == 4, "the same square on a whole plank took four: %d", k4);
    // the ring falls off: a square further out keeps more
    Record g = PlankRecord();
    const float gu = 0.5f * (g.f.lo[g.f.u] + g.f.hi[g.f.u]), gv = 0.5f * (g.f.lo[g.f.v] + g.f.hi[g.f.v]);
    int op = OpenAround(g, gu, gv, 40000.f);
    int gi, gj;
    g.CellAt(gu, gv, gi, gj);
    // along the plank's long side, out from the hole's middle: the first solid square, two and five further
    const bool alongU = g.nu >= g.nv;
    auto at = [&](int step) { return alongU ? g.Index(std::min(g.nu - 1, gi + step), gj) : g.Index(gi, std::min(g.nv - 1, gj + step)); };
    int s0 = 0;
    while (s0 < 40 && g.state[at(s0)] != kSolid)
        ++s0;
    float near = g.energy[at(s0)], mid = g.energy[at(s0 + 2)], far = g.energy[at(s0 + 5)];
    CHECK(op > 0 && near > mid && mid > far && far == 0, "a Gauss hole's ring: %.0f, %.0f, %.0f J going out", near, mid, far);
    // no opening, no ring
    Record m = PlankRecord("sheet metal");
    float c2[3] = {70, -84, 35};
    BlastPanel(m, c2, 0.25f);
    float any = 0;
    for (float x : m.energy)
        any = std::max(any, x);
    CHECK(any == 0, "a blast that opens nothing weakens nothing: %.0f J", any);
    (void)farE;
}

// Q2 (the creator, 17 Dec): heavy melee on a scale by the weapon's own damage (the game's records)
static void TestMelee()
{
    Swing knife = MeleeSwing(1, 15, false), blood = MeleeSwing(1, 23, true), fist = MeleeSwing(0, 0, false);
    CHECK(knife.t < 0 && blood.t < 0 && fist.t < 0, "combat knife, a bowie knife's power attack, fists: nothing");
    Swing sledge = MeleeSwing(2, 24, false), pfist = MeleeSwing(0, 40, false);
    CHECK(std::fabs(sledge.woodCm - 30) < 0.1f && std::fabs(sledge.metalCm - 15) < 0.1f && std::fabs(pfist.woodCm - 30) < 0.1f,
          "sledgehammer and power fist: 30 cm in wood, 15 in sheet metal (%.0f, %.0f, %.0f)", sledge.woodCm, sledge.metalCm, pfist.woodCm);
    Swing super_ = MeleeSwing(2, 70, false), bfist = MeleeSwing(0, 80, false);
    CHECK(std::fabs(super_.woodCm - 50) < 0.1f && std::fabs(super_.metalCm - 30) < 0.1f && std::fabs(bfist.woodCm - 50) < 0.1f,
          "super sledge and ballistic fist: 50 cm, 30 cm");
    Swing axe = MeleeSwing(2, 55, false), lance = MeleeSwing(2, 100, false), power = MeleeSwing(2, 24, true);
    CHECK(axe.woodCm > 30 && axe.woodCm < 50 && lance.woodCm > 60 && lance.woodCm < 65,
          "the fire axe (55) lands between; the thermic lance (100) past, %.0f cm", lance.woodCm);
    CHECK(std::fabs(power.woodCm - 45) < 0.1f && sledge.chipR < super_.chipR && super_.chipR <= kChipGrown,
          "a power attack 1.5x (%.0f cm); chips grow with the scale", power.woodCm);
    CHECK(MeleeSwing(3, 100, false).t < 0, "guns swung: nothing here");
    // Q6: one-handed blades by the record (knife or sword impacts) never, whatever their damage; two-handed blades and
    // one-handed weapons that aren't blades stay on the damage rule
    CHECK(MeleeSwing(1, 30, false, true).t < 0 && MeleeSwing(1, 30, true, true).t < 0 && MeleeSwing(1, 28, false, true).t < 0,
          "Blood-Nap (30) and the Machete Gladius (28), power attacks too: nothing");
    CHECK(MeleeSwing(1, 40, false, true).t < 0, "the Shishkebab (one-handed, sword impacts): nothing");
    CHECK(MeleeSwing(1, 50, false, false).woodCm > 30 && MeleeSwing(1, 37, false, false).t >= 0,
          "the Ripper (50, its own impacts) and the War Club (37) stay on the damage rule");
    CHECK(MeleeSwing(2, 81, false, true).woodCm > 50, "the Knife Spear (two-handed, knife impacts, 81) stays on the damage rule");

    // on a plank wall: a sledgehammer opens about 30 cm (3 x 3 squares) and cuts a 30 cm round hole; a super sledge 50 cm
    Record r = PlankRecord();
    const float cu = 0.5f * (r.f.lo[r.f.u] + r.f.hi[r.f.u]), cv = 0.5f * (r.f.lo[r.f.v] + r.f.hi[r.f.v]);
    int n = SwingPanel(r, cu, cv, sledge);
    CHECK(n == 9 && r.holes.size() == 1 && std::fabs(r.holes[0].r - 10.5f) < 0.1f, "sledgehammer: %d squares, hole r %.1f", n,
          r.holes.empty() ? 0.f : r.holes[0].r);
    int e = EdgeCell(r);
    CHECK(e >= 0 && r.energy[e] > 0.5f * r.mat->cellJ, "the swing's edge is weakened (Q4): %.0f J", e >= 0 ? r.energy[e] : 0.f);
    Record r2 = PlankRecord();
    int n2 = SwingPanel(r2, cu, cv, super_);
    CHECK(n2 >= 19 && n2 <= 25, "super sledge: about 50 cm, %d squares", n2);
    // two or three super sledge swings open a climb-through gap (along the plank's long side, 4 squares apart)
    Record r3 = PlankRecord();
    const bool alongU = r3.nu >= r3.nv;
    for (int k = -1; k <= 1; ++k)
        SwingPanel(r3, cu + (alongU ? k * 4 * kCell : 0), cv + (alongU ? 0 : k * 4 * kCell), super_);
    CHECK(LargestOpening(r3) >= 12 && r3.OpenCells() >= 45, "three super sledge swings: one gap %d squares long, %d open (about 50 x 130 cm)",
          LargestOpening(r3), r3.OpenCells());
    Record m = PlankRecord("sheet metal");
    int nm = SwingPanel(m, cu, cv, sledge);
    CHECK(nm >= 1 && nm <= 2 && std::fabs(m.holes[0].r - 5.25f) < 0.1f, "sledgehammer on sheet metal: a 15 cm gap (%d squares)", nm);
    Record cb = PlankRecord("cinder block"), hw = PlankRecord("heavy wood");
    CHECK(SwingPanel(cb, cu, cv, super_) == -1 && SwingPanel(hw, cu, cv, super_) == -1 && cb.holes.empty(),
          "cinder block and heavy wood: nothing");
    Record k = PlankRecord();
    CHECK(SwingPanel(k, cu, cv, knife) == -1 && k.holes.empty(), "a knife on a plank wall: nothing");

    // concrete and rock: chips, never a bite
    Mesh box = Box(0, 0, 0, 60, 60, 60);
    Frame bf = FrameOf(box);
    float pt[3] = {30, 30, 60}, nrm[3] = {0, 0, 1};
    Record con, rock, car;
    InitLump(con, bf, MaterialByName("concrete"), 7);
    InitLump(rock, bf, MaterialByName("rock"), 8);
    InitLump(car, bf, MaterialByName("car"), 9);
    LumpHit hc = SwingLump(con, pt, nrm, sledge, 1), hr = SwingLump(rock, pt, nrm, super_, 2);
    CHECK(hc.chip && !hc.bite && std::fabs(hc.r - sledge.chipR) < 0.01f && hr.chip && hr.r > hc.r,
          "a sledgehammer chips concrete (r %.1f), a super sledge rock more (r %.1f)", hc.r, hr.r);
    CHECK(!SwingLump(car, pt, nrm, super_, 3).chip && car.bites.empty(), "cars: nothing");
}

// Q1: the collapse shake (the creator's example: a 137 kg barricade top 3 m away, a short light shake; 15 m, none)
static void TestCollapseShake()
{
    Shake near = CollapseShake(137, 3 * kUnitsPerM), far = CollapseShake(137, 15 * kUnitsPerM);
    CHECK(near.felt > 0.15f && near.felt <= 0.2f && near.seconds <= 0.6f, "137 kg at 3 m: light (%.2f) and short (%.2f s)",
          near.felt, near.seconds);
    CHECK(far.felt == 0, "137 kg at 15 m: none (%.2f)", far.felt);
    Shake wall = CollapseShake(2000, 15 * kUnitsPerM), bit = CollapseShake(10, 1 * kUnitsPerM);
    CHECK(wall.felt > 0.2f && wall.strength <= kShakeMax && wall.seconds > near.seconds, "a 2 t wall at 15 m: felt (%.2f), longer",
          wall.felt);
    CHECK(bit.strength == 0, "a 10 kg piece: no shake");
    CHECK(CollapseShake(137, 9 * kUnitsPerM).felt < near.felt, "it fades with distance");
}

static void TestPerformance()
{
    // a plank wall of many triangles (a 20 x 10 grid of quads per side) with 150 round holes and 40 open squares
    Mesh p;
    p.hasTB = true;
    for (int side = 0; side < 2; ++side)
        for (int a = 0; a < 20; ++a)
            for (int b = 0; b < 10; ++b)
            {
                uint32_t base = (uint32_t)p.v.size();
                for (int q = 0; q < 4; ++q)
                {
                    Vtx x;
                    x.p[0] = (a + (q == 1 || q == 2)) * 7.f;
                    x.p[2] = (b + (q >= 2)) * 7.f;
                    x.p[1] = side ? 2.8f : 0;
                    x.n[0] = 0, x.n[1] = side ? 1.f : -1.f, x.n[2] = 0;
                    x.uv[0] = x.p[0] * 0.01f, x.uv[1] = x.p[2] * 0.01f;
                    p.v.push_back(x);
                }
                p.idx.insert(p.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
    Record r = PlankRecord();
    Rng g(9);
    for (int i = 0; i < 150; ++i)
        HitPanel(r, 5 + g.F() * 60, 5 + g.F() * 130, R556());
    PruneHoles(r);
    auto o = PanelOutlines(r);
    auto t0 = std::chrono::steady_clock::now();
    size_t rims = 0;
    Mesh c = CutPanel(p, r.f, o, kCell, true, &rims);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("perf: %zu tris, %zu outlines (%d squares open) -> %zu tris, %zu verts, %zu rim quads in %.1f ms\n",
                p.Tris(), o.size(), r.OpenCells(), c.Tris(), c.v.size(), rims, ms);
    CHECK(ms < 250, "cut in %.1f ms", ms);
    CHECK(c.v.size() < 65535, "fits 16-bit: %zu", c.v.size());
}

// Long plank triangles (one quad per plank per side, as the barricade's collision-free mesh has) with 600 rounds spread
// over it: the grid split keeps the cut small (lab 13 Dec: 440,000 triangles without it).
static void TestPlankStress(int rounds)
{
    Mesh p;
    for (int side = 0; side < 2; ++side)
        for (int b = 0; b < 7; ++b)
        {
            uint32_t base = (uint32_t)p.v.size();
            for (int q = 0; q < 4; ++q)
            {
                Vtx x;
                x.p[0] = (q == 1 || q == 2) ? 70.f : 0.f;
                x.p[2] = (b * 20 + ((q >= 2) ? 20 : 0)) * 1.f;
                x.p[1] = side ? 2.8f : 0;
                x.n[1] = side ? 1.f : -1.f;
                x.uv[0] = x.p[0] * 0.01f, x.uv[1] = x.p[2] * 0.01f;
                p.v.push_back(x);
            }
            p.idx.insert(p.idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    Record r = PlankRecord();
    Rng g(11);
    for (int i = 0; i < rounds; ++i)
        HitPanel(r, 3 + g.F() * 64, 3 + g.F() * 134, R556());
    PruneHoles(r);
    CHECK(r.holes.size() <= kMaxRoundHoles, "round holes capped: %zu", r.holes.size());
    auto o = PanelOutlines(r);
    Grid grid = PanelGrid(r);
    auto t0 = std::chrono::steady_clock::now();
    Mesh c = CutPanel(p, r.f, o, kCell, true, nullptr, &grid);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("plank stress: %d rounds, %zu outlines (%d squares open) -> %zu tris, %zu verts in %.1f ms\n", rounds, o.size(),
                r.OpenCells(), c.Tris(), c.v.size(), ms);
    CHECK(c.Tris() < 20000, "tris %zu", c.Tris());
    {
        // the cache: cutting again with one more hole, from the cache, gives the same mesh as without it
        CutCache cache;
        CutPanel(p, r.f, o, kCell, true, nullptr, &grid, &cache);
        auto o2 = o;
        o2.push_back(Ngon(30, 70, 1.2f, 8, 0.3f));
        auto t1 = std::chrono::steady_clock::now();
        Mesh a = CutPanel(p, r.f, o2, kCell, true, nullptr, &grid, &cache);
        double cms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        Mesh b = CutPanel(p, r.f, o2, kCell, true, nullptr, &grid);
        CHECK(a.Tris() == b.Tris() && a.v.size() == b.v.size(), "cached %zu/%zu vs %zu/%zu (%.2f ms)", a.Tris(), a.v.size(),
              b.Tris(), b.v.size(), cms);
    }
    CHECK(c.v.size() < 65535, "verts %zu", c.v.size());
    CHECK(ms < 60, "%.1f ms", ms);
}

// nv-visuals patch 10 (18 Dec): a minigun sweep drops a barricade's top sooner; a jagged cut's piece box stays off the
// standing squares; the stump's collision ends at its sound edge.
static void TestPatch10()
{
    {
        // a frag 1 m in front of the barricade's middle: the hole (D14, about 1 m), not the top. The Q4 ring around it
        // (weakened, not hit) keeps carrying (lab 18 Dec: counted, the whole top fell)
        Frame fb;
        fb.k = 0, fb.u = 1, fb.v = 2;
        const float blo[3] = {-115, -104, 0}, bhi[3] = {-101, 101, 175};
        std::memcpy(fb.lo, blo, sizeof blo), std::memcpy(fb.hi, bhi, sizeof bhi);
        Record b;
        InitPanel(b, fb, MaterialByName("thin wood"), 4321);
        b.upU = 0, b.upV = 1;
        float at[3] = {-108 - 70, 0, 87};
        int opened = BlastPanel(b, at, 0.25f);
        size_t fell = 0;
        for (auto& p : Collapse(b))
            fell += p.size();
        CHECK(opened > 20 && fell == 0, "a frag 1 m from a barricade: a hole (%d squares), the top stays (%zu fell)", opened, fell);
    }
    // a 2.9 m x 2.5 m barricade (14 x 205 x 175 units, as DoorBarricade.NIF), up = v; a level sweep of 5mm rounds
    // (640 J, through) across its middle with 10 cm of spread: before patch 10, 227-293 rounds
    Frame f;
    f.k = 0, f.u = 1, f.v = 2;
    const float lo[3] = {-115, -104, 0}, hi[3] = {-101, 101, 175};
    std::memcpy(f.lo, lo, sizeof lo), std::memcpy(f.hi, hi, sizeof hi);
    Round rd;
    rd.energy = 640, rd.cls = 4, rd.diameterMm = 5;
    int worst = 0;
    for (int t = 0; t < 5; ++t)
    {
        Record r;
        InitPanel(r, f, MaterialByName("thin wood"), 1234 + t);
        r.upU = 0, r.upV = 1;
        uint32_t g = 77u + t;
        auto nrm = [&]() {  // a normal deviate (Box-Muller on a small LCG)
            auto uni = [&]() { g = g * 1664525u + 1013904223u; return ((g >> 8) + 0.5f) / 16777216.f; };
            return std::sqrt(-2.f * std::log(uni())) * std::cos(6.2831853f * uni());
        };
        int fellAt = 0;
        for (int k = 0; k < 1000 && !fellAt; ++k)
        {
            float ph = (k % 80) / 40.f, x = ph < 1 ? ph : 2 - ph;
            HitPanel(r, -100 + 200 * x + 7.f * nrm(), 87 + 7.f * nrm(), rd, 1);
            PruneHoles(r);
            for (auto& p : Collapse(r))
                if (p.size() > 100)
                {
                    fellAt = k + 1;
                    // the piece's box holds no square still standing
                    PieceShape ps = ShapeOf(r, p);
                    int inside = 0;
                    for (int j = 0; j < r.nv; ++j)
                        for (int i = 0; i < r.nu; ++i)
                        {
                            float cu = r.u0 + (i + 0.5f) * kCell, cv = r.v0 + (j + 0.5f) * kCell;
                            inside += r.state[r.Index(i, j)] == kSolid && std::fabs(cu - ps.box.c[f.u]) < ps.box.h[f.u] &&
                                      std::fabs(cv - ps.box.c[f.v]) < ps.box.h[f.v];
                        }
                    CHECK(inside == 0, "sweep %d: the top's box holds %d standing squares", t, inside);
                    CHECK(ps.squares > 100 && ps.box.h[f.u] > 60.f, "sweep %d: the box still spans the top (%.0f wide)", t,
                          ps.box.h[f.u] * 2);
                    // the stump's boxes reach no higher than its sound squares
                    std::vector<uint8_t> top = TopFrail(r);
                    float boxTop = -1e30f, soundTop = -1e30f;
                    for (const PieceBox& b : StandingBoxes(r))
                        boxTop = std::max(boxTop, b.c[f.v] + b.h[f.v]);
                    for (size_t c = 0; c < r.state.size(); ++c)
                        if (r.state[c] == kSolid && !r.frail[c])
                            soundTop = std::max(soundTop, r.v0 + ((int)c / r.nu + 1) * kCell);
                    CHECK(boxTop <= soundTop + 0.01f, "sweep %d: stump boxes end at %.0f, sound wood at %.0f", t, boxTop, soundTop);
                }
        }
        CHECK(fellAt > 0 && fellAt < 150, "sweep %d: the top falls after %d rounds (was 227-293)", t, fellAt);
        worst = std::max(worst, fellAt);
    }
    std::printf("patch 10 sweep: the top falls within %d rounds\n", worst);
    // a single burst into one spot doesn't bring a barricade down
    Record one;
    InitPanel(one, f, MaterialByName("thin wood"), 99);
    one.upU = 0, one.upV = 1;
    for (int k = 0; k < 30; ++k)
    {
        HitPanel(one, (k % 5) * 3.f, 87 + (k / 5) * 3.f, rd, 1);
        PruneHoles(one);
        for (auto& p : Collapse(one))
            CHECK(p.size() < 20, "30 rounds in one spot: only splinters fall (%zu)", p.size());
    }
}

// nv-visuals patch 13 (the creator, 19 Dec: "class vehicles as sheet metal"): a vehicle's shell by side, and sheet
// metal held at its edges.
static void TestPatch13()
{
    // a trailer-like box: 1048 long (x), 280 wide (y), 299 high (z), open shell (no inner faces)
    Mesh box = Box(-632, -163, -4, 416, 117, 295);
    float lo[3], hi[3];
    Bounds(box, lo, hi);
    std::vector<const Mesh*> ms{&box};
    Shell sh = FindShell(ms, lo, hi);
    CHECK(sh.sides.size() == 5, "five sides, no underside: %zu", sh.sides.size());
    CHECK(sh.side[4] < 0 && sh.side[5] >= 0 && sh.side[2] >= 0 && sh.side[3] >= 0, "roof and both long sides found");
    std::vector<Mesh> parts;
    Mesh rest;
    SplitShell(box, sh, parts, rest);
    size_t tris = rest.Tris();
    for (const Mesh& m : parts)
        tris += m.Tris();
    CHECK(tris == box.Tris(), "every triangle in one part: %zu of %zu", tris, box.Tris());
    CHECK(rest.Tris() == 2, "the underside stays as it is: %zu", rest.Tris());
    const ShellSide& left = sh.sides[sh.side[2]];
    CHECK(left.f.k == 1 && left.f.hi[1] - left.f.lo[1] >= kShellMinThick - 1e-3f, "the left side's slab: k %d", left.f.k);
    // a seat inside: its triangles stay out of every side
    Mesh seat = Box(-100, -40, 40, -40, 40, 100);
    Mesh both = box;
    AppendMesh(both, seat);
    SplitShell(both, sh, parts, rest);
    CHECK(rest.Tris() == 2 + seat.Tris(), "a seat 120 units in stays out of the sides: rest %zu", rest.Tris());
    // a hole through the left side cuts the left wall only, not the right one (a panel framed by the whole box would)
    Record lr;
    InitPanel(lr, left.f, MaterialByName("sheet metal"), 5);
    lr.edgeHeld = true;
    Round rd;
    rd.cls = 5, rd.energy = 600, rd.diameterMm = 5;
    HitPanel(lr, 0.f, 150.f, rd, 1);
    SplitShell(box, sh, parts, rest);
    Grid g = PanelGrid(lr);
    Mesh cut = CutPanel(parts[sh.side[2]], lr.f, PanelOutlines(lr, true), kCell, true, nullptr, &g, nullptr);
    Mesh right = parts[sh.side[3]];
    float rlo[3], rhi[3], clo[3], chi[3];
    Bounds(right, rlo, rhi);
    Bounds(cut, clo, chi);
    CHECK(chi[1] < 0 && rlo[1] > 100, "the cut stays on the left wall (cut y up to %.0f)", chi[1]);
    CHECK(BlockedShare(cut, lr.f, -1, 149, 1, 151, 4) < 0.5f, "the hole shows");
    // edge-held sheet: a band shot across the middle drops nothing (it hangs from its edges); a ring cut free drops
    // the disc inside, roof or wall alike
    Frame pf;
    float plo[3] = {0, 0, 0}, phi[3] = {210, 1, 140};
    MakeFrame(plo, phi, pf);
    for (int roof = 0; roof < 2; ++roof)
    {
        Record a;
        InitPanel(a, pf, MaterialByName("sheet metal"), 9);
        a.edgeHeld = true;
        a.upU = roof ? 0.f : 0.f, a.upV = roof ? 0.f : 1.f;
        for (int i = 0; i < a.nu; ++i)
            a.state[a.Index(i, a.nv / 2)] = kOpen;
        CHECK(Collapse(a).empty(), "edge-held, band across (%s): nothing falls", roof ? "roof" : "wall");
        Record b;
        InitPanel(b, pf, MaterialByName("sheet metal"), 9);
        b.edgeHeld = true;
        b.upU = 0, b.upV = roof ? 0.f : 1.f;
        const int ci = b.nu / 2, cj = b.nv / 2;
        for (int j = cj - 4; j <= cj + 4; ++j)
            for (int i = ci - 4; i <= ci + 4; ++i)
                if (std::max(std::abs(i - ci), std::abs(j - cj)) == 4)
                    b.state[b.Index(i, j)] = kOpen;
        auto pc = Collapse(b);
        CHECK(pc.size() == 1 && pc[0].size() >= 49, "edge-held, ring cut (%s): the inside falls (%zu pieces, %zu squares)",
              roof ? "roof" : "wall", pc.size(), pc.empty() ? (size_t)0 : pc[0].size());
        Record c;
        InitPanel(c, pf, MaterialByName("sheet metal"), 9);
        c.upU = 0, c.upV = 1;
        for (int i = 0; i < c.nu; ++i)
            c.state[c.Index(i, c.nv / 2)] = kOpen;
        if (!roof)
            CHECK(Collapse(c).size() == 1, "held from below (the old rule): the band drops the top");
    }
    // patch 14: what's left of a crate's face when it falls apart, as connected parts: a band across splits it in two
    {
        Mesh face = Box(0, 0, 0, 110, 2, 156);
        Record r;
        InitPanel(r, FrameOf(face), MaterialByName("thin wood"), 3);
        CHECK(SolidParts(r).size() == 1, "a whole face is one part: %zu", SolidParts(r).size());
        const int jb = r.nv / 2;
        for (int i = 0; i < r.nu; ++i)
            r.state[r.Index(i, jb)] = kOpen;
        auto parts = SolidParts(r);
        size_t n = 0;
        for (auto& q : parts)
            n += q.size();
        CHECK(parts.size() == 2 && (int)n == r.nu * (r.nv - 1), "a band across: %zu parts, %zu squares", parts.size(), n);
    }
    // a blast beside a deep side: measured from its outside face (skinK), it opens; from the slab's middle, 36 units
    // further in, it doesn't
    {
        Mesh wall = Box(0, 0, 0, 420, 72, 210);
        Frame wf = FrameOf(wall);
        Record a, b;
        InitPanel(a, wf, MaterialByName("sheet metal"), 5);
        InitPanel(b, wf, MaterialByName("sheet metal"), 5);
        CHECK(wf.k == 1, "the deep side's thin axis is y: %d", wf.k);
        b.skinK = wf.lo[wf.k];
        const float at[3] = {210.f, -60.f, 105.f};  // 60 units (0.86 m) outside the face, a frag
        const int na = BlastPanel(a, at, 0.25f), nb = BlastPanel(b, at, 0.25f);
        CHECK(na == 0 && nb > 0, "a frag 0.86 m from the face: middle %d, face %d squares", na, nb);
    }
    // a piece made from its corner of the grid (CropRecord + CropMesh + the four rectangles past it) is the same mesh
    // as one made from the whole panel
    {
        Mesh wall = Box(0, 0, 0, 420, 2, 210);  // 6 x 3 m, 2 units thick
        Frame wf = FrameOf(wall);
        Record b;
        InitPanel(b, wf, MaterialByName("sheet metal"), 9);
        b.edgeHeld = true;
        b.upU = 0, b.upV = 1;
        Round r5;
        r5.cls = 5, r5.energy = 600, r5.diameterMm = 5;
        for (int k = 0; k < 6; ++k)
            HitPanel(b, 100.f + 3.f * k, 205.f + 5.f * k, r5, 1);
        const int ci = b.nu / 2, cj = b.nv / 2;
        for (int j = cj - 5; j <= cj + 5; ++j)
            for (int i = ci - 5; i <= ci + 5; ++i)
                if (std::max(std::abs(i - ci), std::abs(j - cj)) == 5)
                    b.state[b.Index(i, j)] = kOpen;
        auto pc = Collapse(b);
        CHECK(pc.size() == 1, "the ring frees one piece: %zu", pc.size());
        if (pc.size() == 1)
        {
            auto areaOf = [](const Mesh& m) {
                double a = 0;
                for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
                {
                    const float *A = m.v[m.idx[t]].p, *B = m.v[m.idx[t + 1]].p, *C = m.v[m.idx[t + 2]].p;
                    float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
                    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                    a += 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                }
                return a;
            };
            Record whole = PieceOnly(b, pc[0]);
            Grid gw = PanelGrid(whole);
            Mesh full = CutPanel(wall, whole.f, PanelOutlines(whole, true), kCell, true, nullptr, &gw, nullptr);
            std::vector<int> cr;
            Record lc = CropRecord(b, pc[0], 2, cr);
            Record only = PieceOnly(lc, cr);
            std::vector<Outline> outs = PanelOutlines(only, true);
            SquareSpan sp = SpanOf(only, cr);
            const float B = 1e5f, ulo = only.u0 + std::min(1, sp.i0) * kCell, uhi = only.u0 + (only.nu - std::min(1, only.nu - 1 - sp.i1)) * kCell;
            const float vlo = only.v0 + std::min(1, sp.j0) * kCell, vhi = only.v0 + (only.nv - std::min(1, only.nv - 1 - sp.j1)) * kCell;
            outs.push_back(Rect(-B, -B, ulo, B)), outs.push_back(Rect(uhi, -B, B, B));
            outs.push_back(Rect(-B, -B, B, vlo)), outs.push_back(Rect(-B, vhi, B, B));
            Grid gc = PanelGrid(only);
            Mesh nearT = CropMesh(wall, only);
            Mesh crop = CutPanel(nearT, only.f, outs, kCell, true, nullptr, &gc, nullptr);
            const double af = areaOf(full), ac = areaOf(crop);
            CHECK(af > 0 && std::fabs(af - ac) < 0.01 * af, "cropped piece mesh = whole-panel piece mesh: area %.0f vs %.0f", ac, af);
            CHECK(lc.nu * lc.nv < b.nu * b.nv / 4, "the crop is small: %d of %d squares", lc.nu * lc.nv, b.nu * b.nv);
        }
    }
}


// nv-visuals patch 15 (the creator, 19 Dec: a stop sign took no holes): SignStop02's plate is set at an angle to its post,
// so its box is 20 x 46 x 152 (thin ratio 0.44), a lump. Its flat faces are found as panels and the post stays out.
static void TestPatch15()
{
    Mesh sign = Box(-1, 7, 0, 1, 9, 150);  // the post
    const float A[3] = {-23, -2, 95}, B[3] = {23, 18, 95}, Cc[3] = {23, 18, 150}, D[3] = {-23, -2, 150};
    auto tri = [&](const float* a, const float* b, const float* c, float off) {
        for (const float* q : {a, b, c})
        {
            Vtx x{};
            x.p[0] = q[0] - 0.4f * off, x.p[1] = q[1] + 0.9f * off, x.p[2] = q[2];
            sign.idx.push_back((uint32_t)sign.v.size());
            sign.v.push_back(x);
        }
    };
    tri(A, B, Cc, 0.f), tri(A, Cc, D, 0.f);    // the face
    tri(A, Cc, B, -0.6f), tri(A, D, Cc, -0.6f);  // the back, 0.6 behind
    float lo[3], hi[3];
    Bounds(sign, lo, hi);
    Frame f;
    CHECK(MakeFrame(lo, hi, f) > 0.3f, "the angled sign is a lump by its box");
    std::vector<const Mesh*> ms{&sign};
    Shell sh = FindShell(ms, lo, hi);
    CHECK(!sh.sides.empty(), "the plate is found as faces: %zu", sh.sides.size());
    float plateArea = 0;
    for (const ShellSide& sd : sh.sides)
    {
        CHECK(sd.f.k == 1, "every face is across the plate's thin way (y): k %d", sd.f.k);
        plateArea += sd.area;
    }
    const float want = 2.f * std::sqrt(46.f * 46.f + 20.f * 20.f) * 55.f;  // both sides of the plate
    CHECK(plateArea > 0.9f * want, "the faces hold the plate: %.0f of %.0f", plateArea, want);
    std::vector<Mesh> parts;
    Mesh rest;
    SplitShell(sign, sh, parts, rest);
    size_t inFaces = 0;
    for (const Mesh& m : parts)
        inFaces += m.Tris();
    CHECK(inFaces >= 4, "the plate's triangles are in the faces: %zu", inFaces);
}

// nv-visuals patch 16 (the creator, 19 Dec: "virtually unlimited number of holes ... I don't want to ever see a bullet
// hole be sort of consumed by a mesh"): big cuts split into tiles that each fit the game's 16-bit limits; no merging;
// a new hole changes only the tiles near it; small holes are hexagons.
static size_t TileTris(const std::vector<TileMesh>& ts)
{
    size_t n = 0;
    for (const TileMesh& t : ts)
        n += t.m.Tris();
    return n;
}
static double MeshArea(const Mesh& m)
{
    double a = 0;
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3)
    {
        const float *A = m.v[m.idx[t]].p, *B = m.v[m.idx[t + 1]].p, *C = m.v[m.idx[t + 2]].p;
        float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        float x = e1[1] * e2[2] - e1[2] * e2[1], y = e1[2] * e2[0] - e1[0] * e2[2], z = e1[0] * e2[1] - e1[1] * e2[0];
        a += 0.5 * std::sqrt(x * x + y * y + z * z);
    }
    return a;
}
static void TestPatch16()
{
    CHECK(HoleSides(1.4f) == 6 && HoleSides(2.5f) == 6 && HoleSides(3.f) == 8, "small holes hexagons, big ones octagons");
    auto listStitch = [](const std::vector<uint32_t>& idx) { return idx.size() / 3; };
    auto stripStitch = [](const std::vector<uint32_t>& idx) { return idx.size() / 3 * 6; };  // the worst case
    // a 2.9 x 2.1 m barricade (200 x 150 units, 2 thick) and 3,000 rounds of 5mm: every hole stays a hole
    Mesh bar = Box(-100, -1, 0, 100, 1, 150);
    Frame f = FrameOf(bar);
    Record r;
    InitPanel(r, f, MaterialByName("thin wood"), 77);
    Round rd;
    rd.energy = 640, rd.cls = 4, rd.diameterMm = 5;
    Rng g(5);
    size_t through = 0;
    const float u0 = r.f.lo[r.f.u] + 2, uw = r.f.hi[r.f.u] - r.f.lo[r.f.u] - 4;
    const float v0 = r.f.lo[r.f.v] + 2, vw = r.f.hi[r.f.v] - r.f.lo[r.f.v] - 4;
    for (int k = 0; k < 3000; ++k)
        through += HitPanel(r, u0 + uw * g.F(), v0 + vw * g.F(), rd, 1).through;
    const int openBefore = r.OpenCells();
    const size_t holesBefore = r.holes.size();
    PruneHoles(r);
    CHECK(r.OpenCells() == openBefore, "the cap opens no square: %d -> %d", openBefore, r.OpenCells());
    CHECK(holesBefore == through, "every round through left its hole: %zu of %zu", holesBefore, through);
    std::printf("patch 16: 3,000 rounds: %zu holes, %zu kept (the rest inside opened squares), %d squares open\n",
                holesBefore, r.holes.size(), r.OpenCells());
    std::vector<Outline> o = PanelOutlines(r);
    Grid grid = PanelGrid(r);
    CutCache cache;
    auto t0 = std::chrono::steady_clock::now();
    Mesh cut = CutPanel(bar, r.f, o, kCell, true, nullptr, &grid, &cache);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::vector<TriRange> ranges{TriRange{0, 0}};
    std::vector<const Record*> recs{&r};
    std::vector<std::set<std::pair<int, int>>> touched(1);
    for (const Outline& x : o)
        MarkTiles(r, x, touched[0]);
    for (int strips = 0; strips < 2; ++strips)
    {
        bool over = false;
        auto t1 = std::chrono::steady_clock::now();
        std::vector<TileMesh> ts = strips ? SplitTiles(cut, ranges, recs, touched, true, stripStitch, &over)
                                          : SplitTiles(cut, ranges, recs, touched, false, listStitch, &over);
        double sms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        bool fit = !over;
        for (const TileMesh& t : ts)
            fit &= strips ? FitsShape(t.m, true, stripStitch) : FitsShape(t.m, false, listStitch);
        CHECK(fit, "%s: every tile fits one shape", strips ? "strips" : "lists");
        CHECK(TileTris(ts) == cut.Tris(), "every triangle in one tile: %zu of %zu", TileTris(ts), cut.Tris());
        double at = 0;
        for (const TileMesh& t : ts)
            at += MeshArea(t.m);
        CHECK(std::fabs(at - MeshArea(cut)) < 1e-3 * MeshArea(cut), "the tiles' area is the cut's");
        CHECK(!ts.empty() && ts[0].key == 0, "the base first");
        std::printf("patch 16: %s: cut %zu tris, %zu verts in %.1f ms -> %zu tiles in %.1f ms\n", strips ? "strips" : "lists",
                    cut.Tris(), cut.v.size(), ms, ts.size(), sms);
    }
    // one more hole: the same cut from the cache, and only the tiles near it change
    std::vector<TileMesh> before = SplitTiles(cut, ranges, recs, touched, true, stripStitch);
    HitPanel(r, u0 + 0.3f * uw, v0 + 0.6f * vw, rd, 1);
    PruneHoles(r);
    o = PanelOutlines(r);
    touched[0].clear();
    for (const Outline& x : o)
        MarkTiles(r, x, touched[0]);
    Mesh cut2 = CutPanel(bar, r.f, o, kCell, true, nullptr, &grid, &cache);
    std::vector<TileMesh> after = SplitTiles(cut2, ranges, recs, touched, true, stripStitch);
    std::map<int64_t, uint64_t> was;
    for (const TileMesh& t : before)
        was[t.key] = t.hash;
    int changed = 0;
    for (const TileMesh& t : after)
        changed += !was.count(t.key) || was[t.key] != t.hash;
    CHECK(changed >= 1 && changed <= 4, "one new hole re-writes %d of %zu tiles", changed, after.size());
    // a small cut is never split: one base
    {
        Record s;
        InitPanel(s, f, MaterialByName("thin wood"), 3);
        HitPanel(s, 0, 70, rd, 1);
        std::vector<Outline> so = PanelOutlines(s);
        Mesh sc = CutPanel(bar, s.f, so, kCell, true, nullptr, &grid, nullptr);
        CHECK(sc.Tris() < kTileAtTris, "one hole: %zu tris, under the split threshold", sc.Tris());
    }
    // a trailer's side with 2,500 holes: the side splits, the other sides' tiles don't change with it
    Mesh box = Box(-632, -163, -4, 416, 117, 295);
    float lo[3], hi[3];
    Bounds(box, lo, hi);
    std::vector<const Mesh*> boxes{&box};
    Shell sh = FindShell(boxes, lo, hi);
    std::vector<Mesh> parts;
    Mesh rest;
    SplitShell(box, sh, parts, rest);
    std::vector<Record> sides(sh.sides.size());
    for (size_t k = 0; k < sides.size(); ++k)
    {
        InitPanel(sides[k], sh.sides[k].f, MaterialByName("sheet metal"), 10 + (uint32_t)k);
        sides[k].edgeHeld = true;
    }
    const int left = sh.side[2], right = sh.side[3];
    Round ap;
    ap.cls = 5, ap.energy = 700, ap.diameterMm = 5;
    auto spray = [&](Record& x, int n) {
        for (int k = 0; k < n; ++k)
            HitPanel(x, x.f.lo[x.f.u] + 4 + (x.f.hi[x.f.u] - x.f.lo[x.f.u] - 8) * g.F(),
                     x.f.lo[x.f.v] + 4 + (x.f.hi[x.f.v] - x.f.lo[x.f.v] - 8) * g.F(), ap, 1);
    };
    spray(sides[left], 2500);
    spray(sides[right], 40);
    auto shellCut = [&](std::vector<TriRange>& rg, std::vector<std::set<std::pair<int, int>>>& tc) {
        Mesh out = rest;
        rg.assign(1, TriRange{0, -1});
        tc.assign(sides.size(), {});
        for (size_t k = 0; k < sides.size(); ++k)
        {
            rg.push_back(TriRange{out.Tris(), (int)k});
            std::vector<Outline> so = PanelOutlines(sides[k]);
            for (const Outline& x : so)
                MarkTiles(sides[k], x, tc[k]);
            Grid sg = PanelGrid(sides[k]);
            AppendMesh(out, sides[k].holes.empty() && !sides[k].OpenCells() ? parts[k]
                                                                             : CutPanel(parts[k], sides[k].f, so, kCell, true, nullptr, &sg, nullptr));
        }
        return out;
    };
    std::vector<TriRange> rg;
    std::vector<std::set<std::pair<int, int>>> tc;
    Mesh vc = shellCut(rg, tc);
    std::vector<const Record*> srecs;
    for (const Record& x : sides)
        srecs.push_back(&x);
    bool over = false;
    std::vector<TileMesh> vt = SplitTiles(vc, rg, srecs, tc, true, stripStitch, &over);
    bool fit = !over;
    for (const TileMesh& t : vt)
        fit &= FitsShape(t.m, true, stripStitch);
    CHECK(fit && TileTris(vt) == vc.Tris(), "trailer: %zu tris in %zu tiles, each fits", vc.Tris(), vt.size());
    std::map<int64_t, uint64_t> vwas;
    for (const TileMesh& t : vt)
        vwas[t.key] = t.hash;
    spray(sides[left], 1);
    Mesh vc2 = shellCut(rg, tc);
    std::vector<TileMesh> vt2 = SplitTiles(vc2, rg, srecs, tc, true, stripStitch);
    int vchanged = 0, otherSide = 0;
    for (const TileMesh& t : vt2)
        if (!vwas.count(t.key) || vwas[t.key] != t.hash)
            ++vchanged, otherSide += t.key != 0 && (int)(t.key >> 48) - 1 != left;
    CHECK(vchanged >= 1 && vchanged <= 4 && otherSide == 0, "a hole in the left side re-writes %d tiles, %d of other sides",
          vchanged, otherSide);
    std::printf("patch 16: trailer: 2,540 holes, %zu tris in %zu tiles\n", vc.Tris(), vt.size());
}

// nv-visuals patch 17 (the creator, 19 Dec): a hole a person fits through opens the collision (an RV he couldn't jump
// through); posts fall apart whole (a hollow post stayed standing); blasts reach further on wood (grenades by fences).
static void TestPatch17()
{
    Frame f;
    float lo[3] = {0, 0, 0}, hi[3] = {280, 1, 210};  // 4 x 3 m of sheet metal: 40 x 30 squares
    MakeFrame(lo, hi, f);
    Record r;
    InitPanel(r, f, MaterialByName("sheet metal"), 5);
    CHECK(!HasOpening(r), "a whole side has no opening");
    auto open = [&](Record& q, int i0, int j0, int w, int h, uint8_t st) {
        for (int j = j0; j < j0 + h; ++j)
            for (int i = i0; i < i0 + w; ++i)
                q.state[q.Index(i, j)] = st;
    };
    Record a = r;
    open(a, 5, 5, kOpeningW - 1, kOpeningH, kOpen);
    CHECK(!HasOpening(a), "a hole one square too narrow is no opening");
    open(a, 5 + kOpeningW - 1, 5, 1, kOpeningH, kOpen);
    CHECK(HasOpening(a), "a %d x %d hole is an opening", kOpeningW, kOpeningH);
    Record b = r;
    open(b, 3, 3, kOpeningH, kOpeningW, kFallen);
    CHECK(HasOpening(b), "lying on its side too (fallen squares count)");
    Record w = r;
    w.wood.assign(w.state.size(), 0xFFFF);
    for (int j = 2; j < 2 + kOpeningH; ++j)
        for (int i = 2; i < 2 + kOpeningW; ++i)
            w.wood[w.Index(i, j)] = 0;  // a window: no metal
    CHECK(!HasOpening(w), "a window alone (nothing shot) is no opening");
    open(w, 2, 2 + kOpeningH / 2, kOpeningW, kOpeningH / 2, kOpen);
    CHECK(HasOpening(w), "a window blown out to half its size and more is one");
    // the vehicle's boxes: each side's standing metal, a slab for the face with no side (the floor)
    Mesh box = Box(-632, -163, -4, 416, 117, 295);
    float blo[3], bhi[3];
    Bounds(box, blo, bhi);
    std::vector<const Mesh*> ms{&box};
    Shell sh = FindShell(ms, blo, bhi);
    std::vector<Record> sides(sh.sides.size());
    for (size_t s = 0; s < sides.size(); ++s)
        InitPanel(sides[s], sh.sides[s].f, MaterialByName("sheet metal"), 7 + (uint32_t)s), sides[s].edgeHeld = true;
    std::vector<PieceBox> vb = VehicleBoxes(sides, blo, bhi);
    int floors = 0;
    for (const PieceBox& q : vb)
        floors += std::fabs(q.c[2] - (blo[2] + 0.5f * kSlab)) < 1e-3f && std::fabs(q.h[2] - 0.5f * kSlab) < 1e-3f;
    CHECK(floors == 1 && vb.size() >= 6, "5 sides' boxes and one floor slab: %zu boxes, %d floors", vb.size(), floors);
    size_t whole = vb.size();
    const int s0 = sh.side[2];
    open(sides[s0], sides[s0].nu / 2 - 4, 1, kOpeningW, kOpeningH, kOpen);
    CHECK(HasOpening(sides[s0]), "the side shot open has an opening");
    std::vector<PieceBox> vh = VehicleBoxes(sides, blo, bhi);
    CHECK(vh.size() > whole, "the holed side takes more boxes around its hole: %zu -> %zu", whole, vh.size());
    bool inHole = false;  // no box over the hole's middle
    {
        const Record& q = sides[s0];
        float p[3];
        p[q.f.u] = q.u0 + (q.nu / 2.f) * kCell, p[q.f.v] = q.v0 + (1 + kOpeningH / 2.f) * kCell,
        p[q.f.k] = 0.5f * (q.f.lo[q.f.k] + q.f.hi[q.f.k]);
        for (const PieceBox& c : vh)
        {
            bool in = true;
            for (int k = 0; k < 3; ++k)
                in &= std::fabs(p[k] - c.c[k]) < c.h[k];
            inHole |= in;
        }
    }
    CHECK(!inHole, "nothing blocks the hole's middle");
    // the boxes are sheets at each side's outside face, not its slab's depth (a rounded end made a wall inside)
    for (size_t s = 0; s < sides.size(); ++s)
        sides[s].skinK = sides[s].f.hi[sides[s].f.k];
    for (const PieceBox& q : VehicleBoxes(sides, blo, bhi))
        CHECK(q.h[0] < 0.5f * kSlab + 1e-3f || q.h[1] < 0.5f * kSlab + 1e-3f || q.h[2] < 0.5f * kSlab + 1e-3f ||
                  std::min(q.h[0], std::min(q.h[1], q.h[2])) <= 0.5f * kSkin + 1e-3f,
              "every box is a sheet (half sizes %.0f %.0f %.0f)", q.h[0], q.h[1], q.h[2]);
    // the floor: a mobile home's floor 50 units up is found, and its slab's top is there
    Mesh fl = box;
    AppendMesh(fl, Box(-630, -160, 44, 414, 114, 50));  // a floor 6 units thick, top at 50
    std::vector<const Mesh*> fm{&fl};
    const float fz = FloorHeight(fm, blo, bhi);
    CHECK(std::fabs(fz - 50.f) <= 2.f, "the floor's top found at %.1f (50)", fz);
    int atFloor = 0;
    for (const PieceBox& q : VehicleBoxes(sides, blo, bhi, fz))
        atFloor += std::fabs(q.c[2] + q.h[2] - fz) < 1e-3f && q.h[0] > 400;
    CHECK(atFloor == 1, "one floor slab with its top at the floor: %d", atFloor);
    std::vector<const Mesh*> bare{&box};
    CHECK(std::isnan(FloorHeight(bare, blo, bhi)) || FloorHeight(bare, blo, bhi) < blo[2] + 3,
          "a shell with only its underside: the floor at its bottom (%.1f)", FloorHeight(bare, blo, bhi));
    // the floor as a side: found, its triangles split to it, a grenade on it opens squares
    {
        Shell fs = FindShell(fm, blo, bhi);
        const size_t before = fs.sides.size();
        CHECK(AddFloor(fs, fm, fz) && fs.floor == (int)before, "the floor became side %d of %zu", fs.floor, fs.sides.size());
        std::vector<Mesh> parts;
        Mesh rest;
        SplitShell(fl, fs, parts, rest);
        CHECK(parts[fs.floor].Tris() == 4, "the floor's two faces went to the floor side: %zu tris", parts[fs.floor].Tris());
        Record fr;
        InitPanel(fr, fs.sides[fs.floor].f, MaterialByName("sheet metal"), 11);
        fr.skinK = fr.f.hi[2];
        float g[3] = {0, 0, fz + 5};
        CHECK(BlastPanel(fr, g, 0.15f) > 10, "a 40 mm grenade on the floor opens it");
        CHECK(SideFace(fr, blo, bhi) == 4, "the floor counts as the bottom face");
    }
    // a chunk bitten from the vehicle opens its sides' squares inside it
    {
        Record sd = sides[sh.side[3]];
        const int solid0 = (int)std::count(sd.state.begin(), sd.state.end(), (uint8_t)kSolid);
        std::vector<BiteRec> bites(1);
        bites[0].c[0] = 0, bites[0].c[1] = sd.f.hi[1], bites[0].c[2] = 150, bites[0].r = 60, bites[0].seed = 9;
        const int n = OpenBitten(sd, bites, 0);
        CHECK(n > 100 && n < solid0 / 4, "a 60-unit chunk opens its squares in the side: %d", n);
        CHECK(OpenBitten(sd, bites, 1) == 0, "bites already opened are skipped");
        Record far = sides[sh.side[2]];
        CHECK(OpenBitten(far, bites, 0) == 0, "the side across the vehicle is untouched");
    }
    // a vehicle's chunk from a blast at its surface stays within the blast's reach (was the 40 % cap: ~190 units)
    {
        const float reach = BlastReachUnits(0.15f, 350.f);
        CHECK(reach > 45 && reach < 75, "a 40 mm grenade opens sheet metal out to %.0f units", reach);
        CHECK(BlastReachUnits(1.5f, 350.f) > 2 * reach, "a missile further: %.0f", BlastReachUnits(1.5f, 350.f));
        Record car;
        Frame cf;
        MakeFrame(blo, bhi, cf);
        InitLump(car, cf, MaterialByName("car"), 77);
        float at[3] = {bhi[0] - 2, 0, 150};
        Record big = car;
        BlastLump(big, at, 0.15f, 5);
        BlastLump(car, at, 0.15f, 5, reach);
        CHECK(!big.bites.empty() && !car.bites.empty() && car.bites[0].r <= reach + 1e-3f && car.bites[0].r < big.bites[0].r,
              "the chunk: %.0f units capped, %.0f before", car.bites.empty() ? 0.f : car.bites[0].r,
              big.bites.empty() ? 0.f : big.bites[0].r);
    }
    // a corner picket fence: the boards' edges (facing along each wall) go with their wall, so they go with its holes
    {
        Mesh fence;
        for (int i = 0; i < 12; ++i)
        {
            AppendMesh(fence, Box(126, i * 11.f, 0, 128, i * 11.f + 7, 110));     // wall A along y, at x 126..128
            AppendMesh(fence, Box(i * 11.f, 0, 0, i * 11.f + 7, 2, 110));         // wall B along x, at y 0..2
        }
        AppendMesh(fence, Box(0, 2, 80, 126, 5, 90));  // wall B's top rail, its top face among the caps ("+z")
        float flo[3], fhi[3];
        Bounds(fence, flo, fhi);
        std::vector<const Mesh*> fm{&fence};
        Shell sh = FindShell(fm, flo, fhi);
        std::vector<Mesh> parts;
        Mesh rest;
        SplitShell(fence, sh, parts, rest);
        const size_t before = rest.Tris();
        sh.claimEdges = true;
        SplitShell(fence, sh, parts, rest);
        CHECK(before > 40 && rest.Tris() * 10 < before, "board edges on no side: %zu, then %zu with edges claimed", before,
              rest.Tris());
        // every square of wall A open: its boards' edges go with it
        int a = sh.side[1];
        CHECK(a >= 0, "wall A is side +x");
        if (a >= 0)
        {
            const Frame& f = sh.sides[a].f;
            Mesh cut = CutPanel(parts[a], f, {Rect(f.lo[f.u] - 1, f.lo[f.v] - 1, f.hi[f.u] + 1, f.hi[f.v] + 1)}, kCell, false);
            CHECK(cut.Tris() == 0, "wall A shot away leaves %zu triangles", cut.Tris());
        }
        int b = sh.side[2], z = sh.side[5];
        CHECK(b >= 0, "wall B is side -y");
        if (b >= 0)
        {
            const Frame& f = sh.sides[b].f;
            Mesh cut = CutPanel(parts[b], f, {Rect(f.lo[f.u] - 1, f.lo[f.v] - 1, f.hi[f.u] + 1, f.hi[f.v] + 1)}, kCell, false);
            CHECK(cut.Tris() == 0 && (z < 0 || parts[z].Tris() * 4 < parts[b].Tris()),
                  "wall B shot away leaves %zu triangles; %zu stay with the caps", cut.Tris(), z < 0 ? 0 : parts[z].Tris());
        }
    }
    // thin wood within the game's blast radius share opens whatever the pressure (a missile 4 m from a fence)
    {
        Record fw;
        Frame ff;
        float flo[3] = {0, 0, 0}, fhi[3] = {280, 3, 140};
        MakeFrame(flo, fhi, ff);
        InitPanel(fw, ff, MaterialByName("thin wood"), 9);
        float at[3] = {140, -310, 70};  // 4.4 m in front of the middle: its middle within 330, its ends not
        Record by = fw;
        const int none = BlastPanel(by, at, 1.5f);
        const int some = BlastPanel(fw, at, 1.5f, 330.f);  // a missile: radius 1000, a third of it
        CHECK(none == 0 && some > 0 && some < (int)fw.state.size(), "a missile 4 m away: %d squares by pressure, %d within its radius share", none, some);
    }
    // posts: two narrow faces
    Frame pf;
    float plo[3] = {0, 0, 0}, phi[3] = {28, 1, 150};
    MakeFrame(plo, phi, pf);
    Record post;
    InitPanel(post, pf, MaterialByName("thin wood"), 3);
    CHECK(PostFaces({post, post}), "two faces %d squares across are a post's", std::min(post.nu, post.nv));
    CHECK(!PostFaces({post, r}) && !PostFaces({}), "a wide face is not a post's");
    // wood blast reach: a frag 1.3 m from a plank opens nothing at 1, a patch at 1.5
    Record p1 = PlankRecord(), p2 = PlankRecord();
    float c[3] = {70, -91, 35};
    CHECK(BlastPanel(p1, c, 0.15f) == 0, "a grenade rifle's charge 1.3 m away: nothing");
    WoodBlastReach() = 1.5f;
    int n = BlastPanel(p2, c, 0.15f);
    Record m = PlankRecord("sheet metal");
    float cm[3] = {70, -84, 35};
    int nm = BlastPanel(m, cm, 0.25f);
    WoodBlastReach() = 1.f;
    CHECK(n > 0, "with fWoodBlastReach 1.5: a patch: %d", n);
    CHECK(nm == 0, "sheet metal unchanged");
}


// nv-visuals patch 19: a new bite's walls a cut later. The deferred cut leaves them out (and says so), the next cut makes
// them, and from there the mesh is exactly what cutting without deferring gives; a cut with nothing new defers nothing.
static void TestPatch19()
{
    Mesh big = Box(0, 0, 0, 300, 240, 180);
    float blo[3], bhi[3];
    Bounds(big, blo, bhi);
    Frame bf;
    MakeFrame(blo, bhi, bf);
    Record br;
    InitLump(br, bf, MaterialByName("rock"), 9);
    LumpCache la, lb;
    bool same = true, fewer = true, flagged = true, quiet = true;
    size_t had = 0;
    for (int k = 0; k < 6; ++k)
    {
        float c[3] = {-30.f + (k % 3) * 12.f, 120.f + (k % 2) * 18.f, 90.f + (k % 4) * 9.f};
        BlastLump(br, c, 0.6f, 300 + k);
        std::vector<Convex> bs = LumpBites(br);
        bool d1 = false, d2 = false, d3 = false;
        Mesh first = CutLump(big, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &la, true, &d1);
        Mesh walls = CutLump(big, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &la, false, &d2);
        Mesh again = CutLump(big, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &la, true, &d3);
        Mesh straight = CutLump(big, bs, kCell * 1.5f, nullptr, nullptr, nullptr, &lb);
        const bool grew = bs.size() > had;  // a blast into the same crater may bite nothing new
        had = bs.size();
        flagged = flagged && d1 == grew && !d2;
        quiet = quiet && !d3;
        fewer = fewer && (grew ? first.Tris() < walls.Tris() : first.Tris() == walls.Tris());
        for (const Mesh* m : {&walls, &again})
            same = same && m->idx == straight.idx && m->v.size() == straight.v.size() &&
                   std::memcmp(m->v.data(), straight.v.data(), m->v.size() * sizeof(Vtx)) == 0;
    }
    CHECK(flagged && quiet, "patch 19: a new bite's walls wait one cut (and only one), nothing waits when nothing is new");
    CHECK(fewer, "patch 19: the deferred cut has fewer triangles (the new walls are missing)");
    CHECK(same, "patch 19: after the walls' cut the mesh is exactly the one cutting without deferring gives");
}

int main()
{
    TestPlankStress(60);
    TestPlankStress(120);
    TestPlankStress(600);
    TestFrame();
    TestWoodLumps();
    TestRoundHole();
    TestEdgeAndOverlap();
    TestRules();
    TestGrid();
    TestPanelMesh();
    TestRagged();
    TestRaggedScattered();
    TestCollapse();
    TestFloating();
    TestPieces();
    TestCollisionBoxes();
    TestLump();
    TestChips();
    TestBlastPanel();
    TestWeakenedEdges();
    TestMelee();
    TestCollapseShake();
    TestPatch10();
    TestPatch13();
    TestPatch15();
    TestPatch16();
    TestPatch17();
    TestPatch19();
    TestPerformance();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
