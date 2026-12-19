// Falling pieces in the game (audit/FALLING.md 6): bodies built the way the explosion builds its debris (0x009AD670):
// a node, a bhkCollisionObject, a box shape, a bhkRigidBody from Havok's info, the node added to the cell's world.
// Included by game_damage.h (uses Obj, ModelOf, Log, C).
// Included inside namespace dmg (after Obj and the counters).

namespace hk {

using g::Aligned;

inline float ToHk(float units) { return ((float(__cdecl*)(float))0x004A3E90)(units); }  // game units -> Havok

inline void* NewNode()
{
    void* n = g::NiNewObj(0xAC);
    ((void*(__thiscall*)(void*, int))0x00A5ECB0)(n, 0);
    return n;
}
inline void SetPos(void* n, const float* p) { ((void(__thiscall*)(void*, float, float, float))0x004BC1F0)(n, p[0], p[1], p[2]); }
inline void Attach(void* parent, void* child)
{
    void** vt = *(void***)parent;
    ((void(__thiscall*)(void*, void*, int))vt[0xDC / 4])(parent, child, 1);  // NiNode::AttachChild
}
// NiNode::DetachChild (vtable +0xE4, 0x00A5E780): the removed child comes back in a smart pointer we drop.
inline void Detach(void* parent, void* child)
{
    void* out = nullptr;
    void** vt = *(void***)parent;
    ((void(__thiscall*)(void*, void*, void**))vt[0xE4 / 4])(parent, child, &out);
    if (out)
        g::DecRef(out);
}
inline void CollisionOut(void* node, bool recurse) { ((bool(__cdecl*)(void*, bool, bool))0x00C69EE0)(node, recurse, true); }

enum : int { kDynamic = 1, kFixed = 5 };       // Havok's motion types (hkpEntity::activate 0x00C9C1D0 skips type 5, fixed)
enum : UInt32 { kLayerStatic = 1, kLayerClutter = 4 };

// Q1: a falling piece shakes the view (core/rules.h CollapseShake) through the game's own camera shake, ShakeCamera
// 0x008D1960 (cdecl: strength, the point; "UpdateDistanceFade" in the decomp): it fades the strength by the camera's
// distance itself and sets 0x011DFED4 (strength) and 0x011DFED8 (time left, fCameraShakeTime 1.25 s); we set our own
// length after it. One shake at a time in the game: a stronger one still running (an explosion's) is left alone. NV
// Combat patches the calls at 0x009AD2F6 and 0x0094BCDC, not this function: our call is a plain one (tech/hooks.md).
inline void ShakeFor(const float* at, float kg)
{
    if (!L.collapseShake)
        return;
    ++C.shakesAsked;
    const float* p = g::Pos(g::Player());
    const float d = std::sqrt((at[0] - p[0]) * (at[0] - p[0]) + (at[1] - p[1]) * (at[1] - p[1]) +
                              (at[2] - p[2] - 110.f) * (at[2] - p[2] - 110.f));
    const nvd::Shake s = nvd::CollapseShake(kg, d);
    float& strength = *(float*)0x011DFED4;
    float& left = *(float*)0x011DFED8;
    if (s.felt <= 0 || (left > 0 && strength >= s.felt))
        return;
    float pt[3] = {at[0], at[1], at[2]};
    ((void(__cdecl*)(float, const float*))0x008D1960)(s.strength, pt);
    if (strength > 0)
    {
        left = s.seconds;
        ++C.shakes;
        C.lastShake = strength, C.lastShakeSecs = s.seconds;
        Log("shake: %.0f kg at %.1f m: strength %.2f for %.2f s", (double)kg, (double)(d / nvd::kUnitsPerM), (double)strength,
            (double)s.seconds);
    }
}

// A body on node: a box of half sizes h (world units), mass kg (0 for fixed), with its inertia.
inline void* MakeBody(void* node, const float* h, float kg, int motion, UInt32 layer, const float* spin = nullptr,
                      const float* vel = nullptr)
{
    void* co = g::NiNewObj(0x14);
    ((void*(__thiscall*)(void*, void*))0x0056D580)(co, node);
    Aligned<16> heb;
    float* he = (float*)heb.p();
    he[0] = ToHk(h[0]), he[1] = ToHk(h[1]), he[2] = ToHk(h[2]), he[3] = 0.f;
    void* shape = g::NiNewObj(0x14);
    ((void*(__thiscall*)(void*, const float*))0x0056E610)(shape, he);
    Aligned<0x200> ib;
    uint8_t* info = ib.p();
    std::memset(info, 0, 0x200);
    ((void*(__thiscall*)(void*))0x00C8F510)(info);
    if (motion != kFixed)
    {
        ((void(__thiscall*)(void*, float))0x00507610)(info, kg);  // mass (+0xB0)
        float in[3];
        nvd::BoxInertia(kg, he, in);
        float* rows = (float*)(info + 0x70);                     // Havok info +0x50: the inertia's three rows
        std::memset(rows, 0, 48);
        rows[0] = in[0], rows[5] = in[1], rows[10] = in[2];
        if (spin)  // angular velocity, rad/s (Havok info +0x40)
        {
            float* w = (float*)(info + 0x60);
            w[0] = spin[0], w[1] = spin[1], w[2] = spin[2], w[3] = 0;
        }
        if (vel)  // nv-visuals patch 14: linear velocity, game units/s (Havok info +0x30)
        {
            float* v = (float*)(info + 0x50);
            v[0] = ToHk(vel[0]), v[1] = ToHk(vel[1]), v[2] = ToHk(vel[2]), v[3] = 0;
        }
    }
    ((void(__thiscall*)(void*, float))0x005076C0)(info, 0.6f);  // friction (+0xC0)
    ((void(__thiscall*)(void*, float))0x006E4340)(info, 0.1f);  // restitution (+0xC4)
    ((void(__thiscall*)(void*, int))0x0056D360)(info, motion);  // motion type (+0xD4)
    ((void(__thiscall*)(void*, UInt32))0x0056F0F0)(info, layer);  // collision filter: layer, group 0
    ((void(__thiscall*)(void*, void*))0x0056F110)(info, shape);
    void* body = g::NiNewObj(0x1C);
    ((void*(__thiscall*)(void*, void*))0x0056D380)(body, info);
    ((void(__thiscall*)(void*, void*))0x00C6B980)(co, body);
    return body;
}

// Into the cell's Havok world, as the explosion does it: ready the tree, update it, add it (bhkWorld vtable +0xD0).
inline bool AddToWorld(void* ref, void* node)
{
    void* cell = g::Cell(ref);
    void* world = cell ? ((void*(__thiscall*)(void*))0x004543C0)(cell) : nullptr;
    if (!world)
        return false;
    ((bool(__cdecl*)(void*, int, int))0x00C69F50)(node, 1, 1);
    Aligned<0x40> ub;
    uint8_t* upd = ub.p();
    std::memset(upd, 0, 0x40);
    ((void*(__thiscall*)(void*, float, int, int))0x0043D410)(upd, 0.f, 0, 0);
    ((void(__thiscall*)(void*, void*))0x00A59C60)(node, upd);
    void** vt = *(void***)world;
    ((void(__thiscall*)(void*, void*, int, int, int, int))vt[0xD0 / 4])(world, node, 1, 1, 0, 1);
    if (*((uint8_t*)world + 0x16))  // as the explosion: the world's flag passed on to the new tree (vtable +0xD8)
        ((void(__thiscall*)(void*, void*, int))vt[0xD8 / 4])(world, node, 1);
    return true;
}

inline void* HavokOf(void* body) { return body ? *(void**)((char*)body + 0x08) : nullptr; }  // bhkRefObject's object
inline void Activate(void* body)
{
    if (void* e = HavokOf(body))
        ((void(__thiscall*)(void*))0x00C9C1D0)(e);  // hkpEntity::activate
}
// The body's turn as Havok's quaternion x, y, z, w (bhkRigidBody::GetRotation 0x00C8D130 copies it raw).
inline void BodyRot(void* body, float* q)
{
    Aligned<16> qb;
    float* p = (float*)qb.p();
    p[0] = p[1] = p[2] = 0, p[3] = 1;
    ((void*(__thiscall*)(void*, float*))0x00C8D130)(body, p);
    q[0] = p[0], q[1] = p[1], q[2] = p[2], q[3] = p[3];
}
// Its rotation matrix, rows (as g::Xf: out = r * v).
inline void QuatRows(const float* q, float* r)
{
    float x = q[0], y = q[1], z = q[2], w = q[3];
    r[0] = 1 - 2 * (y * y + z * z), r[1] = 2 * (x * y - z * w), r[2] = 2 * (x * z + y * w);
    r[3] = 2 * (x * y + z * w), r[4] = 1 - 2 * (x * x + z * z), r[5] = 2 * (y * z - x * w);
    r[6] = 2 * (x * z - y * w), r[7] = 2 * (y * z + x * w), r[8] = 1 - 2 * (x * x + y * y);
}
inline void Update(void* av)
{
    Aligned<0x40> ub;
    uint8_t* upd = ub.p();
    std::memset(upd, 0, 0x40);
    ((void*(__thiscall*)(void*, float, int, int))0x0043D410)(upd, 0.f, 0, 0);
    ((void(__thiscall*)(void*, void*))0x00A59C60)(av, upd);
}
// The body's place in Havok units (bhkRigidBody::GetPosition 0x00C8D0F0).
inline void BodyPos(void* body, float* out)
{
    Aligned<16> pb;
    float* p = (float*)pb.p();
    p[0] = p[1] = p[2] = p[3] = 0;
    ((void*(__thiscall*)(void*, float*))0x00C8D0F0)(body, p);
    out[0] = p[0], out[1] = p[1], out[2] = p[2];
}

// Drop every collision object in a tree we loaded ourselves (the visual copy of a piece carries the model's own).
inline void StripCollision(void* av, int depth = 0)
{
    if (!av || depth > 12)
        return;
    void** co = (void**)((char*)av + 0x1C);
    if (*co)
    {
        void* c = *co;
        *co = nullptr;
        *(void**)((char*)c + 0x08) = nullptr;  // its back pointer to the node (NiCollisionObject +0x08)
        g::DecRef(c);
    }
    if (g::IsKind(av, "NiNode"))
        g::ForChildren(av, [&](void* c) { StripCollision(c, depth + 1); });
}

}  // namespace hk

