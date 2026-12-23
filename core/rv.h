// Q26 (21 Dec 2026, the creator: "for things like RVs or cars. Let's do the RV since that seems the easiest. It has
// panels, like riveted panels. So we need to split the RV apart by those panels ... you can shoot through it and make
// ... holes as you do with the 5.56 or the 9mm ... But with a sledgehammer or explosives or ... super sledge ... those
// panels fly apart ... a direct impact obliterates a panel with explosives, but the remaining side panels that are
// caught in the blast fly off"): an RV broken panel by panel, on the shacks' machinery (core/planks.h, core/shack.h).
//
// The model (vehicles\MobileHomeASNV.nif, the trailers of Violet's camp and the Mojave's trailer parks; research
// 21 Dec, tools rv_panels.py): its skin is one welded surface, but its triangles are split (unwelded: separate vertices)
// along the panels' seams, the rivet lines: on a side, columns at x = -236, -64, 159 and 388 and rows at the belt
// (z 107-128) and the roof's edge (z 245); each panel's inside face is a piece of its own facing the other way. So:
//   - a panel is a piece of the mesh joined by shared vertices (not welded positions) of at least kRVPanelM2; its
//     inside face (same box within kRVSameCm) is the same panel; smaller pieces (window frames, trim, vents, the roof's
//     air conditioners) are cards on the panel nearest them
//   - the chassis (frame rails, axles, wheels: pieces whose middle is under the floor) is no panel: it stays, and goes
//     only in a blast that wipes the RV out (game_damage.h RVWipe)
//   - riveted to a frame: a panel never falls for want of support (rules.collapse off); it goes when its health is
//     gone (rounds hole it and wear it a little; a sledgehammer knocks one off in 2 swings, a super sledge in 1; a
//     blast's damage by its charge over the square of the distance), blown off along the hit as a body
//   - a blast whose pressure on a panel is kRVObliterateKPa or more (a missile's direct hit, a mini nuke within ~3.5 m)
//     obliterates it: its squares open, no body (BoardsBlast, rules.obliterateKPa)
// Plain C++, host-tested (tests/test_core.cpp; tests/rv_real.cpp on the real mesh).
#pragma once
#include "shack.h"
#include <array>
#include <cmath>
#include <map>
#include <unordered_map>

namespace nvd
{

constexpr float kRVPanelM2 = 0.2f;          // a piece this big (square metres) is a panel; smaller ones are cards
constexpr float kRVMinAcrossCm = 15.f;      // ... at least this wide (narrower: trim, a card)
constexpr float kRVSameCm = 9.f;            // a panel's inside face: its box matches the outside's within this
constexpr float kRVPanelHealth = 300.f;     // [RVs] fPanelHealth: a 3 m^2 panel (x0.9 to x1 by area): a sledgehammer
                                            // (25 x 3.5 = 87.5 a swing) dents it 3 times and knocks it off with the 4th
                                            // (the dents stretch goal, 21 Dec), a super sledge (70 x 3.5) in 2
constexpr float kRVRoundMul = 0.15f;        // [RVs] fRoundMul: rounds hole a panel; it takes this share of their damage
constexpr float kRVBlastPerKg = 2250.f;     // [RVs] fBlastDamage: a frag (0.25 kg) blows off a panel within 1.4 m, a
                                            // missile (1.5 kg) within 3.3 m, a mini nuke (100 kg) within 27 m
constexpr float kRVObliterateKPa = 1500.f;  // [RVs] fObliterateKPa: a blast this strong on a panel leaves nothing of it
constexpr float kRVOpeningCm = 50.f;        // an uncovered stretch of a panel this wide both ways is an opening (a doorway)
constexpr float kRVSkinMinCm = 1.5f;        // a panel's metal slab at least this thick each way (its collision, its body)
constexpr int kRVMaxBoxes = 16;             // a standing panel's collision boxes at most (else one box, as before)
constexpr float kRVCardSplitCm = 30.f;      // a card longer than this goes with its surfaces triangle by triangle
constexpr float kRVGrowCm = 30.f;           // a panel's box grows at most this through its thickness, each way
constexpr float kFrameCm = 300.f;            // Q32: a frame section's length, about
constexpr float kFrameKgM = 60.f;            // ... its weight, kg a metre of the RV (rails, axles, wheels)
constexpr float kFrameHealth = 1.5f;         // ... its health, times a panel's
constexpr float kRVSheetKgM2 = 8.f;         // aluminium skin with its ribs, kg a square metre

struct RVRules
{
    float panelHealth = kRVPanelHealth;
    bool frames = true;  // Q32: [RVs] bFrames: the frame comes apart in sections (else it stands until a blast wipes the RV out)
};

namespace rv_detail
{

inline float Area(const Mesh& m, const std::vector<int>& tris, float* n = nullptr)
{
    double a = 0, s[3] = {0, 0, 0};
    for (int t : tris)
    {
        const float *A = m.v[m.idx[3 * t]].p, *B = m.v[m.idx[3 * t + 1]].p, *C = m.v[m.idx[3 * t + 2]].p;
        const double e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        const double cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        a += 0.5 * std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);
        for (int k = 0; k < 3; ++k)
            s[k] += cr[k];
    }
    if (n)
    {
        const double l = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]) + 1e-12;
        for (int k = 0; k < 3; ++k)
            n[k] = (float)(s[k] / l);
    }
    return (float)a;
}

// Lowest and highest of a piece's vertices along up, and its area-weighted middle along up.
inline void Span(const Mesh& m, const std::vector<int>& tris, const float* up, float& lo, float& hi, float& mid)
{
    lo = 1e30f, hi = -1e30f;
    double s = 0;
    size_t n = 0;
    for (int t : tris)
        for (int c = 0; c < 3; ++c)
        {
            const float* p = m.v[m.idx[3 * t + c]].p;
            const float h = p[0] * up[0] + p[1] * up[1] + p[2] * up[2];
            lo = std::min(lo, h), hi = std::max(hi, h), s += h, ++n;
        }
    mid = n ? (float)(s / (double)n) : 0.f;
}
}  // namespace rv_detail

// Q29 (21 Dec, the creator: "the rivets are still floating in the air"): the trailer's rivets are pictures on strips laid
// over the seams (226 x 50 cm, a layer of their own): each was large enough to pass for a panel, with a health of its
// own, and stood in the air once the metal under it was gone. The belts were one panel 9 to 13 m long, and long trims
// went by whole triangles, leaving slivers. So before the panels are found: a part lying on larger parts that face its
// way (kRVOverlayShare of its area within kRVOverlayCm; trailer: strips 78% and up, all else 56% and less) is an
// overlay, cut where the metal under it changes from one part to the next; a small part longer than kRVCardSplitCm is
// cut so too; a belt past kRVStripCm is cut at the columns of the panels beside it.
constexpr float kRVOverlayCm = 4.f, kRVOverlayShare = 0.7f;
constexpr float kRVStripCm = 400.f, kRVStripAcrossCm = 45.f;  // longer than / narrower than: a belt, cut into lengths
constexpr float kRVTrimAcrossCm = 45.f;                       // narrower than this: a trim (held by panels only)
constexpr float kRVShareMin = 0.12f;                          // a part is cut only for a panel under this much of it
constexpr float kRVMeetCm = 10.f;                             // two panels' metal this close meets
constexpr float kRVRestCm = 60.f;                             // sheets with no way to the ground rest on others this near
constexpr float kRVSeamCm = 25.f;                             // ... and on all others up to this much farther than the nearest

