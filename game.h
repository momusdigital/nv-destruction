// NV Destruction: what the plugin reads and calls in the game (FalloutNV.exe 1.4.0.525). Every address is from the FNV
// decomp or the plain exe (audit/FINDINGS.md); offsets checked in the lab are marked "lab".
#pragma once
#include <unordered_map>
#include "core/cut.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

typedef uint32_t UInt32;

namespace g {

// 16-aligned scratch: MinGW's 32-bit code doesn't realign the stack, so alignas on a local isn't kept (the lab's
// anti-crash log caught the game's SSE moves into such buffers: Havok's info, the pick's ray, 13 Dec).
template <size_t N> struct Aligned
{
    uint8_t raw[N + 16];
    uint8_t* p() { return (uint8_t*)(((uintptr_t)raw + 15) & ~(uintptr_t)15); }
};

// ---- forms and references
inline uint8_t Type(const void* form) { return *((const uint8_t*)form + 0x04); }
inline UInt32 Id(const void* form) { return *(const UInt32*)((const char*)form + 0x0C); }
inline UInt32 Flags(const void* form) { return *(const UInt32*)((const char*)form + 0x08); }
inline void* Base(void* ref) { return *(void**)((char*)ref + 0x20); }
inline float* Pos(void* ref) { return (float*)((char*)ref + 0x30); }
inline void* Cell(void* ref) { return *(void**)((char*)ref + 0x40); }
inline void* Player() { return *(void**)0x011DEA3C; }
const uint8_t kStatic = 0x20, kMovableStatic = 0x24, kCharacter = 0x3B, kCreature = 0x3C;
// TESObjectCELL: flags byte at +0x24, bit 0 interior (decomp tesobjectcell)
inline bool Interior(void* cell) { return cell && (*((uint8_t*)cell + 0x24) & 1); }
// The reference's 3D root: its render state (+0x64), node at +0x14 (decomp TESObjectREFR::Get3D 0x0043FCD0)
inline void* Node(void* ref)
{
    void* rs = *(void**)((char*)ref + 0x64);
    return rs ? *(void**)((char*)rs + 0x14) : nullptr;
}
// The model path of a static's base (TESModel at +0x30, its path at +0x34: BSString {char*, len})
inline const char* Model(void* base)
{
    if (!base || (Type(base) != kStatic && Type(base) != kMovableStatic))
        return "";
    const char* p = *(const char**)((char*)base + 0x34);
    return p ? p : "";
}
typedef void*(__cdecl* LookupFn)(UInt32);
inline void* Form(UInt32 id) { return ((LookupFn)0x004839C0)(id); }

// ---- NiObjects
struct Rtti
{
    const char* name;
    const Rtti* parent;
};
inline const Rtti* RttiOf(void* obj)
{
    if (!obj)
        return nullptr;
    void** vt = *(void***)obj;
    return ((const Rtti*(__thiscall*)(void*))vt[2])(obj);  // slot 0 the destructor, 1 DeleteThis, 2 GetRTTI (lab)
}
inline const char* RttiName(void* obj)
{
    const Rtti* r = RttiOf(obj);
    return r && r->name ? r->name : "?";
}
inline bool IsKind(void* obj, const char* name)
{
    for (const Rtti* r = RttiOf(obj); r; r = r->parent)
        if (r->name && std::strcmp(r->name, name) == 0)
            return true;
    return false;
}
inline const char* NodeName(void* obj)
{
    const char* n = *(const char**)((char*)obj + 0x08);  // NiObjectNET: name (NiFixedString) at +0x08
    return n ? n : "";
}
inline void IncRef(void* obj) { InterlockedIncrement((volatile LONG*)((char*)obj + 4)); }
inline void DecRef(void* obj)
{
    if (InterlockedDecrement((volatile LONG*)((char*)obj + 4)) == 0)
        ((void(__thiscall*)(void*))(*(void***)obj)[1])(obj);  // NiRefObject::DeleteThis
}

// NiAVObject: parent +0x18, collision object +0x1C, flags +0x30; local rotate +0x34 (3x3 rows), translate +0x58,
// scale +0x64; world rotate +0x68, translate +0x8C, scale +0x98 (lab: the root's world translate is the ref's position)
struct Xf
{
    float r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float t[3] = {0, 0, 0};
    float s = 1;
    void Apply(const float* p, float* out) const
    {
        float x = p[0] * s, y = p[1] * s, z = p[2] * s;
        out[0] = r[0] * x + r[1] * y + r[2] * z + t[0];
        out[1] = r[3] * x + r[4] * y + r[5] * z + t[1];
        out[2] = r[6] * x + r[7] * y + r[8] * z + t[2];
    }
    void Rotate(const float* v, float* out) const
    {
        float x = v[0], y = v[1], z = v[2];
        out[0] = r[0] * x + r[1] * y + r[2] * z;
        out[1] = r[3] * x + r[4] * y + r[5] * z;
        out[2] = r[6] * x + r[7] * y + r[8] * z;
    }
    Xf Inverse() const
    {
        Xf i;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                i.r[a * 3 + b] = r[b * 3 + a];
        i.s = s != 0 ? 1.f / s : 1.f;
        float nt[3] = {-t[0], -t[1], -t[2]}, rt[3];
        i.Rotate(nt, rt);
        for (int k = 0; k < 3; ++k)
            i.t[k] = rt[k] * i.s;
        return i;
    }
    // this after b: p -> this(b(p))
    Xf After(const Xf& b) const
    {
        Xf c;
        for (int a = 0; a < 3; ++a)
            for (int k = 0; k < 3; ++k)
                c.r[a * 3 + k] = r[a * 3 + 0] * b.r[0 * 3 + k] + r[a * 3 + 1] * b.r[1 * 3 + k] + r[a * 3 + 2] * b.r[2 * 3 + k];
        c.s = s * b.s;
        float bt[3];
        Rotate(b.t, bt);
        for (int k = 0; k < 3; ++k)
            c.t[k] = bt[k] * s + t[k];
        return c;
    }
};
inline Xf World(void* av)
{
    Xf x;
    std::memcpy(x.r, (char*)av + 0x68, 36);
    std::memcpy(x.t, (char*)av + 0x8C, 12);
    x.s = *(float*)((char*)av + 0x98);
    return x;
}
inline Xf Local(void* av)
{
    Xf x;
    std::memcpy(x.r, (char*)av + 0x34, 36);
    std::memcpy(x.t, (char*)av + 0x58, 12);
    x.s = *(float*)((char*)av + 0x64);
    return x;
}
inline void* Parent(void* av) { return *(void**)((char*)av + 0x18); }
inline void SetLocal(void* av, const Xf& x)
{
    std::memcpy((char*)av + 0x34, x.r, 36);
    std::memcpy((char*)av + 0x58, x.t, 12);
    *(float*)((char*)av + 0x64) = x.s;
}
inline void* Collision(void* av) { return *(void**)((char*)av + 0x1C); }
inline UInt32 AvFlags(void* av) { return *(UInt32*)((char*)av + 0x30); }

// NiNode children: NiTArray at +0x9C {vtable, data +0xA0, capacity +0xA4, first free +0xA6, used +0xA8}
template <class F> void ForChildren(void* node, F f)
{
    void** data = *(void***)((char*)node + 0xA0);
    uint16_t n = *(uint16_t*)((char*)node + 0xA6);
    for (uint16_t i = 0; data && i < n; ++i)
        if (data[i])
            f(data[i]);
}

// The game's bullet and blast decals hang under a BGSDecalNode ("Decal Node") below the object's root, added at the
// first hit: not the object's own shapes, so the walks below never count them (with decals on, the game's default, the
// shape count changed and every rebuild was refused: an RTX visual overhaul test, 17 Dec).
inline bool DecalNode(void* node) { return IsKind(node, "BGSDecalNode"); }

// nv-visuals patch 16: the extra shapes of a cut shape split into tiles (core/tiles.h) are named so (NiObjectNET name,
// +0x08). They hang beside the shape they came from; the walks below skip them, so an object's shapes are the model's.
constexpr const char* kTileName = "NVDTile";
inline bool TileShape(void* obj) { return std::strcmp(NodeName(obj), kTileName) == 0; }
// An object's name set (NiGlobalStringTable::AddString 0x00A5B690, cdecl, gives a reference; NiObjectNET's fixed-string
// assignment 0x00A5B950, thiscall, takes its own; ours is given back)
inline void SetName(void* obj, const char* name)
{
    char* s = ((char*(__cdecl*)(const char*))0x00A5B690)(name);
    if (!s)
        return;
    ((void(__thiscall*)(void*, char**))0x00A5B950)(obj, &s);
    InterlockedDecrement((volatile LONG*)(s - 8));
}

// Every NiTriShape / NiTriStrips under a node, depth first, with its path of child indexes (stable across reloads).
template <class F> void ForGeometry(void* node, F f, int depth = 0)
{
    if (!node || depth > 12 || DecalNode(node))
        return;
    if (IsKind(node, "NiGeometry"))
    {
        if (!TileShape(node))
            f(node);
        return;
    }
    if (IsKind(node, "NiNode"))
        ForChildren(node, [&](void* c) { ForGeometry(c, f, depth + 1); });
}

// nv-visuals patch 16: every tile shape under a node (the walk ForGeometry skips them in)
template <class F> void ForTiles(void* node, F f, int depth = 0)
{
    if (!node || depth > 12 || DecalNode(node))
        return;
    if (IsKind(node, "NiGeometry"))
    {
        if (TileShape(node))
            f(node);
        return;
    }
    if (IsKind(node, "NiNode"))
        ForChildren(node, [&](void* c) { ForTiles(c, f, depth + 1); });
}

// The same walk with each shape's transform to the root (local transforms composed below the root): for a tree that
// was loaded and never placed, whose world transforms aren't set.
template <class F> void ForGeometryXf(void* node, const Xf& acc, F f, int depth = 0)
{
    if (!node || depth > 12 || DecalNode(node))
        return;
    if (IsKind(node, "NiGeometry"))
    {
        if (!TileShape(node))
            f(node, depth ? acc.After(Local(node)) : acc);
        return;
    }
    if (IsKind(node, "NiNode"))
    {
        Xf here = depth ? acc.After(Local(node)) : acc;
        ForChildren(node, [&](void* c) { ForGeometryXf(c, here, f, depth + 1); });
    }
}

// A model loaded fresh from its file (BSStream, as the distant-object loader does it, 0x006F71E0): its geometry still
// has every array. The game frees texture coordinates and colours after a shape is first drawn when the file's keep
// flags say so (lab 13 Dec: shack walls keep 0x33, positions, normals and indices only).
inline void* LoadNif(const char* path)
{
    alignas(16) static char stream[0x600];
    std::memset(stream, 0, sizeof stream);
    ((void*(__thiscall*)(void*))0x0043CFD0)(stream);
    void* top = nullptr;
    // 0x00C3A8A0 (path, an open file or null: it opens the path itself), ret 8
    if (((bool(__thiscall*)(void*, const char*, void*))0x00C3A8A0)(stream, path, nullptr))
    {
        top = ((void*(__thiscall*)(void*, unsigned))0x0043B200)(stream, 0);
        if (top)
            IncRef(top);
    }
    ((void(__thiscall*)(void*))0x0043D090)(stream);
    return top;
}

// NiGeometry: its data at +0xB8 (NiGeometry::ReplaceModelData 0x00A80680 writes it)
inline void* GeomData(void* shape) { return *(void**)((char*)shape + 0xB8); }

// NiGeometryData: vertices count +0x8, data flags +0xC (texture sets in the low 6 bits, the tangent method 0xF000),
// vertex +0x20, normal +0x24 (three blocks with tangents), colour +0x28, texture +0x2C.
// NiTriShapeData: triangles +0x40, list +0x48. NiTriStripsData: triangles +0x40, strips +0x44, lengths +0x48, lists +0x4C.
struct GeomInfo
{
    uint16_t verts = 0, flags = 0, tris = 0;
    bool strips = false, ok = false;
};

inline GeomInfo Info(void* shape)
{
    GeomInfo gi;
    void* d = GeomData(shape);
    if (!d)
        return gi;
    gi.verts = *(uint16_t*)((char*)d + 0x8);
    gi.flags = *(uint16_t*)((char*)d + 0xC);
    gi.tris = *(uint16_t*)((char*)d + 0x40);
    gi.strips = IsKind(shape, "NiTriStrips");
    gi.ok = *(void**)((char*)d + 0x20) != nullptr && (IsKind(shape, "NiTriShape") || gi.strips);
    return gi;
}

// The mesh of a shape in its root's space (toRoot: the shape's world transform after the root's inverse).
inline bool ReadMesh(void* shape, const Xf& toRoot, nvd::Mesh& m)
{
    GeomInfo gi = Info(shape);
    if (!gi.ok)
        return false;
    char* d = (char*)GeomData(shape);
    const float* V = *(const float**)(d + 0x20);
    const float* N = *(const float**)(d + 0x24);
    const float* C = *(const float**)(d + 0x28);
    const float* T = *(const float**)(d + 0x2C);
    const bool tb = N && (gi.flags & 0xF000);
    m = nvd::Mesh();
    m.hasN = N != nullptr, m.hasUV = T != nullptr, m.hasC = C != nullptr, m.hasTB = tb;
    m.v.resize(gi.verts);
    for (uint16_t i = 0; i < gi.verts; ++i)
    {
        nvd::Vtx& x = m.v[i];
        toRoot.Apply(V + i * 3, x.p);
        if (N)
            toRoot.Rotate(N + i * 3, x.n);
        if (tb)
        {
            toRoot.Rotate(N + (gi.verts + i) * 3, x.t);
            toRoot.Rotate(N + (2 * gi.verts + i) * 3, x.b);
        }
        if (T)
            x.uv[0] = T[i * 2], x.uv[1] = T[i * 2 + 1];
        if (C)
            std::memcpy(x.c, C + i * 4, 16);
    }
    if (!gi.strips)
    {
        const uint16_t* L = *(const uint16_t**)(d + 0x48);
        if (!L)
            return false;
        m.idx.assign(L, L + gi.tris * 3);
    }
    else
    {
        uint16_t ns = *(uint16_t*)(d + 0x44);
        const uint16_t* lens = *(const uint16_t**)(d + 0x48);
        const uint16_t* lists = *(const uint16_t**)(d + 0x4C);
        if (!lens || !lists)
            return false;
        const uint16_t* p = lists;
        for (uint16_t s = 0; s < ns; ++s)
        {
            for (uint16_t i = 2; i < lens[s]; ++i)
            {
                uint16_t a = p[i - 2], b = p[i - 1], c = p[i];
                if (a == b || b == c || a == c)
                    continue;
                if (i & 1)
                    m.idx.insert(m.idx.end(), {a, c, b});
                else
                    m.idx.insert(m.idx.end(), {a, b, c});
            }
            p += lens[s];
        }
    }
    for (uint32_t i : m.idx)
        if (i >= gi.verts)
            return false;
    return true;
}

typedef void*(__cdecl* AllocFn)(unsigned int);
inline void* GameNew(unsigned int n) { return ((AllocFn)0x00401000)(n); }  // as CreateBoxMesh 0x004B2EB0 allocates arrays
inline void* NiMalloc(unsigned int n) { return ((AllocFn)0x00AA1070)(n); }   // its index list
inline void* NiNewObj(unsigned int n) { return ((AllocFn)0x00AA13E0)(n); }   // NiObjects (0x00A74415)
typedef void*(__thiscall* TriShapeDataCtor)(void*, uint16_t, float*, float*, float*, float*, uint16_t, int, uint16_t, uint16_t*);
typedef void(__thiscall* ReplaceDataFn)(void*, void*);
typedef void*(__thiscall* StripsDataCtor)(void*, uint16_t, float*, float*, float*, float*, uint16_t, int, uint16_t, uint16_t, uint16_t*, uint16_t*);

// nv-visuals patches 3 and 5: triangles as long strips. A triangle that shares the strip's last edge (in the winding
// the strip's parity gives) joins with one index; any other starts after degenerate joins, at an even place so it keeps
// its winding. Strips stop at 60,000 indices. Returns the triangles the strips hold, degenerate ones included (the
// 16-bit count NiTriStripsData keeps): patch 5's edge joins brought a quad grid from ~4 strip triangles per real one to
// ~1.05 (2,400 -> 2,516), so heavy damage no longer passes 65,535 (patch 3 then fell back to one strip per triangle:
// 11,172 draws a frame under New Vegas RTX and 5-6 s frames after a long minigun burst, the creator, 18 Dec).
// nv-visuals patch 7 (18 Dec): the strip walks the mesh. After each triangle it continues with any unused triangle
// across its last edge (a directed-edge table), not only the next one in order, and a new strip starts at the unused
// triangle with the fewest free neighbours, turned so its last edge leads on. The barricade's real cut came to ~5.8
// strip triangles per real one with the in-order joins (holes cut fans, not quad grids), past 65,000 with no round
// holes left, so every new hole was pruned at once ("it stops showing tiny bullet holes", the creator). Now ~2.9.
inline unsigned Stitch(const std::vector<uint32_t>& idx, std::vector<uint16_t>& st, std::vector<uint16_t>& lens)
{
    const size_t nt = idx.size() / 3;
    std::unordered_multimap<uint32_t, uint32_t> edge;  // directed edge (a<<16|b) -> triangle with a->b in its winding
    edge.reserve(nt * 3);
    for (size_t t = 0; t < nt; ++t)
        for (int e = 0; e < 3; ++e)
            edge.emplace((uint32_t)(idx[t * 3 + e] & 0xFFFF) << 16 | (idx[t * 3 + (e + 1) % 3] & 0xFFFF), (uint32_t)t);
    std::vector<char> used(nt, 0);
    std::vector<uint16_t> one;
    auto flush = [&]() {
        if (one.empty())
            return;
        st.insert(st.end(), one.begin(), one.end());
        lens.push_back((uint16_t)one.size());
        one.clear();
    };
    // the triangle t rotated so that its directed edge x->y comes first: returns its third vertex
    auto third = [&](size_t t, uint16_t x, uint16_t y) -> int {
        for (int e = 0; e < 3; ++e)
            if ((uint16_t)idx[t * 3 + e] == x && (uint16_t)idx[t * 3 + (e + 1) % 3] == y)
                return (uint16_t)idx[t * 3 + (e + 2) % 3];
        return -1;
    };
    size_t next = 0;
    for (;;)
    {
        // extend the current strip across its last edge while a neighbour fits
        if (one.size() >= 2 && one.size() <= 60000)
        {
            const bool odd = (one.size() - 2) % 2;
            const uint16_t p = one[one.size() - 2], q = one.back();
            const uint16_t x = odd ? q : p, y = odd ? p : q;  // the directed edge the next triangle must hold
            auto range = edge.equal_range((uint32_t)x << 16 | y);
            bool joined = false;
            for (auto it = range.first; it != range.second; ++it)
                if (!used[it->second])
                {
                    int c = third(it->second, x, y);
                    if (c < 0)
                        continue;
                    used[it->second] = 1;
                    one.push_back((uint16_t)c);
                    joined = true;
                    break;
                }
            if (joined)
                continue;
        }
        // a new strip: the unused triangle with the fewest unused neighbours (strips grow from the ends of regions
        // inward), rotated so its last edge leads to an unused neighbour
        while (next < nt && used[next])
            ++next;
        if (next >= nt)
            break;
        auto freeAcross = [&](uint16_t x, uint16_t y) {  // unused triangles holding directed edge x->y
            int n = 0;
            auto range = edge.equal_range((uint32_t)x << 16 | y);
            for (auto it = range.first; it != range.second; ++it)
                n += !used[it->second];
            return n;
        };
        size_t best = next;
        int bestDeg = 4;
        for (size_t t = next, seen = 0; t < nt && seen < 64; ++t)
            if (!used[t])
            {
                ++seen;
                int deg = 0;
                for (int e = 0; e < 3; ++e)
                    deg += freeAcross((uint16_t)idx[t * 3 + (e + 1) % 3], (uint16_t)idx[t * 3 + e]) > 0;
                if (deg > 0 && deg < bestDeg)
                    bestDeg = deg, best = t;
                if (deg == 1)
                    break;
            }
        used[best] = 1;
        uint16_t a = (uint16_t)idx[best * 3], b = (uint16_t)idx[best * 3 + 1], c = (uint16_t)idx[best * 3 + 2];
        if (one.size() > 60000)
            flush();
        // the strip's next triangle sits after position 3 of this one; from an even start it needs directed edge c->b
        // (odd: b->c). Pick the rotation that has a neighbour there; joins below keep this triangle at an even place.
        for (int rot = 0; rot < 3; ++rot)
        {
            if (freeAcross(c, b) > 0)
                break;
            uint16_t t0 = a;
            a = b, b = c, c = t0;
        }
        if (!one.empty())
        {
            one.push_back(one.back());
            one.push_back(a);
            one.push_back(a);
            if ((one.size() - 1) % 2)
                one.push_back(a);
        }
        else
            one.push_back(a);
        one.push_back(b);
        one.push_back(c);
    }
    flush();
    unsigned n = 0;
    for (uint16_t l : lens)
        n += l - 2u;
    return n;
}
constexpr unsigned kMaxStripTris = 65000;

// A new NiTriShapeData from a mesh in root space, given to the shape in place of its data (NiTriShape only).
// Returns false if it doesn't fit (16-bit) or the shape isn't a NiTriShape.
// Builds new geometry data for the shape from the mesh and puts it on the shape. Returns the new data (the shape holds
// the only reference), or null.
// nv-visuals patch 12: writing a mesh is two steps. PrepareMesh builds the arrays (positions back in the shape's own
// space, normals, tangents, colours, UVs, and the stitched strips or the triangle list) and touches nothing of the
// game's, so a worker thread can do it; WritePrepared copies them into the game's own allocations and builds the data
// (main thread). Stitching a cut barricade was most of the 5-10 ms its write still took in the frame.
struct Prepared
{
    bool ok = false, strips = false, tb = false, hasN = false, hasC = false, hasT = false;
    uint16_t nv = 0, nt = 0, sets = 0, tbFlags = 0;
    unsigned tris = 0;
    std::vector<float> V, N, C, T;
    std::vector<uint16_t> L, st, lens;
};

inline bool PrepareMesh(const Xf& toRoot, const nvd::Mesh& m, uint16_t flags, bool strips, Prepared& pr)
{
    pr = Prepared();
    if (m.v.size() > 65000 || m.idx.size() / 3 > 65000)
        return false;
    const Xf back = toRoot.Inverse();
    const uint16_t nv = (uint16_t)m.v.size(), nt = (uint16_t)(m.idx.size() / 3);
    const bool tb = m.hasTB && (flags & 0xF000);
    pr.strips = strips, pr.tb = tb, pr.nv = nv, pr.nt = nt, pr.hasN = m.hasN, pr.hasC = m.hasC, pr.hasT = m.hasUV;
    pr.V.resize(nv * 3);
    if (m.hasN)
        pr.N.resize(nv * 3 * (tb ? 3 : 1));
    if (m.hasC)
        pr.C.resize(nv * 4);
    if (m.hasUV)
        pr.T.resize(nv * 2);
    float* V = pr.V.data();
    float* N = m.hasN ? pr.N.data() : nullptr;
    float* C = m.hasC ? pr.C.data() : nullptr;
    float* T = m.hasUV ? pr.T.data() : nullptr;
    for (uint16_t i = 0; i < nv; ++i)
    {
        const nvd::Vtx& x = m.v[i];
        back.Apply(x.p, V + i * 3);
        if (N)
        {
            back.Rotate(x.n, N + i * 3);
            nvd::Normalize(N + i * 3);
            if (tb)
            {
                back.Rotate(x.t, N + (nv + i) * 3);
                nvd::Normalize(N + (nv + i) * 3);
                back.Rotate(x.b, N + (2 * nv + i) * 3);
                nvd::Normalize(N + (2 * nv + i) * 3);
            }
        }
        if (T)
            T[i * 2] = x.uv[0], T[i * 2 + 1] = x.uv[1];
        if (C)
            std::memcpy(C + i * 4, x.c, 16);
    }
    pr.sets = flags & 0x3F;
    if (T && !pr.sets)
        pr.sets = 1;
    pr.tbFlags = tb ? (flags & 0xF000) : 0;
    if (strips)
    {
        // nv-visuals patch 3 (17 Dec): the triangles go out stitched into long strips joined by degenerate triangles,
        // each triangle starting at an even place so it keeps its winding. One strip of three per triangle was one draw
        // per triangle: a cut water tank (4 shapes) came to 3,600 draws a frame under New Vegas RTX, each a new mesh to
        // hash and build (1.2 s frames while shooting it).
        if (Stitch(m.idx, pr.st, pr.lens) > kMaxStripTris)  // patch 5: never one strip per triangle; Apply prunes and cuts again
            return false;
        for (uint16_t l : pr.lens)
            pr.tris += l - 2u;
    }
    else
    {
        pr.L.resize(m.idx.size());
        for (size_t i = 0; i < m.idx.size(); ++i)
            pr.L[i] = (uint16_t)m.idx[i];
    }
    pr.ok = true;
    return true;
}

inline void* WritePrepared(void* shape, const Prepared& pr)
{
    if (!pr.ok || !IsKind(shape, pr.strips ? "NiTriStrips" : "NiTriShape"))
        return nullptr;
    const uint16_t nv = pr.nv, nt = pr.nt;
    float* V = (float*)GameNew(nv * 12 + 4);
    float* N = pr.hasN ? (float*)GameNew(nv * 12 * (pr.tb ? 3 : 1) + 4) : nullptr;
    float* C = pr.hasC ? (float*)GameNew(nv * 16 + 4) : nullptr;
    float* T = pr.hasT ? (float*)GameNew(nv * 8 + 4) : nullptr;
    uint16_t* L = pr.strips ? nullptr : (uint16_t*)NiMalloc(nt * 6 + 2);  // patch 3: strips build their own lists
    if (!V || (!L && !pr.strips))
        return nullptr;
    std::memcpy(V, pr.V.data(), pr.V.size() * 4);
    if (N)
        std::memcpy(N, pr.N.data(), pr.N.size() * 4);
    if (C)
        std::memcpy(C, pr.C.data(), pr.C.size() * 4);
    if (T)
        std::memcpy(T, pr.T.data(), pr.T.size() * 4);
    if (L)
        std::memcpy(L, pr.L.data(), pr.L.size() * 2);
    void* d = NiNewObj(pr.strips ? 0x50 : 0x58);
    if (!d)
        return nullptr;
    if (pr.strips)
    {
        // NiTriStripsData (0x00A75DC0, 0x50 bytes as 0x004BB62F allocates it; vertices .. tangent method, triangles,
        // strips, lengths, lists)
        uint16_t* lens = (uint16_t*)NiMalloc((unsigned)pr.lens.size() * 2 + 2);
        uint16_t* SL = (uint16_t*)NiMalloc((unsigned)pr.st.size() * 2 + 2);
        std::memcpy(lens, pr.lens.data(), pr.lens.size() * 2);
        std::memcpy(SL, pr.st.data(), pr.st.size() * 2);
        ((StripsDataCtor)0x00A75DC0)(d, nv, V, N, C, T, pr.sets, pr.tbFlags, (uint16_t)std::min(pr.tris, 65535u),
                                     (uint16_t)pr.lens.size(), lens, SL);
    }
    else
        ((TriShapeDataCtor)0x00A7B630)(d, nv, V, N, C, T, pr.sets, pr.tbFlags, nt, L);
    ((ReplaceDataFn)0x00A80680)(shape, d);
    return d;
}

inline void* WriteMesh(void* shape, const Xf& toRoot, const nvd::Mesh& m, uint16_t flags)
{
    const bool strips = IsKind(shape, "NiTriStrips");
    if (!strips && !IsKind(shape, "NiTriShape"))
        return nullptr;
    Prepared pr;
    if (!PrepareMesh(toRoot, m, flags, strips, pr))
        return nullptr;
    return WritePrepared(shape, pr);
}

// NiGeometry::ReplaceModelData (0x00A80680): a smart-pointer assignment (adds a reference to the new data, drops one from
// the old).
inline void SetData(void* shape, void* data) { ((ReplaceDataFn)0x00A80680)(shape, data); }

// ---- rays: TES's pick (0x00458420), as the lab harness and the ballistics mod cast them. filter: the collision filter
// (layer in the low 7 bits). Returns the share of the way to the hit (1: nothing) and the collidable hit.
inline float Ray(const float* from, const float* to, UInt32 filter = 6, void** coll = nullptr)
{
    void* tes = *(void**)0x011dea10;
    if (!tes)
        return 1.f;
    // the game moves these with aligned SSE loads and stores (movaps): 16-byte aligned or it faults (NVAC log, 13 Dec)
    Aligned<0xC0> pb;
    Aligned<32> ab;
    char* pick = (char*)pb.p();
    std::memset(pick, 0, 0xC0);
    float* a = (float*)ab.p();
    float* b = a + 4;
    a[0] = from[0], a[1] = from[1], a[2] = from[2], a[3] = 0;
    b[0] = to[0], b[1] = to[1], b[2] = to[2], b[3] = 0;
    ((void*(__thiscall*)(void*))0x004a3c20)(pick);
    *(UInt32*)(pick + 0x24) = filter;
    ((void(__thiscall*)(void*, const float*))0x004a3da0)(pick, a);
    ((void(__thiscall*)(void*, const float*))0x004a3eb0)(pick, b);
    ((void(__thiscall*)(void*, void*))0x00458420)(tes, pick);
    float f = *(float*)(pick + 0x40);
    if (coll)
        *coll = *(void**)(pick + 0x80);
    return (f >= 0.f && f < 1.f) ? f : 1.f;
}

// ---- projectiles (the ballistics mod's lab-checked offsets): base +0x20, pitch +0x24, yaw +0x2C, position +0x30,
// weapon +0xF8, shooter +0xFC; TESObjectWEAP::GetCurrentAmmo(actor) 0x00525980.
inline void* ProjWeapon(void* p) { return *(void**)((char*)p + 0xF8); }
inline void* ProjOwner(void* p) { return *(void**)((char*)p + 0xFC); }
typedef void*(__thiscall* AmmoFn)(void* weapon, void* actor);  // ret 4: one stack argument (lab 13 Dec: three crashed)
inline void* CurrentAmmo(void* weapon, void* actor) { return weapon && actor ? ((AmmoFn)0x00525980)(weapon, actor) : nullptr; }
inline void Direction(void* p, float* d)
{
    float pitch = *(float*)((char*)p + 0x24), yaw = *(float*)((char*)p + 0x2C);
    d[0] = std::sin(yaw) * std::cos(pitch);
    d[1] = std::cos(yaw) * std::cos(pitch);
    d[2] = -std::sin(pitch);
}
struct Point3
{
    float x, y, z;
};
typedef void*(__cdecl* CreateFn)(void* proj, void* owner, void* target, void* weapon, Point3 pos, float yaw, float pitch,
                                 void* node, void* aimTarget, bool aimed, bool special, float yawOff, float pitchOff, int extra);
const CreateFn CreateProjectile = (CreateFn)0x009BCA60;

// ---- the form map (TESForm::ms_pFormIDMap 0x011C54C0): every form, for the data tables
template <class F> void ForEachForm(F f)
{
    void* map = *(void**)0x011C54C0;
    if (!map)
        return;
    UInt32 buckets = *(UInt32*)((char*)map + 4);
    void** table = *(void***)((char*)map + 8);
    for (UInt32 b = 0; table && b < buckets; ++b)
        for (void* it = table[b]; it; it = *(void**)it)
            if (void* form = *(void**)((char*)it + 8))
                f(form);
}
inline const char* DefiningFile(void* form)
{
    void* file = *(void**)((char*)form + 0x10);
    return file ? (const char*)file + 0x20 : nullptr;
}

}  // namespace g