constexpr float kTipStart = 0.6f;  // rad/s
constexpr float kCratePush = 70.f;  // nv-visuals patch 14: units/s, a fallen-apart crate's walls outward

// A live piece: its node on the object's parent node (we hold a reference), for the cap and cleanup.
// Never under the object's own root: the first object of a model is the game's master and later ones are cloned from
// it, children and all (lab 13 Dec: a second barricade came out with the first one's falling piece in it).
struct LivePiece
{
    UInt32 id;
    void* parent;
    void* node;
    void* body;
    float kg;
    // nv-visuals patch 13: where it started (world) and frames since, to log where it came to rest (see SyncPieces)
    float at[3];
    int frames;
};
std::deque<LivePiece> g_live;

// The node our parts hang on while the object is loaded: its root's parent.
inline void* HangOn(UInt32 id)
{
    void* ref = g::Form(id);
    void* root = ref ? g::Node(ref) : nullptr;
    return root ? g::Parent(root) : nullptr;
}

// Out of the world and off its parent, while that parent is still the loaded object's (else the game freed the cell's
// 3D and our bodies with it: we only drop our reference).
inline void Unhang(UInt32 id, void* parent, void* node)
{
    if (parent && HangOn(id) == parent && g::Parent(node) == parent)
    {
        hk::CollisionOut(node, true);
        hk::Detach(parent, node);
    }
    g::DecRef(node);
}