namespace rv_detail
{
// A triangle cut into fragments of one label each: who(point) -> label; crossings found along the edges by halving.
template <class Who, class Emit>
inline void SplitTri(const Vtx& A, const Vtx& B, const Vtx& C, Who& who, Emit& emit, int depth = 0)
{
    const Vtx* v[3] = {&A, &B, &C};
    auto toward = [&](const Vtx& x, const Vtx& y, float s) { return Lerp(x, y, s); };
    // labels just inside the corners (a corner on a seam belongs to both sides)
    Vtx mid = Lerp(Lerp(A, B, 0.5f), C, 1.f / 3.f);
    int l[3];
    for (int k = 0; k < 3; ++k)
        l[k] = who(toward(*v[k], mid, 0.02f).p);
    float most = 0;
    int w = 0;
    for (int k = 0; k < 3; ++k)
    {
        const float *x = v[k]->p, *y = v[(k + 1) % 3]->p;
        const float e = std::sqrt((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]));
        if (e > most)
            most = e, w = k;
    }
    const bool same = l[0] == l[1] && l[1] == l[2];
    bool inside = same && who(mid.p) == l[0];
    if (inside)  // the same along the edges and in between too
        for (int k = 0; k < 3 && inside; ++k)
            for (float s : {0.25f, 0.5f, 0.75f})
                inside = inside && (most * 0.25f < Units(4.f) || who(toward(toward(*v[k], *v[(k + 1) % 3], s), mid, 0.02f).p) == l[0]);
    if (inside || depth > 14 || most < Units(6.f))
    {
        emit(A, B, C, inside ? l[0] : who(mid.p));
        return;
    }
    int odd = -1;
    for (int k = 0; k < 3; ++k)
        if (l[(k + 1) % 3] == l[(k + 2) % 3] && l[k] != l[(k + 1) % 3])
            odd = k;
    if (odd >= 0 && who(mid.p) != l[odd] ? true : odd >= 0)
    {
        const Vtx &o = *v[odd], &p = *v[(odd + 1) % 3], &q = *v[(odd + 2) % 3];
        auto cross = [&](const Vtx& to) {
            float a = 0, b = 1;
            for (int it = 0; it < 12; ++it)
            {
                const float m = 0.5f * (a + b);
                (who(toward(toward(o, to, m), mid, 0.02f).p) == l[odd] ? a : b) = m;
            }
            return Lerp(o, to, 0.5f * (a + b));
        };
        const Vtx op = cross(p), oq = cross(q);
        // clean when the two sides are each one label
        const Vtx m1 = Lerp(Lerp(o, op, 0.5f), oq, 1.f / 3.f), m2 = Lerp(Lerp(op, p, 0.5f), Lerp(oq, q, 0.5f), 0.5f);
        if (who(m1.p) == l[odd] && who(m2.p) == l[(odd + 1) % 3])
        {
            emit(o, op, oq, l[odd]);
            SplitTri(op, p, q, who, emit, depth + 4);
            SplitTri(op, q, oq, who, emit, depth + 4);
            return;
        }
    }
    const Vtx h = Lerp(*v[w], *v[(w + 1) % 3], 0.5f);
    SplitTri(*v[w], h, *v[(w + 2) % 3], who, emit, depth + 1);
    SplitTri(h, *v[(w + 1) % 3], *v[(w + 2) % 3], who, emit, depth + 1);
}

// Whether part box P is another face of the panel o (its inside, split along other lines than its outside).
inline bool SamePanel(const Board& o, const Board& P)
{
    const float same = Units(kRVSameCm);
    const float dot = std::fabs(o.a[2][0] * P.a[2][0] + o.a[2][1] * P.a[2][1] + o.a[2][2] * P.a[2][2]);
    return shack_detail::Same(o, P, same) ||
           (dot > 0.9f && std::fabs(o.Along(P.c, 0)) <= o.h[0] && std::fabs(o.Along(P.c, 1)) <= o.h[1] &&
            std::fabs(o.Along(P.c, 2)) <= o.h[2] + same);
}

struct Tri3
{
    const float *a, *b, *c;
    float n[3], lo[3], hi[3];
    int part;
};

// Triangles to ask for the nearest of. In groups of 8, and those in groups of 8, as they come (neighbours in a mesh lie side by side): a group whose
// box is no nearer than the best so far is passed over whole, and the last answer is tried first (points come in runs).
// The answer is what looking at every one in order gives: the nearest, the first of equals. (22 Dec: this search was most of
// FindRV's time, 100 to 300 ms a wreck, on the game's thread when one was hit before it was ready.)
struct NearSet
{
    static constexpr size_t kGroup = 8;
    struct Box
    {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    };
    std::vector<Tri3> t;
    std::vector<Box> box, big;
    mutable size_t last = 0;
    void Add(const Tri3& q)
    {
        if (t.size() % kGroup == 0)
            box.push_back(Box());
        if (t.size() % (kGroup * kGroup) == 0)
            big.push_back(Box());
        for (Box* b : {&box.back(), &big.back()})
            for (int k = 0; k < 3; ++k)
                b->lo[k] = std::min(b->lo[k], q.lo[k]), b->hi[k] = std::max(b->hi[k], q.hi[k]);
        t.push_back(q);
    }
    static float Off(const float* lo, const float* hi, const float* p)
    {
        float d2 = 0;
        for (int k = 0; k < 3; ++k)
        {
            const float a = lo[k] - p[k], b = p[k] - hi[k], m = a > b ? a : b, e = m > 0.f ? m : 0.f;
            d2 += e * e;
        }
        return d2;
    }
    // The part of the nearest closer than reach (its square; facing n, if given), or -1.
    int Nearest(const float* p, const float* n, float reach2) const
    {
        float best = reach2;
        int who = -1;
        auto faces = [&](const Tri3& q) { return !n || q.n[0] * n[0] + q.n[1] * n[1] + q.n[2] * n[2] >= 0.8f; };
        if (last < t.size() && faces(t[last]))
        {
            const float d = PointTri2(p, t[last].a, t[last].b, t[last].c);
            best = std::min(best, d * 1.001f + 0.001f);  // a little over it: this one, or an equal before it, is found below
        }
        for (size_t g = 0; g < box.size(); ++g)
        {
            if (g % kGroup == 0 && Off(big[g / kGroup].lo, big[g / kGroup].hi, p) >= best)
            {
                g += kGroup - 1;
                continue;
            }
            if (Off(box[g].lo, box[g].hi, p) >= best)
                continue;
            for (size_t i = g * kGroup, e = std::min(t.size(), i + kGroup); i < e; ++i)
            {
                const Tri3& q = t[i];
                if (!faces(q) || Off(q.lo, q.hi, p) >= best)
                    continue;
                const float d = PointTri2(p, q.a, q.b, q.c);
                if (d < best)
                    best = d, who = q.part, last = i;
            }
        }
        return who;
    }
};

