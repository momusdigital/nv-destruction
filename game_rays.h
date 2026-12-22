// NV Destruction: H5, rays through openings (tech/hooks.md H5; audit FINDINGS 5: bhkWorld::PickObject 0x00C696D0 is the
// one road for the game's rays: aiming, AI sight, VATS, picks).
//
// Our wrapper sits in bhkWorld's and bhkWorldM's vtable slot +0xC8 (0x010C417C, 0x010C6ABC). After vanilla's pick, a hit
// whose point lies in an opening of a damaged object (a round hole or an open square: the record says so; no mapping
// from Havok bodies to objects needed) is cast again from beyond the object to the ray's end, and the result is put
// back as one ray. Small openings keep their old collision (DESIGN.md F1); this is how rays see through them.
//
// The query (0x00C696D0's argument): from +0x00 and to +0x10 (Havok units, hkVector4), the result +0x30 (fraction
// +0x40, collidable +0x80), the filter cache +0xA0, a closest-hit collector +0xA4, an all-hits list +0xA8.
#pragma once
#include "game_damage.h"

namespace rays {

typedef bool(__thiscall* PickFn)(void* world, void* query);
PickFn g_vanilla = nullptr;
float g_scale = 0.f;  // game units per Havok unit: 1 / the global at 0x011C582C (read at install)

struct Counters
{
    UInt32 picks = 0, hits = 0, nearDamaged = 0, passed = 0, listMode = 0, recastHit = 0;
} C;

// Is the world point in an opening of a damaged object? Gives the object and the point's depth along the ray to the
// object's far side (world units).
// coll: the collidable the ray met. Only the object's own collision has its openings: the ground at a broken fence's foot, or
// someone standing in the gap, is met as ever (until 22 Dec rays passed both).
bool InOpening(const float* w, const float* dir, void* coll, float& beyond)
{
    void* met = nullptr;
    bool asked = false;
    for (auto& kv : dmg::g_objs)
    {
        dmg::Obj& o = kv.second;
        // nv-visuals patch 13: a vehicle's sheet-metal sides count as panels here, each by its own frame
        bool damaged = o.rec.shape == nvd::Shape::Panel && (!o.rec.holes.empty() || o.rec.OpenCells() > 0);
        for (const nvd::Record& r : o.sides)
            damaged |= !r.holes.empty() || r.OpenCells() > 0;
        if (!damaged)
            continue;
        float dx = w[0] - o.center[0], dy = w[1] - o.center[1], dz = w[2] - o.center[2];
        if (dx * dx + dy * dy + dz * dz > o.radius * o.radius)
            continue;
        ++C.nearDamaged;
        if (!asked)
            met = coll ? ((void*(__cdecl*)(void*))0x0062B4E0)(coll) : nullptr, asked = true;
        if (!met || g::Id(met) != o.id)
            continue;
        void* ref = g::Ref(o.id);
        if (!ref)
            continue;
        float p[3], d[3];
        if (!dmg::ToRoot(ref, w, p, dir, d))
            continue;
        const size_t nrec = o.sides.empty() ? 1 : o.sides.size();
        for (size_t s = 0; s < nrec; ++s)
        {
            const nvd::Record& r = o.sides.empty() ? o.rec : o.sides[s];
            if (r.shape != nvd::Shape::Panel || (r.holes.empty() && r.OpenCells() == 0))
                continue;
            const nvd::Frame& f = r.f;
            if (dmg::L.logHits)
                dmg::Log("ray near %08X: world %.1f %.1f %.1f local %.1f %.1f %.1f (k %d lo %.1f hi %.1f) in opening %d", o.id, w[0],
                         w[1], w[2], p[0], p[1], p[2], f.k, f.lo[f.k], f.hi[f.k], (int)dmg::InOpening(r, p));
            // the hit is on the panel: within its thickness (plus a margin) along the thin axis
            float m = 12.f;  // collision shells sit outside the visible faces (lab: 2.2 units on one barricade, 9.2 on another, 13 Dec)
            if (p[f.k] < f.lo[f.k] - m || p[f.k] > f.hi[f.k] + m)
                continue;
            if (!o.sides.empty() && (p[f.u] < f.lo[f.u] || p[f.u] > f.hi[f.u] || p[f.v] < f.lo[f.v] || p[f.v] > f.hi[f.v]))
                continue;  // a side's slab reaches past its face: only within the face
            if (!dmg::InOpening(r, p))
                continue;
            float sc = std::max(0.01f, g::World(g::Node(ref)).s);
            float along = std::fabs(d[f.k]) > 0.05f ? std::fabs(d[f.k]) : 0.05f;
            float toFar = d[f.k] > 0 ? f.hi[f.k] - p[f.k] : p[f.k] - f.lo[f.k];
            beyond = (std::max(0.f, toFar) + m) / along * sc;
            return true;
        }
    }
    return false;
}

bool __fastcall Pick(void* world, void*, void* query)
{
    bool found = g_vanilla(world, query);
    ++C.picks;
    if (!found || dmg::g_objs.empty() || g_scale <= 0.f)
        return found;
    ++C.hits;
    char* q = (char*)query;
    if (*(void**)(q + 0xA8))
    {
        ++C.listMode;  // the all-hits list: left as vanilla's (the caller reads the list itself)
        return found;
    }
    float* from = (float*)q;
    float* to = (float*)(q + 0x10);
    float frac = *(float*)(q + 0x40);
    float a[3], b[3], dir[3], hit[3];
    for (int k = 0; k < 3; ++k)
        a[k] = from[k] * g_scale, b[k] = to[k] * g_scale;
    float len = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
    if (len < 1.f)
        return found;
    for (int k = 0; k < 3; ++k)
        dir[k] = (b[k] - a[k]) / len, hit[k] = a[k] + dir[k] * frac * len;
    float beyond = 0;
    if (!InOpening(hit, dir, *(void**)(q + 0x80), beyond))
        return found;
    ++C.passed;
    float t0 = frac + beyond / len;  // where the second cast starts, as a share of the whole ray
    if (t0 >= 1.f)
    {
        *(float*)(q + 0x40) = 1.f;
        *(void**)(q + 0x80) = nullptr;
        return false;
    }
    alignas(16) float saved[4];
    std::memcpy(saved, from, 16);
    for (int k = 0; k < 3; ++k)
        from[k] = (a[k] + dir[k] * t0 * len) / g_scale;
    bool again = g_vanilla(world, query);  // (vanilla itself: no way back into this one)
    std::memcpy(from, saved, 16);
    float f2 = *(float*)(q + 0x40);
    if (!again)
    {
        *(float*)(q + 0x40) = 1.f;
        *(void**)(q + 0x80) = nullptr;
        return false;
    }
    ++C.recastHit;
    *(float*)(q + 0x40) = t0 + (1.f - t0) * f2;
    return true;
}

bool PatchSlot(UInt32 slot)
{
    void** p = (void**)(uintptr_t)slot;
    if ((UInt32)(uintptr_t)*p != 0x00C696D0)
        return false;
    DWORD old;
    VirtualProtect(p, 4, PAGE_READWRITE, &old);
    *p = (void*)&Pick;
    VirtualProtect(p, 4, old, &old);
    return true;
}

bool Install(float scale)
{
    g_scale = scale;
    g_vanilla = (PickFn)0x00C696D0;
    bool a = PatchSlot(0x010C417C), b = PatchSlot(0x010C6ABC);
    return a && b;
}

}  // namespace rays