inline void RemovePiece(const LivePiece& lp) { Unhang(lp.id, lp.parent, lp.node); }

inline void ClearPieces()
{
    for (const LivePiece& lp : g_live)
        RemovePiece(lp);
    g_live.clear();
}

// Our standing boxes off the object (a reset, a cell reset).
// nv-visuals patch 11 (18 Dec; the creator: "an invisible object right in front of me that's blocking my shots"):
// patch 6 hung the boxes under the object's root, but this still went through Unhang, whose check is for the root's
// parent (HangOn): never true here, so every rebuild only dropped our reference and the old boxes stayed in the Havok
// world, attached to the root. Each fall or cut after the first left another full set where the wood had been (the
// fallen top's squares too): rounds hitting them resolve to the panel, land "in an opening" and leave no hole; a cut
// top started inside them ("has trouble falling down"); a stump kept them ("can't jump over"). Now they come out of
// the world and off the root while that root is still the object's loaded one.
inline void DropStanding(Obj& o)
{
    if (!o.standing)
        return;
    void* ref = g::Form(o.id);
    void* root = ref ? g::Node(ref) : nullptr;
    if (root && root == o.standingParent && g::Parent(o.standing) == root)
    {
        hk::CollisionOut(o.standing, true);
        hk::Detach(root, o.standing);
    }
    g::DecRef(o.standing);
    o.standing = nullptr;
}