// The shapes with overlays, long small parts and belts cut (above). overlay[s][t]: the triangle is an overlay's.
inline std::vector<Mesh> RVRefine(const std::vector<const Mesh*>& shapes, const float* up, float floorH,
                                  std::vector<std::vector<uint8_t>>& overlay)
{
    const float m2 = kUnitsPerM * kUnitsPerM;
    auto parts = UnweldedParts(shapes);
    const size_t np = parts.size();
    std::vector<float> area(np), mid(np);
    std::vector<Board> box(np);
    std::vector<uint8_t> flat(np, 0);
    std::vector<std::vector<Tri3>> tri(np);
    for (size_t i = 0; i < np; ++i)
    {
        const Mesh& m = *shapes[(size_t)parts[i].first];
        float n[3], lo, hi;
        area[i] = Area(m, parts[i].second, n) / m2;
        Span(m, parts[i].second, up, lo, hi, mid[i]);
        flat[i] = std::fabs(n[0] * up[0] + n[1] * up[1] + n[2] * up[2]) > 0.7f;
        if (area[i] < kRVPanelM2)
            continue;
        box[i] = shack_detail::PartBox(m, parts[i].second);
        for (int t : parts[i].second)
        {
            Tri3 q;
            q.a = m.v[m.idx[3 * t]].p, q.b = m.v[m.idx[3 * t + 1]].p, q.c = m.v[m.idx[3 * t + 2]].p, q.part = (int)i;
            const std::vector<int> one = {t};
            Area(m, one, q.n);
            for (int k = 0; k < 3; ++k)
                q.lo[k] = std::min({q.a[k], q.b[k], q.c[k]}), q.hi[k] = std::max({q.a[k], q.b[k], q.c[k]});
            tri[i].push_back(q);
        }
    }
    std::vector<std::array<float, 6>> bb(np, {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f});
    for (size_t i = 0; i < np; ++i)
        for (int t : parts[i].second)
            for (int c = 0; c < 3; ++c)
                for (size_t k = 0; k < 3; ++k)
                {
                    const float x = shapes[(size_t)parts[i].first]->v[shapes[(size_t)parts[i].first]->idx[3 * t + c]].p[k];
                    bb[i][k] = std::min(bb[i][k], x), bb[i][k + 3] = std::max(bb[i][k + 3], x);
                }
    auto nearPart = [&](const Tri3& q, size_t i, float g) {
        for (size_t k = 0; k < 3; ++k)
            if (q.lo[k] > bb[i][k + 3] + g || q.hi[k] < bb[i][k] - g)
                return false;
        return true;
    };
    // overlays: each part against every larger one
    std::vector<uint8_t> over(np, 0);
    for (size_t i = 0; i < np; ++i)
    {
        if (area[i] < kRVPanelM2)
            continue;
        NearSet larger;
        for (size_t j = 0; j < np; ++j)
            if (j != i && (area[j] > area[i] || (area[j] == area[i] && j < i)))
                for (const Tri3& q : tri[j])
                    if (nearPart(q, i, Units(kRVOverlayCm)))
                        larger.Add(q);
        float on = 0, all = 0;
        for (const Tri3& t : tri[i])
        {
            float e1[3], e2[3];
            for (int k = 0; k < 3; ++k)
                e1[k] = t.b[k] - t.a[k], e2[k] = t.c[k] - t.a[k];
            const float cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float a = std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);
            for (int s = 0; s < 16; ++s)
            {
                float u = ((s % 4) + 0.5f) / 4, v = ((s / 4) + 0.5f) / 4, p[3];
                if (u + v > 1)
                    u = 1 - u, v = 1 - v;
                for (int k = 0; k < 3; ++k)
                    p[k] = t.a[k] + u * e1[k] + v * e2[k];
                all += a, on += larger.Nearest(p, t.n, Units(kRVOverlayCm) * Units(kRVOverlayCm)) >= 0 ? a : 0.f;
            }
        }
        over[i] = all > 0 && on >= kRVOverlayShare * all;
    }
    std::vector<Tri3> metal;  // every panel's (its inside face labelled as its outside) and the chassis' parts
    {
        std::vector<size_t> order;
        for (size_t i = 0; i < np; ++i)
            if (area[i] >= kRVPanelM2 && !over[i])
                order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return area[a] > area[b]; });
        std::vector<size_t> heads;
        for (size_t i : order)
        {
            int as = -1;
            for (size_t h : heads)
                if (SamePanel(box[h], box[i]))
                {
                    as = (int)h;
                    break;
                }
            if (as < 0)
                heads.push_back(i), as = (int)i;
            for (Tri3 q : tri[i])
                q.part = as, metal.push_back(q);
        }
    }
    std::vector<Mesh> out;
    for (const Mesh* m : shapes)
    {
        out.push_back(*m);
        overlay.emplace_back(m->Tris(), 0);
    }
    std::vector<std::vector<uint8_t>> gone(shapes.size());
    for (size_t s = 0; s < shapes.size(); ++s)
        gone[s].assign(shapes[s]->Tris(), 0);
    auto cut = [&](size_t i, auto&& who, bool isOver) {
        const size_t s = (size_t)parts[i].first;
        const Mesh& m = *shapes[s];
        // the labels that hold a real share of it (under kRVShareMin: the nearest other one there): two surfaces about
        // as near shredded small parts into slivers
        std::map<int, float> share;
        float total = 0;
        for (int t : parts[i].second)
        {
            float n[3], p[3];
            const std::vector<int> one = {t};
            const float a = Area(m, one, n) + 1e-6f;
            for (int k = 0; k < 16; ++k)
            {
                float u = ((k % 4) + 0.5f) / 4, v = ((k / 4) + 0.5f) / 4;
                if (u + v > 1)
                    u = 1 - u, v = 1 - v;
                for (int j = 0; j < 3; ++j)
                    p[j] = m.v[m.idx[3 * t]].p[j] * (1 - u - v) + m.v[m.idx[3 * t + 1]].p[j] * u + m.v[m.idx[3 * t + 2]].p[j] * v;
                share[who(p, n)] += a, total += a;
            }
        }
        int main = 0;
        float most = -1;
        for (auto& l : share)
            if (l.second > most)
                most = l.second, main = l.first;
        std::vector<std::pair<int, std::array<Vtx, 3>>> frag;
        for (int t : parts[i].second)
        {
            float n[3];
            const std::vector<int> one = {t};
            Area(m, one, n);
            auto w = [&](const float* p) {
                const int l = who(p, n);
                auto it = share.find(l);
                return it != share.end() && it->second >= kRVShareMin * total ? l : main;
            };
            auto emit = [&](const Vtx& a, const Vtx& b, const Vtx& c, int l) { frag.push_back({l, {a, b, c}}); };
            SplitTri(m.v[m.idx[3 * t]], m.v[m.idx[3 * t + 1]], m.v[m.idx[3 * t + 2]], w, emit);
        }
        bool one = true;
        for (auto& f : frag)
            one = one && f.first == frag[0].first;
        if (one)
        {
            if (isOver)
                for (int t : parts[i].second)
                    overlay[s][(size_t)t] = 1;
            return;
        }
        for (int t : parts[i].second)
            gone[s][(size_t)t] = 1;
        std::map<std::pair<int, std::array<int, 5>>, uint32_t> at;  // corners shared within one label only
        Mesh& o = out[s];
        for (auto& f : frag)
        {
            for (const Vtx& v : f.second)
            {
                const std::array<int, 5> k = {(int)std::lround(v.p[0] * 50), (int)std::lround(v.p[1] * 50), (int)std::lround(v.p[2] * 50),
                                              (int)std::lround(v.uv[0] * 2000), (int)std::lround(v.uv[1] * 2000)};
                auto it = at.emplace(std::make_pair(f.first, k), (uint32_t)o.v.size());
                if (it.second)
                    o.v.push_back(v);
                o.idx.push_back(it.first->second);
            }
            overlay[s].push_back(isOver), gone[s].push_back(0);
        }
    };
    for (size_t i = 0; i < np; ++i)
    {
        NearSet by;  // the metal near it
        if (over[i] || area[i] < kRVPanelM2)
            for (const Tri3& q : metal)
                if (nearPart(q, i, Units(over[i] ? 30.f : 60.f)))
                    by.Add(q);
        if (over[i])
            cut(i, [&](const float* p, const float* n) { return by.Nearest(p, n, Units(30.f) * Units(30.f)); }, true);
        else if (area[i] < kRVPanelM2)
        {
            const Board b = shack_detail::PartBox(*shapes[(size_t)parts[i].first], parts[i].second);
            if (mid[i] >= floorH - 1.f && Cm(2 * std::max({b.h[0], b.h[1], b.h[2]})) > kRVCardSplitCm)
                cut(i, [&](const float* p, const float*) { return by.Nearest(p, nullptr, Units(60.f) * Units(60.f)); }, false);
        }
        else if (Cm(2 * box[i].h[0]) > kRVStripCm && Cm(2 * box[i].h[1]) < kRVStripAcrossCm)
        {
            // a belt: the ends of the panels beside it, seen along it
            const Board& b = box[i];
            std::vector<float> at;
            for (size_t j = 0; j < np; ++j)
            {
                if (j == i || over[j] || flat[j] || area[j] < 0.8f || std::fabs(b.Along(box[j].c, 2)) > b.h[2] + Units(60.f) ||
                    Cm(2 * box[j].h[0]) > kRVStripCm)
                    continue;
                float lo = 1e30f, hi = -1e30f, a0 = 1e30f, a1 = -1e30f;
                for (const Tri3& t : tri[j])
                    for (const float* p : {t.a, t.b, t.c})
                    {
                        lo = std::min(lo, b.Along(p, 0)), hi = std::max(hi, b.Along(p, 0));
                        a0 = std::min(a0, b.Along(p, 1)), a1 = std::max(a1, b.Along(p, 1));
                    }
                if (a0 > b.h[1] + Units(20.f) || a1 < -b.h[1] - Units(20.f))
                    continue;
                for (float x : {lo, hi})
                    if (std::fabs(x) < b.h[0] - Units(80.f))
                        at.push_back(x);
            }
            std::sort(at.begin(), at.end());
            std::vector<float> cuts;
            for (size_t k = 0; k < at.size();)
            {
                size_t e = k;
                float sum = 0;
                while (e < at.size() && at[e] - at[k] < Units(40.f))
                    sum += at[e++];
                const float x = sum / (float)(e - k);
                if (cuts.empty() || x - cuts.back() > Units(100.f))
                    cuts.push_back(x);
                k = e;
            }
            if (!cuts.empty())
                cut(i, [&](const float* p, const float*) {
                    int n = 0;
                    for (float x : cuts)
                        n += b.Along(p, 0) > x;
                    return n;
                }, false);
        }
    }
    for (size_t s = 0; s < out.size(); ++s)
    {
        std::vector<int> g(gone[s].begin(), gone[s].end());
        std::vector<uint8_t> ov;
        for (size_t t = 0; t < g.size(); ++t)
            if (!g[t])
                ov.push_back(overlay[s][t]);
        out[s] = Filter(out[s], g, [](int x) { return x == 0; });
        overlay[s] = std::move(ov);
    }
    return out;
}
}  // namespace rv_detail