// patch 11: our standing holder as it looks in a tree: a node with no collision of its own whose children are all
// childless nodes with collision (one fixed box each). Under a root it is ours: the game's models hang their collision
// on the root or on geometry.
inline bool LooksLikeStanding(void* n)
{
    if (!n || !g::IsKind(n, "NiNode") || g::IsKind(n, "NiGeometry") || g::Collision(n))
        return false;
    int kids = 0, boxes = 0;
    g::ForChildren(n, [&](void* c) {
        ++kids;
        int sub = 0;
        if (g::IsKind(c, "NiNode"))
            g::ForChildren(c, [&](void*) { ++sub; });
        boxes += g::IsKind(c, "NiNode") && sub == 0 && g::Collision(c) != nullptr;
    });
    return kids > 0 && boxes == kids;
}

// One fallen piece as a body: the model loaded again, cut to the piece's squares, on a dynamic box.
// side: nv-visuals patch 13, a piece of a vehicle's sheet-metal side (its record, and only that side's triangles)
// pre: its meshes per shape, cut already (a vehicle side's piece, cut on a worker: SidePieceMeshes)
// topple: nv-visuals patch 14, a fallen-apart crate's face: it starts tipping outward
bool SpawnPiece(Obj& o, void* ref, void* root, const std::vector<int>& squares, int side = -1,
                const std::vector<nvd::Mesh>* pre = nullptr, bool topple = false)
{
    void* parent = g::Parent(root);
    if (side >= 0 && (!o.shell || side >= (int)o.sides.size()))
        return false;
    const nvd::Record& rec = side >= 0 ? o.sides[side] : o.rec;
    nvd::PieceShape ps = nvd::ShapeOf(rec, squares);
    if (ps.squares == 0 || !parent)
        return false;
    const double t0 = NowMs();  // nv-visuals patch 17: the piece's time on the game's thread, logged
    std::string path = "meshes\\" + o.model;
    void* vis = g::LoadNif(path.c_str());
    if (!vis)
        return false;
    hk::StripCollision(vis);
    // nv-visuals patch 13: a vehicle side's piece comes with its meshes (pre), cut on a worker
    if (side >= 0 && (!pre || pre->size() != o.pieces.size()))
    {
        g::DecRef(vis);
        return false;
    }
    // nv-visuals patch 17: a panel's piece may come cut too (pre, from the worker: PanelPieceMeshes)
    const bool panelPre = side < 0 && pre && pre->size() == o.pieces.size();
    nvd::Record only = side >= 0 || panelPre ? nvd::Record() : nvd::PieceOnly(rec, squares);
    std::vector<nvd::Outline> outlines = side >= 0 || panelPre ? std::vector<nvd::Outline>() : nvd::PanelOutlines(only, L.ragged);
    nvd::Grid grid = nvd::PanelGrid(only);
    size_t i = 0;
    float klo = 1e30f, khi = -1e30f;  // nv-visuals patch 13: the piece's own depth (a side's slab is deeper than its metal)
    g::ForGeometryXf(vis, g::Xf(), [&](void* shape, const g::Xf& toRoot) {
        if (i >= o.pieces.size())
            return;
        const Piece& p = o.pieces[i];
        nvd::Mesh m = side >= 0 || panelPre ? (*pre)[i] : nvd::CutPanel(p.orig, only.f, outlines, nvd::kCell, L.rims, nullptr, &grid, nullptr);
        ++i;
        if (m.idx.empty() && !p.orig.v.empty())
        {
            m.v.assign(3, p.orig.v[0]);
            m.idx = {0, 1, 2};
            m.hasN = p.orig.hasN, m.hasUV = p.orig.hasUV, m.hasC = p.orig.hasC, m.hasTB = p.orig.hasTB;
        }
        else if (side >= 0)
            for (const nvd::Vtx& x : m.v)
                klo = std::min(klo, x.p[rec.f.k]), khi = std::max(khi, x.p[rec.f.k]);
        g::WriteMesh(shape, toRoot, m, p.flags);
    });
    float outward = 0.f;  // nv-visuals patch 14: +1 / -1 along the side's thin axis, the way out of the object
    if (side >= 0 && khi >= klo)
    {
        // a vehicle side's piece: its box as deep as the metal it holds (at least 2 units), not the side's whole slab,
        // so it doesn't start deep inside the vehicle's own collision
        const int k = rec.f.k;
        const float slab = std::max(1.f, rec.f.Thick());
        ps.box.c[k] = 0.5f * (klo + khi);
        ps.box.h[k] = std::max(1.f, 0.5f * (khi - klo));
        // nv-visuals patch 14: a side's triangles can reach well inside (a crate's face took in 49 units: its frame).
        // The body is the skin: at most 6 units deep, from the outside face in, and short of the corners by that
        // depth, so a crate's five faces falling at once don't start inside each other (they flew 170 units apart).
        if (!std::isnan(rec.skinK) && o.shell && side < (int)o.shell->sh.sides.size())
        {
            outward = (o.shell->sh.sides[side].slot & 1) ? 1.f : -1.f;
            const float hk = std::min(ps.box.h[k], 3.f);
            ps.box.h[k] = hk;
            ps.box.c[k] = rec.skinK - outward * hk;
            // a crate's lid (a level face) clears the walls by 5 more units, so it drops in between them: resting on
            // their tops it pinned all five upright (the creator's crate, 18 Dec: frag, 5 faces, none moved in 4 s)
            const g::Xf rw0 = g::World(root);
            const bool level = std::fabs(rw0.r[6 + k]) > 0.7f;
            const float clear = 2.f * hk + 1.f + (topple && level ? 5.f : 0.f);
            for (int a : {rec.f.u, rec.f.v})
                ps.box.h[a] = std::max(0.5f, ps.box.h[a] - clear);
            // a wall's bottom starts 16 units up: crates sit sunk in sloping ground, and a box begun inside the
            // ground stays there (the creator's crate, 18 Dec: three of four walls held, ground 8350 to 8362)
            // a face lying on the ground (a crate on its side): its box starts 20 units up, inside the crate, not
            // in the ground (18 Dec: a crate on its side shot a face 2,800 units away)
            if (topple && level && rw0.r[6 + k] * outward < -0.7f)
                ps.box.c[k] -= outward * 20.f;
            if (topple && !level)
                for (int a : {rec.f.u, rec.f.v})
                    if (std::fabs(rw0.r[6 + a]) > 0.7f && ps.box.h[a] > 16.f)
                    {
                        const float up = rw0.r[6 + a] > 0 ? 1.f : -1.f;  // the way up along a, in the root's frame
                        ps.box.h[a] -= 8.f, ps.box.c[a] += 8.f * up;
                    }
        }
        // its weight from the depth it now has, not the slab's
        ps.kg = std::max(nvd::kPieceMinKg, ps.kg * std::min(1.f, 2.f * ps.box.h[k] / slab));
    }
    // the body's node: the root's own place on the same parent, moved to the piece's centre; the visual under it,
    // moved back by that centre
    void* node = hk::NewNode();
    g::Xf at;
    at.t[0] = ps.box.c[0], at.t[1] = ps.box.c[1], at.t[2] = ps.box.c[2];
    g::SetLocal(node, g::Local(root).After(at));
    float back[3] = {-ps.box.c[0], -ps.box.c[1], -ps.box.c[2]};
    hk::SetPos(vis, back);
    hk::Attach(node, vis);
    g::DecRef(vis);  // LoadNif's reference: the node holds it now
    g::Xf rw = g::World(root);
    float h[3] = {ps.box.h[0] * rw.s, ps.box.h[1] * rw.s, ps.box.h[2] * rw.s};
    // a slow start of a tip about the panel's level axis, either way: a cut top balanced on its edge on flat ground
    // can stand there; real ones never land that true
    int k = rec.f.k;
    float n[3] = {rw.r[k], rw.r[3 + k], rw.r[6 + k]};
    float ax[3] = {-n[1], n[0], 0.f};  // world up x the panel's normal
    float len = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1]);
    float spin[3] = {0, 0, 0};
    if (len > 0.3f)
    {
        float sgn = ((rec.seed + (UInt32)C.pieces) & 1) ? 1.f : -1.f;
        float rate = kTipStart;
        if (topple && outward != 0.f)
            sgn = outward, rate = 4.f * kTipStart;  // patch 14: world up x the outward normal: its top goes outward
        spin[0] = ax[0] / len * rate * sgn, spin[1] = ax[1] / len * rate * sgn;
    }
    // patch 14: a fallen-apart crate's wall is pushed off outward (about 1 m/s), as its nails let go
    float vel[3] = {0, 0, 0};
    const bool push = topple && outward != 0.f && len > 0.3f;
    if (push)
        for (int a = 0; a < 3; ++a)
            vel[a] = n[a] * outward * kCratePush;
    void* body = hk::MakeBody(node, h, ps.kg, hk::kDynamic, hk::kLayerClutter, spin, push ? vel : nullptr);
    g::IncRef(node);
    hk::Attach(parent, node);
    // render state for a tree we loaded ourselves, as EnsureLightingProperty 0x004B6F90 does it after attaching:
    // NiAVObject::UpdateProperties 0x00A5A040, then BSShaderManager::UpdateObjectTypeRecurse 0x00B57E30 (lab 13 Dec:
    // without them the piece's body fell and rested but nothing was drawn)
    ((void(__thiscall*)(void*))0x00A5A040)(node);
    ((void(__cdecl*)(void*, bool, bool))0x00B57E30)(node, false, false);
    if (!hk::AddToWorld(ref, node))
    {
        hk::Detach(parent, node);
        g::DecRef(node);
        return false;
    }
    hk::Activate(body);
    // patch 14: the tip set again on the body in the world (bhkRigidBody::SetAngularVelocity 0x00561630, as the
    // game's own restore 0x00563380 does it): set only in Havok's info, a crate's walls stood (18 Dec)
    if (push)
        ((void(__thiscall*)(void*, const float*))0x00561630)(body, spin);
    {
        // which way the quaternion turns (logged once per piece: the sync below relies on it)
        float q[4], qr[9];
        hk::BodyRot(body, q);
        hk::QuatRows(q, qr);
        float d1 = 0, d2 = 0;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                d1 = std::max(d1, std::fabs(qr[a * 3 + b] - rw.r[a * 3 + b])), d2 = std::max(d2, std::fabs(qr[b * 3 + a] - rw.r[a * 3 + b]));
        C.rotCheck = std::max(C.rotCheck, d1);
        Log("piece rotation check: as is %.4f, transposed %.4f", d1, d2);
    }
    while ((int)g_live.size() >= nvd::kMaxPieces)
    {
        RemovePiece(g_live.front());
        g_live.pop_front();
        ++C.piecesCapped;
    }
    {
        float w0[3], perHk = 1.f / hk::ToHk(1.f);
        hk::BodyPos(body, w0);
        g_live.push_back({o.id, parent, node, body, ps.kg, {w0[0] * perHk, w0[1] * perHk, w0[2] * perHk}, 0});
    }
    ++C.pieces;
    hk::ShakeFor(g::World(node).t, ps.kg);
    Log("piece %08X: %d squares, %.1f kg, box %.0f x %.0f x %.0f; %.1f ms on the game's thread%s", o.id, ps.squares, ps.kg,
        h[0] * 2, h[1] * 2, h[2] * 2, NowMs() - t0, side >= 0 || panelPre ? " (cut on the worker)" : "");
    return true;
}

// The part left standing gets collision of its own: the model's collision out, then one fixed box per rectangle of
// solid squares, on one node at the root's place on the same parent, rebuilt each time.
void StandingCollision(Obj& o, void* ref, void* root)
{
    if (o.collisionOut != root)
    {
        hk::CollisionOut(root, true);
        o.collisionOut = root;
    }
    DropStanding(o);
    void* parent = g::Parent(root);
    std::vector<nvd::PieceBox> boxes = nvd::StandingBoxes(o.rec);
    if (boxes.empty() || !parent)
        return;
    // nv-visuals patch 6: the boxes hang under the object's own root (identity), not beside it on the cell's node.
    // Beside it, a round that hit a box resolved to no reference (the game climbs parents to the ref's root), so after
    // the first fallen piece no round ever hit the panel again (the creator, 18 Dec: 581 hits, then none).
    void* holder = hk::NewNode();
    g::SetLocal(holder, g::Xf());
    float s = g::World(root).s;
    for (const nvd::PieceBox& b : boxes)
    {
        void* n = hk::NewNode();
        hk::SetPos(n, b.c);
        float h[3] = {b.h[0] * s, b.h[1] * s, b.h[2] * s};
        hk::MakeBody(n, h, 0.f, hk::kFixed, hk::kLayerStatic);
        hk::Attach(holder, n);
    }
    g::IncRef(holder);
    hk::Attach(root, holder);
    hk::AddToWorld(ref, holder);
    o.standing = holder;
    o.standingParent = root;
    C.standingBoxes += (UInt32)boxes.size();
}