// Where a panel's own mesh lies, seen face on (board space): 0 only in an opening the model has, an uncovered stretch at
// least kRVOpeningCm both ways and at least half bare over its bounds (a doorway; 21 Dec, the creator: "you can't
// actually enter RVs anymore until you ... swing a sledgehammer", the one box over the side panel filled its door). A
// smaller bare stretch (a seam, the turned-away edge of a panel that wraps a corner) counts as covered.
inline std::vector<uint8_t> RVCover(const Record& rec, const std::vector<Mesh>& local)
{
    Record tmp = rec;
    tmp.wood.clear();
    for (const Mesh& m : local)
        if (!m.idx.empty())
            AddWood(tmp, m);
    std::vector<uint8_t> cov(rec.state.size(), 1);
    if (tmp.wood.empty())
        return cov;
    std::vector<uint8_t> bare(rec.state.size(), 0), seen(rec.state.size(), 0);
    size_t nBare = 0;
    for (size_t c = 0; c < bare.size(); ++c)
        nBare += bare[c] = Bits(tmp.wood[c]) < kSub * kSub / 4;
    if (nBare * 20 > bare.size() * 17)  // over 85% bare: its faces don't face its thin axis (a roof strip, a curved side,
        return cov;                     // 96 to 100% bare): no map. A door's lower panel, a frame round it, is 66% bare.
    const int need = (int)std::ceil(Units(kRVOpeningCm) * kBoardScale / kCell);
    for (int j0 = 0; j0 < rec.nv; ++j0)
        for (int i0 = 0; i0 < rec.nu; ++i0)
        {
            const int c0 = rec.Index(i0, j0);
            if (!bare[(size_t)c0] || seen[(size_t)c0])
                continue;
            std::vector<int> comp = {c0}, stack = {c0};
            seen[(size_t)c0] = 1;
            int a0 = i0, a1 = i0, b0 = j0, b1 = j0;
            while (!stack.empty())
            {
                const int c = stack.back();
                stack.pop_back();
                const int i = c % rec.nu, j = c / rec.nu;
                a0 = std::min(a0, i), a1 = std::max(a1, i), b0 = std::min(b0, j), b1 = std::max(b1, j);
                const int nb[4][2] = {{i - 1, j}, {i + 1, j}, {i, j - 1}, {i, j + 1}};
                for (auto& q : nb)
                    if (q[0] >= 0 && q[1] >= 0 && q[0] < rec.nu && q[1] < rec.nv)
                    {
                        const int n = rec.Index(q[0], q[1]);
                        if (bare[(size_t)n] && !seen[(size_t)n])
                            seen[(size_t)n] = 1, stack.push_back(n), comp.push_back(n);
                    }
            }
            const int w = a1 - a0 + 1, h = b1 - b0 + 1;
            if (w >= need && h >= need && 2 * (int)comp.size() >= w * h)
                for (int c : comp)
                    cov[(size_t)c] = 0;
        }
    return cov;
}

// A standing RV panel's collision (object space): boxes over its covered squares, so its doorway stays open; one box
// over its span when it has no cover map or would need more than kRVMaxBoxes.
inline std::vector<OBox> RVPieceBoxes(const Planks& pl, const BoardPiece& bp)
{
    const Board& B = pl.planks[(size_t)bp.board];
    if (B.frame)
        return {PieceBounds(B, bp)};
    if ((size_t)bp.board >= pl.cover.size() || pl.cover[(size_t)bp.board].size() != B.rec.state.size())
        return {SkinOf(B, PieceBounds(B, bp))};
    const std::vector<uint8_t>& cov = pl.cover[(size_t)bp.board];
    std::vector<uint8_t> in(B.rec.state.size(), 0);
    size_t n = 0, kept = 0;
    for (int c : bp.cells)
        in[(size_t)c] = cov[(size_t)c], ++n, kept += cov[(size_t)c];
    if (kept == n)
        return {SkinOf(B, PieceBounds(B, bp))};
    std::vector<OBox> out;
    for (const SqRect& q : MergeRects(B.rec, [&](int c) { return in[(size_t)c] != 0; }))
    {
        const PieceBox pb = RectBox(B.rec, q);
        OBox o;
        std::copy(&B.a[0][0], &B.a[0][0] + 9, &o.a[0][0]);
        B.FromLocal(pb.c, o.c);
        for (int ax = 0; ax < 3; ++ax)
            o.h[ax] = pb.h[ax] / kBoardScale;
        out.push_back(SkinOf(B, o));
    }
    if (out.size() > (size_t)kRVMaxBoxes)
        return {SkinOf(B, PieceBounds(B, bp))};
    return out;
}

// Q32: the chassis' triangles (FindRV's: parts whose middle lies under the floor, no floor sheet) cut by planes across the
// RV into sections about kFrameCm long.
struct FrameCut
{
    int n = 0, ax = 0, ua = 2;  // sections; the RV's long axis; its up axis (object axes)
    float lo = 0, len = 1;
    int Section(float x) const { return std::min(n - 1, std::max(0, (int)((x - lo) / len * (float)n))); }
};
inline FrameCut CutFrame(std::vector<Mesh>& cut, std::vector<std::vector<uint8_t>>& overlay, const float* upn, float floorH)
{
    using namespace rv_detail;
    FrameCut fc;
    for (int k = 0; k < 3; ++k)
        if (std::fabs(upn[k]) > std::fabs(upn[fc.ua]))
            fc.ua = k;
    std::vector<const Mesh*> shapes;
    for (const Mesh& m : cut)
        shapes.push_back(&m);
    std::vector<std::vector<uint8_t>> mine(cut.size());
    for (size_t s = 0; s < cut.size(); ++s)
        mine[s].assign(cut[s].Tris(), 0);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const float m2 = kUnitsPerM * kUnitsPerM;
    for (auto& cp : UnweldedParts(shapes))
    {
        const Mesh& m = *shapes[(size_t)cp.first];
        float n[3], a, b, mid;
        const float area = Area(m, cp.second, n);
        Span(m, cp.second, upn, a, b, mid);
        const bool flat = std::fabs(n[0] * upn[0] + n[1] * upn[1] + n[2] * upn[2]) > 0.95f;
        const bool low = mid < floorH - 1.f && !(flat && area >= kRVPanelM2 * m2);
        // (a small or overlaid part along the floor may go with the frame as a card: cut the same way)
        const bool may = a < floorH + Units(20.f) && (area < kRVPanelM2 * m2 || overlay[(size_t)cp.first][(size_t)cp.second[0]] ||
                                                           Cm(2 * shack_detail::PartBox(m, cp.second).h[1]) < kRVMinAcrossCm);
        if (!low && !may)
            continue;
        for (int t : cp.second)
        {
            mine[(size_t)cp.first][(size_t)t] = 1;
            for (int c = 0; low && c < 3; ++c)
                for (int k = 0; k < 3; ++k)
                    lo[k] = std::min(lo[k], m.v[m.idx[3 * t + c]].p[k]), hi[k] = std::max(hi[k], m.v[m.idx[3 * t + c]].p[k]);
        }
    }
    if (lo[0] > hi[0])
        return fc;
    fc.ax = fc.ua == 0 ? 1 : 0;
    for (int k = 0; k < 3; ++k)
        if (k != fc.ua && hi[k] - lo[k] > hi[fc.ax] - lo[fc.ax])
            fc.ax = k;
    fc.lo = lo[fc.ax], fc.len = std::max(1.f, hi[fc.ax] - lo[fc.ax]);
    fc.n = std::max(1, (int)std::lround(Cm(fc.len) / kFrameCm));
    for (size_t s = 0; s < cut.size(); ++s)
    {
        Mesh& m = cut[s];
        const size_t nt = m.Tris();
        std::vector<uint32_t> idx;
        std::vector<uint8_t> ov;
        std::vector<std::vector<Vtx>> bits;
        std::vector<uint8_t> polyOver;
        for (size_t t = 0; t < nt; ++t)
        {
            float a = 1e30f, b = -1e30f;
            for (int c = 0; c < 3; ++c)
                a = std::min(a, m.v[m.idx[3 * t + c]].p[fc.ax]), b = std::max(b, m.v[m.idx[3 * t + c]].p[fc.ax]);
            const int s0 = fc.Section(a), s1 = fc.Section(b);
            if (!mine[s][t] || s0 == s1)
            {
                for (int c = 0; c < 3; ++c)
                    idx.push_back(m.idx[3 * t + c]);
                ov.push_back(overlay[s][t]);
                continue;
            }
            std::vector<Vtx> rest = {m.v[m.idx[3 * t]], m.v[m.idx[3 * t + 1]], m.v[m.idx[3 * t + 2]]};
            for (int q = s0; q <= s1 && rest.size() >= 3; ++q)
            {
                const float x = fc.lo + fc.len * (float)(q + 1) / (float)fc.n;
                std::vector<Vtx> in, out;
                for (size_t i = 0; i < rest.size(); ++i)
                {
                    const Vtx &p = rest[i], &r = rest[(i + 1) % rest.size()];
                    const float dp = p.p[fc.ax] - x, dr = r.p[fc.ax] - x;
                    if (q == s1 || dp <= 0)
                        in.push_back(p);
                    if (q < s1 && dp >= 0)
                        out.push_back(p);
                    if (q < s1 && ((dp < 0 && dr > 0) || (dp > 0 && dr < 0)))
                    {
                        const Vtx v = Lerp(p, r, dp / (dp - dr));
                        in.push_back(v), out.push_back(v);
                    }
                }
                if (in.size() >= 3)
                    bits.push_back(in), polyOver.push_back(overlay[s][t]);
                rest = out;
            }
        }
        size_t bi = 0;
        for (const auto& poly : bits)
        {
            const uint32_t at = (uint32_t)m.v.size();
            for (const Vtx& v : poly)
                m.v.push_back(v);
            for (uint32_t i = 1; i + 1 < poly.size(); ++i)
            {
                idx.push_back(at), idx.push_back(at + i), idx.push_back(at + i + 1);
                ov.push_back(polyOver[bi]);
            }
            ++bi;
        }
        m.idx.assign(idx.begin(), idx.end());
        overlay[s] = ov;
    }
    return fc;
}