// nv-visuals patch 17: a holed vehicle's collision: the model's out, then fixed boxes over each side's standing metal
// and a slab on each face of its box with no side (nvd::VehicleBoxes), on one node under the root, rebuilt each time
// (as StandingCollision).
void VehicleCollision(Obj& o, void* ref, void* root)
{
    if (o.collisionOut != root)
    {
        hk::CollisionOut(root, true);
        o.collisionOut = root;
    }
    DropStanding(o);
    // a floor that is a side brings its own boxes (with its holes); otherwise a slab at its height, or at the bottom
    const bool floorSide = o.shell && o.shell->sh.floor >= 0;
    std::vector<nvd::PieceBox> boxes = nvd::VehicleBoxes(o.sides, o.rec.f.lo, o.rec.f.hi,
                                                         floorSide || !o.floorKnown ? std::numeric_limits<float>::quiet_NaN() : o.floorZ);
    if (boxes.empty() || !g::Parent(root))
        return;
    void* holder = hk::NewNode();
    g::SetLocal(holder, g::Xf());
    float s = g::World(root).s;
    for (const nvd::PieceBox& b : boxes)
    {
        void* n = hk::NewNode();
        hk::SetPos(n, b.c);
        float h[3] = {std::max(0.5f, b.h[0]) * s, std::max(0.5f, b.h[1]) * s, std::max(0.5f, b.h[2]) * s};
        hk::MakeBody(n, h, 0.f, hk::kFixed, hk::kLayerStatic);
        hk::Attach(holder, n);
    }
    g::IncRef(holder);
    hk::Attach(root, holder);
    hk::AddToWorld(ref, holder);
    o.standing = holder;
    o.standingParent = root;
    C.standingBoxes += (UInt32)boxes.size();
    static UInt32 s_logged = 0;
    if (s_logged++ < 50)
        Log("vehicle %08X: collision is %u boxes", o.id, (unsigned)boxes.size());
}

// Each frame: the pieces' nodes follow their bodies. Hung on the cell's node, nothing else updates them (lab 13 Dec:
// the body fell 19 units in Havok while its node stayed where it was made).
void SyncPieces()
{
    if (g_live.empty())
        return;
    float perHk = 1.f / hk::ToHk(1.f);  // game units per Havok unit
    for (LivePiece& lp : g_live)
    {
        if (HangOn(lp.id) != lp.parent || g::Parent(lp.node) != lp.parent || !hk::HavokOf(lp.body))
            continue;
        float p[3], q[4];
        hk::BodyPos(lp.body, p);
        if (++lp.frames == 240)  // about 4 s: where it went (a vehicle side's piece must fall clear of the vehicle)
            Log("piece %08X (%.1f kg) after 4 s: at %.0f %.0f %.0f, moved %+.0f %+.0f %+.0f", lp.id, lp.kg, p[0] * perHk,
                p[1] * perHk, p[2] * perHk, p[0] * perHk - lp.at[0], p[1] * perHk - lp.at[1], p[2] * perHk - lp.at[2]);
        hk::BodyRot(lp.body, q);
        g::Xf w;
        hk::QuatRows(q, w.r);
        w.t[0] = p[0] * perHk, w.t[1] = p[1] * perHk, w.t[2] = p[2] * perHk;
        w.s = g::Local(lp.node).s * g::World(lp.parent).s;  // keep the node's scale
        g::Xf pw = g::World(lp.parent);
        g::Xf l;
        float d[3] = {w.t[0] - pw.t[0], w.t[1] - pw.t[1], w.t[2] - pw.t[2]};
        for (int a = 0; a < 3; ++a)
        {
            l.t[a] = (pw.r[0 * 3 + a] * d[0] + pw.r[1 * 3 + a] * d[1] + pw.r[2 * 3 + a] * d[2]) / pw.s;
            for (int b = 0; b < 3; ++b)
                l.r[a * 3 + b] = pw.r[0 * 3 + a] * w.r[0 * 3 + b] + pw.r[1 * 3 + a] * w.r[1 * 3 + b] + pw.r[2 * 3 + a] * w.r[2 * 3 + b];
        }
        l.s = w.s / pw.s;
        g::SetLocal(lp.node, l);
        hk::Update(lp.node);
    }
}