// The floor's height along up: the largest flat piece in the lower half (the frame's undertray is smaller; else 15% of
// the height up).
inline float FloorOf(const std::vector<const Mesh*>& shapes, const float* up)
{
    using namespace rv_detail;
    float bottom = 1e30f, top = -1e30f, at = 1e30f, most = 0;
    std::vector<std::array<float, 3>> flat;  // area, middle, facing up or down
    for (auto& cp : UnweldedParts(shapes))
    {
        float n[3], lo, hi, mid;
        const float a = Area(*shapes[(size_t)cp.first], cp.second, n);
        Span(*shapes[(size_t)cp.first], cp.second, up, lo, hi, mid);
        bottom = std::min(bottom, lo), top = std::max(top, hi);
        if (std::fabs(n[0] * up[0] + n[1] * up[1] + n[2] * up[2]) > 0.95f)
            flat.push_back({a, mid, 0.f});
    }
    for (const auto& f : flat)
        if (f[0] > most && f[1] < 0.5f * (bottom + top))
            at = f[1], most = f[0];
    return most < 2.f * kUnitsPerM * kUnitsPerM ? bottom + 0.15f * (top - bottom) : at;
}

// Q34 (22 Dec 2026): a boxcar's whole side is one 8 x 3.7 m sheet in its mesh, and flew off whole: a part of panel size longer
// than kRVBigCm is cut across into lengths of about kRVBigCutCm before anything else looks at the model. Its corners are
// shared within one length only, so each is a part of its own; its inside face has the same ends and is cut at the same
// places (SamePanel's kRVSameCm). A belt (kRVStripAcrossCm) keeps its own rule in RVRefine.
constexpr float kRVBigCm = 480.f, kRVBigCutCm = 270.f;
inline std::vector<Mesh> SplitBig(const std::vector<const Mesh*>& model, int* cutParts = nullptr)
{
    using namespace rv_detail;
    std::vector<Mesh> out;
    for (const Mesh* m : model)
        out.push_back(*m);
    std::vector<std::vector<uint8_t>> gone(model.size());
    for (size_t s = 0; s < model.size(); ++s)
        gone[s].assign(model[s]->Tris(), 0);
    const float m2 = kUnitsPerM * kUnitsPerM;
    bool any = false;
    for (const auto& part : UnweldedParts(model))
    {
        const Mesh& m = *model[(size_t)part.first];
        if (Area(m, part.second) < 1.5f * m2)
            continue;
        const Board b = shack_detail::PartBox(m, part.second);
        if (Cm(2 * b.h[0]) <= kRVBigCm || Cm(2 * b.h[1]) < kRVStripAcrossCm)
            continue;
        float lo = 1e30f, hi = -1e30f;
        for (int t : part.second)
            for (int c = 0; c < 3; ++c)
            {
                const float x = b.Along(m.v[m.idx[3 * t + c]].p, 0);
                lo = std::min(lo, x), hi = std::max(hi, x);
            }
        const int n = std::max(2, (int)std::lround(Cm(hi - lo) / kRVBigCutCm));
        const float len = std::max(1.f, hi - lo);
        any = true;
        if (cutParts)
            ++*cutParts;
        Mesh& o = out[(size_t)part.first];
        std::map<std::pair<int, std::array<int, 8>>, uint32_t> at;  // corners shared within one length only
        auto put = [&](int q, const Vtx& v) {
            const std::array<int, 8> k = {(int)std::lround(v.p[0] * 50), (int)std::lround(v.p[1] * 50), (int)std::lround(v.p[2] * 50),
                                          (int)std::lround(v.uv[0] * 2000), (int)std::lround(v.uv[1] * 2000), (int)std::lround(v.n[0] * 50),
                                          (int)std::lround(v.n[1] * 50), (int)std::lround(v.n[2] * 50)};
            auto it = at.emplace(std::make_pair(q, k), (uint32_t)o.v.size());
            if (it.second)
                o.v.push_back(v);
            o.idx.push_back(it.first->second);
        };
        for (int t : part.second)
        {
            gone[(size_t)part.first][(size_t)t] = 1;
            std::vector<Vtx> rest = {m.v[m.idx[3 * t]], m.v[m.idx[3 * t + 1]], m.v[m.idx[3 * t + 2]]};
            float a = 1e30f, z = -1e30f;
            for (const Vtx& v : rest)
                a = std::min(a, b.Along(v.p, 0)), z = std::max(z, b.Along(v.p, 0));
            auto sec = [&](float x) { return std::min(n - 1, std::max(0, (int)((x - lo) / len * (float)n))); };
            const int q0 = sec(a), q1 = sec(z);
            for (int q = q0; q <= q1 && rest.size() >= 3; ++q)
            {
                const float x = lo + len * (float)(q + 1) / (float)n;
                std::vector<Vtx> in, over;
                for (size_t i = 0; i < rest.size(); ++i)
                {
                    const Vtx &p = rest[i], &r = rest[(i + 1) % rest.size()];
                    const float dp = b.Along(p.p, 0) - x, dr = b.Along(r.p, 0) - x;
                    if (q == q1 || dp <= 0)
                        in.push_back(p);
                    if (q < q1 && dp >= 0)
                        over.push_back(p);
                    if (q < q1 && ((dp < 0 && dr > 0) || (dp > 0 && dr < 0)))
                    {
                        const Vtx v = Lerp(p, r, dp / (dp - dr));
                        in.push_back(v), over.push_back(v);
                    }
                }
                for (size_t i = 1; i + 1 < in.size(); ++i)
                {
                    put(q, in[0]), put(q, in[i]), put(q, in[i + 1]);
                    gone[(size_t)part.first].push_back(0);
                }
                rest = over;
            }
        }
    }
    if (any)
        for (size_t s = 0; s < out.size(); ++s)
        {
            const std::vector<int> g(gone[s].begin(), gone[s].end());
            out[s] = Filter(out[s], g, [](int x) { return x == 0; });
        }
    return out;
}