// Blasts push fallen pieces (the creator, 13 Dec: one shove away from the blast, stronger the closer). The game's own
// blast push barely moves them (lab: a frag 5 cm, a missile 2 cm); rounds already do (3 AMR rounds: 288 cm), so only
// blasts are ours. Called once per explosion, right after it gathers the bodies near it (0x009AFEF0).
constexpr float kBlastPush = 1200.f;     // kg m/s per kg TNT at 1 m: a frag at 1 m gives a 100 kg piece 3 m/s
constexpr float kBlastMaxSpeed = 15.f;   // m/s at most, however close
UInt32 g_blastPushes = 0;
struct PushSeen { UInt32 gathers, unknown, unhung, outOfReach; float lastM; } g_push = {};
void PushPieces(void* explosion)
{
    ++g_push.gathers;
    if (!L.blastPush || g_live.empty() || !explosion)
        return;
    auto it = g_expl.find(g::Base(explosion));
    if (it == g_expl.end())
    {
        ++g_push.unknown;
        return;  // not a high explosive we know
    }
    float kg = it->second;
    const float* at = g::Pos(explosion);
    float reachM = 4.f * std::cbrt(kg);  // a frag 2.5 m, a missile 4.6 m
    float perHk = 1.f / hk::ToHk(1.f);
    for (const LivePiece& lp : g_live)
    {
        if (HangOn(lp.id) != lp.parent || !hk::HavokOf(lp.body))
        {
            ++g_push.unhung;
            continue;
        }
        float p[3];
        hk::BodyPos(lp.body, p);
        float d[3] = {p[0] * perHk - at[0], p[1] * perHk - at[1], p[2] * perHk - at[2]};
        float rM = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * nvd::kMetresPerUnit;
        g_push.lastM = rM;
        if (rM > reachM)
        {
            ++g_push.outOfReach;
            continue;
        }
        float j = std::min(kBlastPush * kg / std::max(0.25f, rM * rM), kBlastMaxSpeed * lp.kg);  // kg m/s
        // away from the blast, tipped up a little (as the game's fExplosionForceClutterUpBias)
        float len = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        float dir[3] = {d[0] / len, d[1] / len, d[2] / len + 0.5f};
        float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        float imp[3] = {dir[0] / dl * j / nvd::kMetresPerUnit, dir[1] / dl * j / nvd::kMetresPerUnit, dir[2] / dl * j / nvd::kMetresPerUnit};
        hk::Activate(lp.body);
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp.body, imp);  // the game's linear push (game units in)
        ++g_blastPushes;
        if (L.logHits)
            Log("blast push %08X: %.1f m, %.0f kg m/s on %.0f kg", lp.id, rM, j, lp.kg);
    }
}