// An RV's panels from its meshes (object space, one per shape). up: world up in object space. The chassis (the
// triangles of no panel and no card) is left standing: rest box in out.restBox. Ok() when it found at least 3 panels.
inline Planks FindRV(const std::vector<const Mesh*>& whole, const float* up, uint32_t seed, const BoardRules& rules,
                     const RVRules& rr)
{
    using namespace rv_detail;
    const std::vector<Mesh> split = SplitBig(whole);
    std::vector<const Mesh*> model;
    for (const Mesh& m : split)
        model.push_back(&m);
    Planks out;
    out.solid = true;
    out.rules = rules;
    out.rv = true;
    auto bm = std::make_shared<BoardMeshes>();
    float upn[3] = {up[0], up[1], up[2]};
    Normalize(upn);
    std::vector<std::vector<uint8_t>> overlay;
    bm->cut = RVRefine(model, upn, FloorOf(model, upn), overlay);
    const FrameCut fc = CutFrame(bm->cut, overlay, upn, FloorOf(model, upn));
    std::vector<const Mesh*> shapes;
    for (const Mesh& m : bm->cut)
        shapes.push_back(&m);
    bm->owner.resize(shapes.size());
    for (size_t s = 0; s < shapes.size(); ++s)
        bm->owner[s].assign(shapes[s]->Tris(), -1);
    struct Part
    {
        int shape;
        std::vector<int> tris;
        float area = 0, n[3] = {0, 0, 0}, lo = 0, hi = 0, mid = 0;
        Board box;
        int piece = -1;
        bool chassis = false, card = false, over = false;
    };
    std::vector<Part> parts;
    for (auto& cp : UnweldedParts(shapes))
    {
        Part P;
        P.shape = cp.first, P.tris = std::move(cp.second);
        const Mesh& m = *shapes[(size_t)P.shape];
        P.area = Area(m, P.tris, P.n);
        Span(m, P.tris, upn, P.lo, P.hi, P.mid);
        P.box = shack_detail::PartBox(m, P.tris);
        parts.push_back(std::move(P));
    }
    const float m2 = kUnitsPerM * kUnitsPerM, floorH = FloorOf(shapes, upn);
    out.floor = floorH;
    // largest first: a panel's inside face (split along other lines than its outside) goes with the panel whose box,
    // grown kRVSameCm through its thickness, holds its middle, facing the same way
    std::vector<size_t> order(parts.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return parts[a].area > parts[b].area; });
    for (size_t oi : order)
    {
        Part& P = parts[oi];
        const bool flat = std::fabs(P.n[0] * upn[0] + P.n[1] * upn[1] + P.n[2] * upn[2]) > 0.95f;
        if (P.mid < floorH - 1.f && !(flat && P.area >= kRVPanelM2 * m2))
        {
            P.chassis = true;
            continue;
        }
        if (overlay[(size_t)P.shape][(size_t)P.tris[0]] || P.area < kRVPanelM2 * m2 || Cm(2 * P.box.h[1]) < kRVMinAcrossCm)  // trim strips (gutters) are cards
        {
            P.card = true;
            continue;
        }
        for (size_t b = 0; b < out.planks.size() && P.piece < 0; ++b)
        {
            if (SamePanel(out.planks[b], P.box))
                P.piece = (int)b;
        }
        if (P.piece >= 0)
            continue;
        Board B = P.box;
        B.sheet = true;
        B.kg = std::max(1.f, P.area / m2 * kRVSheetKgM2);
        B.h[2] = std::max(B.h[2], Units(0.5f));
        P.piece = (int)out.planks.size();
        out.planks.push_back(B);
    }
    if (out.planks.size() < 3)
    {
        out.mesh = bm;
        return out;
    }
    // cards (rivets, trim, glass) go with the surface they sit on: the panel (or the chassis, -1) whose own triangles lie
    // nearest them. (21 Dec, the creator: "the rivets don't move with the piece that they're attached to"; by nearest box
    // one hitch's or lamp's bolt heads were shared out between two panels, and half of them hung in the air when one
    // panel came off.)
    auto surfOf = [](const Mesh* m, int t, int own) {
        Tri3 f;
        f.a = m->v[m->idx[3 * t]].p, f.b = m->v[m->idx[3 * t + 1]].p, f.c = m->v[m->idx[3 * t + 2]].p, f.part = own;
        for (int k = 0; k < 3; ++k)
            f.lo[k] = std::min({f.a[k], f.b[k], f.c[k]}), f.hi[k] = std::max({f.a[k], f.b[k], f.c[k]});
        const std::vector<int> one = {t};
        Area(*m, one, f.n);
        return f;
    };
    NearSet surf;
    for (const Part& P : parts)
        if (!P.card && (P.piece >= 0 || P.chassis))
            for (int t : P.tris)
                surf.Add(surfOf(shapes[(size_t)P.shape], t, P.chassis ? -1 : P.piece));
    // largest first, each card goes with what it sits on: the surface (a panel, the chassis, or a card already given
    // out) whose triangles most of its area lies nearest; a bolt head goes with the plate under it, the plate with its
    // panel.
    std::vector<size_t> cards;
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].card)
            cards.push_back(i), ++out.details;
    std::stable_sort(cards.begin(), cards.end(), [&](size_t a, size_t b) { return parts[a].area > parts[b].area; });
    std::vector<uint8_t> wasCard(parts.size(), 0);
    for (size_t ci : cards)
    {
        wasCard[ci] = 1;
        Part& P = parts[ci];
        const Mesh& m = *shapes[(size_t)P.shape];
        std::vector<int> own(P.tris.size());
        std::unordered_map<int, float> area;
        for (size_t t = 0; t < P.tris.size(); ++t)
        {
            float c[3] = {0, 0, 0}, n[3];
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 3; ++j)
                    c[j] += m.v[m.idx[3 * P.tris[t] + k]].p[j] / 3.f;
            const std::vector<int> one = {P.tris[t]};
            const float a = Area(m, one, n) + 1e-6f;
            own[t] = surf.Nearest(c, overlay[(size_t)P.shape][(size_t)P.tris[0]] ? n : nullptr, 1e30f);
            area[own[t]] += a;
        }
        float best = -1;  // whole: a long one was cut along the seams already (RVRefine)
        for (auto& kv : area)
            if (kv.second > best)
                best = kv.second, P.piece = kv.first;
        for (int& o : own)
            o = P.piece;
        if (P.piece < 0)
            P.chassis = true, P.card = false;
        for (size_t t = 0; t < P.tris.size(); ++t)  // what sits on it next goes where it went
            surf.Add(surfOf(&m, P.tris[t], own[t]));
    }
    // Q34: a small part must touch what carries it, by way of its carrier's own parts, or it hangs in the air when the metal
    // it does touch comes off (22 Dec: a bus shell's bars, counted as a chassis it hasn't got). One that doesn't goes with the
    // largest it touches that is itself held.
    {
        const size_t np = parts.size();
        const float touch = Units(3.f), bigArea = kRVPanelM2 * m2;
        std::vector<std::array<float, 6>> bb(np);
        for (size_t i = 0; i < np; ++i)
            for (int k = 0; k < 3; ++k)
            {
                const Board& B = parts[i].box;
                const float e = std::fabs(B.a[0][k]) * B.h[0] + std::fabs(B.a[1][k]) * B.h[1] + std::fabs(B.a[2][k]) * B.h[2] + 2 * touch;
                bb[i][(size_t)k] = B.c[k] - e, bb[i][(size_t)k + 3] = B.c[k] + e;
            }
        std::vector<std::vector<int>> beside(np);
        for (size_t i = 0; i < np; ++i)
            for (size_t j = 0; j < i; ++j)
                if (bb[i][0] < bb[j][3] && bb[j][0] < bb[i][3] && bb[i][1] < bb[j][4] && bb[j][1] < bb[i][4] && bb[i][2] < bb[j][5] &&
                    bb[j][2] < bb[i][5] && BoxesOverlap(parts[i].box, parts[j].box, touch) &&
                    PartsTouch(*shapes[(size_t)parts[i].shape], parts[i].tris, *shapes[(size_t)parts[j].shape], parts[j].tris, touch))
                    beside[i].push_back((int)j), beside[j].push_back((int)i);
        std::vector<char> held(np, 0);
        std::vector<int> work;
        for (size_t i = 0; i < np; ++i)
            if (parts[i].area >= bigArea && Cm(2 * parts[i].box.h[1]) >= kRVMinAcrossCm && !wasCard[i])
                held[i] = 1, work.push_back((int)i);
        auto spread = [&] {
            while (!work.empty())
            {
                const int i = work.back();
                work.pop_back();
                for (int j : beside[(size_t)i])
                    if (!held[(size_t)j] && parts[(size_t)j].piece == parts[(size_t)i].piece)
                        held[(size_t)j] = 1, work.push_back(j);
            }
        };
        spread();
        for (bool more = true; more;)
        {
            more = false;
            for (size_t j = 0; j < np; ++j)
            {
                if (held[j])
                    continue;
                int by = -1;
                for (int i : beside[j])
                    if (held[(size_t)i] && (by < 0 || parts[(size_t)i].area > parts[(size_t)by].area))
                        by = i;
                if (by < 0)
                    continue;
                parts[j].piece = parts[(size_t)by].piece, parts[j].chassis = parts[j].piece < 0;
                held[j] = 1, work.push_back((int)j), more = true;
                spread();
            }
        }
    }
    // Q32 (the creator, 22 Dec: "the bottom parts of the frames with the wheels are still on the floor ... need to be
    // dynamic as well ... act as sheet metal too"): the chassis in sections about kFrameCm long, each a piece of its own:
    // it takes hits, comes apart, and comes down with the RV.
    if (rr.frames && fc.n > 0)
    {
        std::vector<std::vector<std::pair<int, int>>> of((size_t)fc.n);
        for (const Part& P : parts)
            if (P.piece < 0)
                for (int t : P.tris)
                {
                    const Mesh& m = *shapes[(size_t)P.shape];
                    float x = 0;
                    for (int c = 0; c < 3; ++c)
                        x += m.v[m.idx[3 * t + c]].p[fc.ax] / 3.f;
                    of[(size_t)fc.Section(x)].push_back({P.shape, t});
                }
        for (const auto& tris : of)
        {
            if (tris.empty())
                continue;
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (const auto& q : tris)
            {
                bm->owner[(size_t)q.first][(size_t)q.second] = (int)out.planks.size();
                const Mesh& m = *shapes[(size_t)q.first];
                for (int c = 0; c < 3; ++c)
                    for (int k = 0; k < 3; ++k)
                        lo[k] = std::min(lo[k], m.v[m.idx[3 * q.second + c]].p[k]), hi[k] = std::max(hi[k], m.v[m.idx[3 * q.second + c]].p[k]);
            }
            // no higher than the floor (the hitch jack's crank: as the rest box below)
            if (upn[fc.ua] > 0)
                hi[fc.ua] = std::max(lo[fc.ua] + 4.f, std::min(hi[fc.ua], floorH));
            else
                lo[fc.ua] = std::min(hi[fc.ua] - 4.f, std::max(lo[fc.ua], -floorH));
            Board B;
            const int other = 3 - fc.ax - fc.ua;
            const bool along = hi[fc.ax] - lo[fc.ax] >= hi[other] - lo[other];
            const int ax[3] = {along ? fc.ax : other, along ? other : fc.ax, fc.ua};
            for (int a = 0; a < 3; ++a)
            {
                for (int k = 0; k < 3; ++k)
                    B.a[a][k] = k == ax[a] ? 1.f : 0.f;
                B.h[a] = std::max(1.f, 0.5f * (hi[ax[a]] - lo[ax[a]]));
                B.c[ax[a]] = 0.5f * (hi[ax[a]] + lo[ax[a]]);
            }
            B.sheet = B.frame = true;
            B.kg = std::max(20.f, kFrameKgM * (hi[fc.ax] - lo[fc.ax]) / kUnitsPerM);
            out.planks.push_back(B);
            ++out.frames;
        }
    }
    // the chassis' bounds (the rest box: its collision while it stands)
    float clo[3] = {1e30f, 1e30f, 1e30f}, chi[3] = {-1e30f, -1e30f, -1e30f};
    for (const Part& P : parts)
    {
        if (P.piece >= 0)
        {
            for (int t : P.tris)
                bm->owner[(size_t)P.shape][(size_t)t] = P.piece;
            continue;
        }
        if (out.frames)
            continue;  // Q32: its sections are pieces
        const Mesh& m = *shapes[(size_t)P.shape];
        for (int t : P.tris)
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k)
                    clo[k] = std::min(clo[k], m.v[m.idx[3 * t + c]].p[k]), chi[k] = std::max(chi[k], m.v[m.idx[3 * t + c]].p[k]);
        ++out.chassisParts;
    }
    // no higher than the floor: the hitch jack's crank reached 44 cm over the trailer's floor, an invisible step that
    // buried its doorway's sill (21 Dec)
    {
        int ua = 0;
        for (int k = 1; k < 3; ++k)
            if (std::fabs(upn[k]) > std::fabs(upn[ua]))
                ua = k;
        if (upn[ua] > 0)
            chi[ua] = std::min(chi[ua], floorH);
        else
            clo[ua] = std::max(clo[ua], -floorH);
    }
    if (out.chassisParts)
        for (int k = 0; k < 3; ++k)
            out.restBox.c[k] = 0.5f * (clo[k] + chi[k]), out.restBox.h[k] = std::max(1.f, 0.5f * (chi[k] - clo[k]));
    // each panel's box grown through its thickness (at most kRVGrowCm each way) to hold what goes with it over its own
    // footprint (its inside face, its window glass): a round that strikes any of it finds the panel on its line (lab
    // 21 Dec: rounds into a trailer's side found "no board" where its inside face lay outside its box). Not along its
    // face: a gutter trim 11 m long, a card on one panel, would stretch that panel's box down the whole trailer.
    {
        std::vector<float> lo(out.planks.size(), 1e30f), hi(out.planks.size(), -1e30f);
        for (size_t s = 0; s < shapes.size(); ++s)
            for (size_t t = 0; t < bm->owner[s].size(); ++t)
            {
                const int b = bm->owner[s][t];
                if (b < 0 || out.planks[(size_t)b].frame)
                    continue;
                const Board& B = out.planks[(size_t)b];
                for (int c = 0; c < 3; ++c)
                {
                    const float* p = shapes[s]->v[shapes[s]->idx[3 * t + c]].p;
                    if (std::fabs(B.Along(p, 0)) > B.h[0] || std::fabs(B.Along(p, 1)) > B.h[1])
                        continue;
                    const float x = std::min(std::max(B.Along(p, 2), -B.h[2] - Units(kRVGrowCm)), B.h[2] + Units(kRVGrowCm));
                    lo[(size_t)b] = std::min(lo[(size_t)b], x), hi[(size_t)b] = std::max(hi[(size_t)b], x);
                }
            }
        for (size_t b = 0; b < out.planks.size(); ++b)
        {
            Board& B = out.planks[b];
            if (B.frame)
                continue;  // its box is its body
            const float l = std::min(lo[b], -B.h[2]), h = std::max(hi[b], B.h[2]);
            const float m = 0.5f * (l + h);
            // the metal's own slab stays for the collision and the body it falls as (21 Dec: knocked-off side panels
            // began inside the grown boxes of the roof and the band and hung there): from the new middle, -m along a[2]
            B.skinK = -m, B.skinH = std::max(B.h[2], Units(kRVSkinMinCm));
            for (int k = 0; k < 3; ++k)
                B.c[k] += B.a[2][k] * m;
            B.h[2] = 0.5f * (h - l);
        }
    }
    const size_t nb = out.planks.size();
    bm->local.assign(nb, std::vector<Mesh>(shapes.size()));
    for (size_t b = 0; b < nb; ++b)
    {
        Board& B = out.planks[b];
        Frame bf;
        bf.k = 2, bf.u = 0, bf.v = 1;
        for (int ax = 0; ax < 3; ++ax)
            bf.lo[ax] = -kBoardScale * B.h[ax], bf.hi[ax] = kBoardScale * B.h[ax];
        InitPanel(B.rec, bf, BoardSheet(), seed * 2654435761u + (uint32_t)b * 40503u + 1u);
        B.rec.tough = rules.tough;
        for (size_t s = 0; s < shapes.size(); ++s)
        {
            Mesh own = Filter(*shapes[s], bm->owner[s], [&](int w) { return w == (int)b; });
            if (!own.idx.empty())
                bm->local[b][s] = MeshToBoard(B, own);
        }
        out.cover.push_back(RVCover(B.rec, bm->local[b]));
        BoardPiece p;
        p.board = (int)b;
        for (int c = 0; c < (int)B.rec.state.size(); ++c)
            p.cells.push_back(c);
        PieceSpan(B, p);
        const float area = (2 * B.h[0] / kUnitsPerM) * (2 * B.h[1] / kUnitsPerM);
        p.hp = p.hpMax = rules.tough * rr.panelHealth * (B.frame ? kFrameHealth : std::min(1.f, std::max(0.9f, area / 3.f)));
        out.pieces.push_back(p);
        B.splitAt = B.rec.version;
    }
    // what meets what (RVUnheld): a panel's corners and edge middles against the other's metal, both ways
    out.meets.assign(nb, {}), out.trim.assign(nb, 0), out.based.assign(nb, 0);
    std::vector<std::vector<Tri3>> metal(nb);
    std::vector<std::vector<std::array<float, 3>>> pts(nb);
    std::vector<std::array<float, 6>> bb(nb, {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f});
    for (size_t b = 0; b < nb; ++b)
        out.trim[b] = !out.planks[b].frame && Cm(2 * out.planks[b].h[1]) < kRVTrimAcrossCm;
    for (const Part& P : parts)
    {
        if (P.piece < 0 || P.card)
            continue;
        const Mesh& m = *shapes[(size_t)P.shape];
        const size_t b = (size_t)P.piece;
        for (int t : P.tris)
        {
            Tri3 q;
            q.a = m.v[m.idx[3 * t]].p, q.b = m.v[m.idx[3 * t + 1]].p, q.c = m.v[m.idx[3 * t + 2]].p, q.part = (int)b;
            for (int k = 0; k < 3; ++k)
            {
                q.lo[k] = std::min({q.a[k], q.b[k], q.c[k]}), q.hi[k] = std::max({q.a[k], q.b[k], q.c[k]});
                bb[b][(size_t)k] = std::min(bb[b][(size_t)k], q.lo[k]), bb[b][(size_t)k + 3] = std::max(bb[b][(size_t)k + 3], q.hi[k]);
            }
            metal[b].push_back(q);
            const float* v[3] = {q.a, q.b, q.c};
            for (int k = 0; k < 3; ++k)
            {
                pts[b].push_back({v[k][0], v[k][1], v[k][2]});
                std::array<float, 3> h;
                for (int j = 0; j < 3; ++j)
                    h[(size_t)j] = 0.5f * (v[k][j] + v[(k + 1) % 3][j]);
                pts[b].push_back(h);
            }
            if (P.lo < floorH + Units(12.f))
                out.based[b] = 1;
        }
    }
    const float meet = Units(kRVMeetCm);
    auto within = [&](size_t a, size_t b, float reach) {
        for (size_t k = 0; k < 3; ++k)
            if (bb[a][k] >= bb[b][k + 3] + reach || bb[b][k] >= bb[a][k + 3] + reach)
                return false;
        for (int way = 0; way < 2; ++way)
        {
            const auto& P = pts[way ? b : a];
            const auto& M = metal[way ? a : b];
            for (size_t i = 0; i < P.size(); ++i)
                for (size_t j = 0; j < M.size(); ++j)
                {
                    bool in = true;
                    for (int k = 0; k < 3; ++k)
                        in &= P[i][(size_t)k] > M[j].lo[k] - reach && P[i][(size_t)k] < M[j].hi[k] + reach;
                    if (in && PointTri2(P[i].data(), M[j].a, M[j].b, M[j].c) < reach * reach)
                        return true;
                }
        }
        return false;
    };
    for (size_t a = 0; a < nb; ++a)
        for (size_t b = a + 1; b < nb; ++b)
            if (within(a, b, meet))
                out.meets[a].push_back((int)b), out.meets[b].push_back((int)a);
    out.backing.assign(nb, {});
    for (size_t b = 0; b < nb; ++b)
    {
        if (!out.trim[b])
            continue;
        const Board& B = out.planks[b];
        const int spots = std::max(3, std::min(16, (int)(Cm(2 * B.h[0]) / 20.f)));
        out.backing[b].assign((size_t)spots, {});
        for (int o : out.meets[b])
            if (!out.trim[(size_t)o])
                for (const Tri3& t : metal[(size_t)o])
                {
                    // the other's metal beside the trim: its span along it, where it comes within reach of its box
                    float lo[3], hi[3];
                    for (int ax = 0; ax < 3; ++ax)
                    {
                        const float x[3] = {B.Along(t.a, ax), B.Along(t.b, ax), B.Along(t.c, ax)};
                        lo[ax] = std::min({x[0], x[1], x[2]}), hi[ax] = std::max({x[0], x[1], x[2]});
                    }
                    if (lo[1] > B.h[1] + meet || hi[1] < -B.h[1] - meet || lo[2] > B.h[2] + meet || hi[2] < -B.h[2] - meet)
                        continue;
                    for (int k = 0; k < spots; ++k)
                    {
                        const float x = B.h[0] * (2.f * (k + 0.5f) / spots - 1.f);
                        std::vector<int>& by = out.backing[b][(size_t)k];
                        if (x >= lo[0] - 1.f && x <= hi[0] + 1.f && std::find(by.begin(), by.end(), o) == by.end())
                            by.push_back(o);
                    }
                }
    }
    // Q32: which frame sections a panel at the floor stands on (their stretches of the RV overlap); a frame stands itself
    out.on.assign(nb, {});
    if (out.frames)
        for (size_t f = nb - (size_t)out.frames; f < nb; ++f)
        {
            out.based[f] = 1;
            const Board& F = out.planks[f];
            const float half = F.h[0] * std::fabs(F.a[0][fc.ax]) + F.h[1] * std::fabs(F.a[1][fc.ax]);
            for (size_t b = 0; b + (size_t)out.frames < nb; ++b)
                if (bb[b][(size_t)fc.ax] < F.c[fc.ax] + half && bb[b][(size_t)fc.ax + 3] > F.c[fc.ax] - half)
                    out.on[b].push_back((int)f);
        }
    for (int k = 0; k < 4; ++k)  // whole, nothing falls: what the rules above don't hold is held by what it meets, or stands
    {
        Planks whole;
        whole.planks = out.planks, whole.pieces = out.pieces;
        whole.meets = out.meets, whole.trim = out.trim, whole.based = out.based, whole.backing = out.backing;
        const std::vector<int> bad = RVUnheld(whole);
        if (bad.empty())
            break;
        for (int i : bad)
        {
            const size_t b = (size_t)out.pieces[(size_t)i].board;
            if (out.trim[b])
                out.trim[b] = 0;
            else
                out.based[b] = 1;
        }
    }
    // Q34: sheets no sheet ties to the ground rest on the nearest that are (a boxcar wall's upper course leans a hand's
    // breadth off its lower one: all of it hung on one corner strip, and 33 sheets fell with that; lab 22 Dec). After the rule above: it only ever adds
    // to what holds a sheet.
    {
        std::vector<int> group(nb, -1);  // sheets that meet, through sheets
        std::vector<char> tied;          // per group: some way to the ground
        for (size_t s0 = 0; s0 < nb; ++s0)
        {
            if (group[s0] >= 0 || out.trim[s0])
                continue;
            const int g = (int)tied.size();
            tied.push_back(0);
            std::vector<int> work = {(int)s0};
            group[s0] = g;
            while (!work.empty())
            {
                const size_t b = (size_t)work.back();
                work.pop_back();
                tied[(size_t)g] |= out.based[b] != 0;
                for (int o : out.meets[b])
                    if (group[(size_t)o] < 0 && !out.trim[(size_t)o])
                        group[(size_t)o] = g, work.push_back(o);
            }
        }
        for (float cm = 20.f; cm <= kRVRestCm; cm += 10.f)
            for (bool more = true; more;)
            {
                more = false;
                for (size_t g = 0; g < tied.size() && !more; ++g)
                {
                    if (tied[g])
                        continue;
                    bool near1 = false;
                    std::vector<std::pair<int, int>> add;  // all along the seam, not its closest spot alone
                    for (size_t a = 0; a < nb; ++a)
                        for (size_t b = 0; b < nb && group[a] == (int)g; ++b)
                            if (group[b] >= 0 && tied[(size_t)group[b]] && within(a, b, Units(std::min(cm + kRVSeamCm, kRVRestCm))))
                                add.push_back({(int)a, (int)b}), near1 = near1 || within(a, b, Units(cm));
                    if (!near1)
                        continue;
                    for (auto [a, b] : add)
                        out.meets[(size_t)a].push_back(b), out.meets[(size_t)b].push_back(a);
                    tied[g] = 1, more = true;
                }
            }
    }
    auto fit = [](Mesh& m) { m.v.shrink_to_fit(), m.idx.shrink_to_fit(); };  // kept as long as the area: no room to grow
    for (Mesh& m : bm->cut)
        fit(m);
    for (auto& b : bm->local)
        for (Mesh& m : b)
            fit(m);
    out.mesh = bm;
    SetGround3(out, upn, Units(kShackGroundCm));
    return out;
}

}  // namespace nvd
