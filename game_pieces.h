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
enum : UInt32 { kLayerStatic = 1, kLayerClutter = 4, kLayerMesh = 26 };  // 26: small see-through things, the fences' own: rounds pass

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
// Q24: steady: a long thin board's body (the creator, 21 Dec: fallen deck planks bounced and sank into the ground):
// Havok's moving quality (continuous against the fixed world), angular damping and a cap on its spin. The offsets are
// Havok's hkpRigidBodyCinfo (at +0x20 of the game's info, defaults in 0x00CF5EA0): angular damping +0x98, max angular
// velocity +0xAC, quality +0xB7 (3 moving).
constexpr float kSteadyDamping = 0.3f, kSteadyMaxSpin = 12.f;  // rad/s
inline void* MakeBody(void* node, const float* h, float kg, int motion, UInt32 layer, const float* spin = nullptr,
                      const float* vel = nullptr, bool steady = false, UInt32 material = 0)
{
    void* co = g::NiNewObj(0x14);
    ((void*(__thiscall*)(void*, void*))0x0056D580)(co, node);
    Aligned<16> heb;
    float* he = (float*)heb.p();
    he[0] = ToHk(h[0]), he[1] = ToHk(h[1]), he[2] = ToHk(h[2]), he[3] = 0.f;
    void* shape = g::NiNewObj(0x14);
    ((void*(__thiscall*)(void*, const float*))0x0056E610)(shape, he);
    // Q34: its Havok material (bhkShape +0x10; the constructor 0x0056E6F0 leaves 0, stone): a swing's or a round's dust
    // comes from it (0x006205A0), and our wood and sheets gave concrete dust
    *(UInt32*)((char*)shape + 0x10) = material;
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
    if (steady && motion != kFixed)
    {
        *(float*)(info + 0xB8) = L.boardDamping;
        *(float*)(info + 0xCC) = kSteadyMaxSpin;
        if (L.boardQuality >= 0)
            info[0xD7] = (uint8_t)L.boardQuality;
    }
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
// Q34: a body's top speed, m/s. Havok keeps it as one byte (+0x19C of the rigid body: 0x00CA8F50 writes it out through the
// table of 256 speeds at 0x010C7948), 200 of its units (20 m/s) as made.
constexpr float kBodySpeed = 20.f;
inline void TopSpeed(void* body, float mps)
{
    uint8_t* e = (uint8_t*)HavokOf(body);
    if (!e)
        return;
    const float want = ToHk(mps / nvd::kMetresPerUnit) * 1.001f;
    const float* speeds = (const float*)0x010C7948;
    int at = 0;
    for (int i = 1; i < 256; ++i)
        if (speeds[i] <= want && speeds[i] > speeds[at])
            at = i;
    e[0x19C] = (uint8_t)at;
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

using g::StripCollision;

}  // namespace hk

constexpr float kTipStart = 0.6f, kTipMost = 2.f;  // rad/s
constexpr float kGravity = 686.f;                  // units/s2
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
    // Q24: a board model's fallen piece: its wood or metal (board, record, health), the model under its node (object
    // space), its box's half sizes (object units), its record changed since its mesh was cut, the speed it breaks with
    std::shared_ptr<nvd::Loose> loose = nullptr;
    void* vis = nullptr;
    float h[3] = {0, 0, 0};
    bool dirty = false;
    float blowV = 0;  // m/s
    bool grouped = false;  // Q30: still in its RV's system group (passes through the RV and its other pieces)
    double shovedAt = -1e9;
    float fling[3] = {0, 0, 0};  // Q31: m/s a big creature's claws threw it at, and when (its halves go the same way)
    double flungAt = -1e9;
    float was[7] = {0, 0, 0, 0, 0, 0, 0};  // 22 Dec: its body's place and turn when its node was last put there (SyncPieces),
    void* wasOn = nullptr;                 // and the node's parent then
    UInt32 serial = 0;     // 22 Dec: its own number: a job on a worker finds it by this
    bool cutting = false;  // a job of its is out (game_loose.h)
    int gentle = 0;   // Q34: frames left of its slow start (FreePieces)
    float bodyH = 0;  // Q30: its body's half thickness (local units): lp.h[2] is what rounds find, folds and all
};
std::deque<LivePiece> g_live;

// The node our parts hang on while the object is loaded: its root's parent.
inline void* HangOn(UInt32 id)
{
    void* ref = g::Ref(id);
    void* root = ref ? g::Node(ref) : nullptr;
    return root ? g::Parent(root) : nullptr;
}

// Out of the world and off whatever it hangs on now. The node's own parent says that (a branch that goes clears it, and so
// does DetachChild 0x00A5E780; we hold a reference on the node, so it can be read).
// Q33 (the creator, eighth play: "metal pieces that are kind of stuck in the air"): until 22 Dec this asked whether the object
// still hung where the piece did. The game moves objects between a cell's branches; a piece removed (the cap, a break)
// after its object had moved and before SyncPieces took it along only lost our reference: it stayed drawn where it was,
// its body went on unseen, and its fade node went on naming the object.
// 22 Dec (lab_placed.py bravo: a fault at every area change with a wall's pieces lying about, also in the build played that day):
// its body leaves the world whether it hangs on anything or not. A cell that unloads can clear the parent before the
// object's 3D goes (OnUnload3D); then the body stayed in the world, its node naming an object about to be deleted.
inline void Unhang(void* node)
{
    hk::CollisionOut(node, true);
    if (void* parent = g::Parent(node))
        hk::Detach(parent, node);
    g::DecRef(node);
}

inline void RemovePiece(const LivePiece& lp) { Unhang(lp.node); }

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
    void* ref = g::Ref(o.id);
    void* root = ref ? g::Node(ref) : nullptr;
    if (root && root == o.standingParent && g::Parent(o.standing) == root)
    {
        hk::CollisionOut(o.standing, true);
        hk::Detach(root, o.standing);
    }
    g::DecRef(o.standing);
    o.standing = nullptr;
    o.standBodies.clear();
}

// The object's standing collision made what `want` says: fixed boxes on one node under its root. 22 Dec: only what
// changed. Until then every change took all of them out of the Havok world and made them anew: an RV has 50 to 100, for
// one panel knocked off, and everything resting on the others lost its contacts with them.
inline g::Xf At(const float* c)
{
    g::Xf x;
    x.t[0] = c[0], x.t[1] = c[1], x.t[2] = c[2];
    return x;
}
inline void SetStanding(Obj& o, void* ref, void* root, std::vector<Obj::StandBody>& want)
{
    using Body = Obj::StandBody;
    if (want.empty())
    {
        DropStanding(o);
        return;
    }
    if (o.standing && (o.standingParent != root || g::Parent(o.standing) != root || o.standBodies.empty()))
        DropStanding(o);
    const bool fresh = !o.standing;
    if (fresh)
    {
        o.standing = hk::NewNode();
        g::SetLocal(o.standing, g::Xf());
        g::IncRef(o.standing);
        o.standingParent = root;
    }
    auto same = [](const Body& a, const Body& b) {
        return a.filter == b.filter && a.mat == b.mat && !std::memcmp(a.h, b.h, sizeof a.h) && !std::memcmp(&a.at, &b.at, sizeof a.at);
    };
    // both lists come in the same order (boards, then frames, then the chassis): look on from the last match, then all over
    std::vector<uint8_t> kept(o.standBodies.size(), 0);
    size_t from = 0;
    for (Body& w : want)
    {
        w.node = nullptr;
        const size_t n = o.standBodies.size();
        for (size_t k = 0; k < n && !w.node; ++k)
        {
            const size_t i = from + k < n ? from + k : from + k - n;
            if (!kept[i] && same(o.standBodies[i], w))
                w.node = o.standBodies[i].node, kept[i] = 1, from = i + 1;
        }
    }
    for (size_t i = 0; i < kept.size(); ++i)
        if (!kept[i])
        {
            hk::CollisionOut(o.standBodies[i].node, true);
            hk::Detach(o.standing, o.standBodies[i].node);
        }
    std::vector<void*> added;
    for (Body& w : want)
        if (!w.node)
        {
            w.node = hk::NewNode();
            g::SetLocal(w.node, w.at);
            hk::MakeBody(w.node, w.h, 0.f, hk::kFixed, w.filter, nullptr, nullptr, false, w.mat);
            hk::Attach(o.standing, w.node);
            added.push_back(w.node);
        }
    if (fresh)
    {
        hk::Attach(root, o.standing);
        hk::AddToWorld(ref, o.standing);
    }
    else
        for (void* n : added)
            hk::AddToWorld(ref, n);
    C.standingBoxes += (UInt32)added.size();
    C.standingKept += (UInt32)(want.size() - added.size());
    o.standBodies = std::move(want);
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

// At the cap the piece farthest from the player leaves the world (before 21 Dec: the oldest, which near a fight is often
// one the player is looking at; the creator: "you shoot them and they disappear").
inline void EvictFarthest()
{
    if (g_live.empty())
        return;
    const float* me = g::Pos(g::Player());
    auto pick = g_live.begin();
    float best = -1.f;
    for (auto it = g_live.begin(); it != g_live.end(); ++it)
    {
        const g::Xf w = g::World(it->node);
        const float d = (w.t[0] - me[0]) * (w.t[0] - me[0]) + (w.t[1] - me[1]) * (w.t[1] - me[1]) + (w.t[2] - me[2]) * (w.t[2] - me[2]);
        if (d > best)
            best = d, pick = it;
    }
    RemovePiece(*pick);
    g_live.erase(pick);
    ++C.piecesCapped;
}

// A new piece's box drawn in from what it would begin inside of: the ground its foot stands in, the next fence's post, a wall
// it was built against. Havok throws a body begun inside a fixed one out the short way, often up (Goodsprings' fences: 45 to
// 190 units, some stayed up there on their neighbour). The ground from the terrain itself; the rest by rays from the box's
// middle to its sides, along the axes it is long on. Each side ends 1 unit short of what stands in it. rw: the object's root
// in the world. False: all of it is under the ground.
inline bool ClearBox(nvd::PieceBox& b, const g::Xf& rw, void* ref, float& drawnIn)
{
    drawnIn = 0;
    void* cell = g::Cell(ref);
    for (int a : {2, 0, 1})
    {
        if (b.h[a] < 4.f)
            continue;
        const int p = (a + 1) % 3, q = (a + 2) % 3;
        float lo = -b.h[a], hi = b.h[a];  // what is left of it along the axis, from its middle
        const float rise = rw.r[6 + a] * rw.s;  // world height a unit of the axis
        if (std::fabs(rw.r[6 + a]) > 0.7f)
            for (int k = 0; k < 15; ++k)
            {
                float at[3] = {b.c[0], b.c[1], b.c[2]}, w[3], land;
                const bool longP = b.h[p] >= b.h[q];
                at[p] += (longP ? 0.5f * (float)(k % 5 - 2) : (float)(k / 5 - 1)) * b.h[p];
                at[q] += (longP ? (float)(k / 5 - 1) : 0.5f * (float)(k % 5 - 2)) * b.h[q];
                rw.Apply(at, w);
                if (!g::LandZ(cell, w[0], w[1], w[2], land) || land < w[2] - 2000.f)
                    continue;
                const float e = (land - w[2]) / rise;  // where the ground is along the axis
                if (rise > 0)
                    lo = std::max(lo, e + 1.f);
                else
                    hi = std::min(hi, e - 1.f);
            }
        if (hi - lo < 2.f)
            return false;
        const float mid = 0.5f * (lo + hi);
        float in[2] = {mid - lo, hi - mid};
        for (int side = 0; side < 2; ++side)
            for (int k = 0; k < 9; ++k)
            {
                float from[3] = {b.c[0], b.c[1], b.c[2]}, to[3], fw[3], tw[3];
                from[a] += mid;
                from[p] += 0.8f * (float)(k % 3 - 1) * b.h[p], from[q] += 0.8f * (float)(k / 3 - 1) * b.h[q];
                std::copy(from, from + 3, to);
                const float all = in[side];
                to[a] += (side ? 1.f : -1.f) * 0.5f * (hi - lo);
                rw.Apply(from, fw), rw.Apply(to, tw);
                void* coll = nullptr;
                const float f = g::Ray(fw, tw, 6, &coll);
                if (f >= 1.f)
                    continue;
                void* r = coll ? ((void*(__cdecl*)(void*))0x0062B4E0)(coll) : nullptr;
                if (r == ref || (r && (g::Type(r) == g::kCharacter || g::Type(r) == g::kCreature)))
                    continue;
                in[side] = std::min(all, std::max(0.05f * (hi - lo), f * 0.5f * (hi - lo) - 1.f));
            }
        drawnIn = std::max(drawnIn, 2.f * b.h[a] - in[0] - in[1]);
        b.c[a] += mid + 0.5f * (in[1] - in[0]), b.h[a] = std::max(0.5f, 0.5f * (in[0] + in[1]));
    }
    return true;
}

// One fallen piece as a body: the model loaded again, cut to the piece's squares, on a dynamic box.
// side: nv-visuals patch 13, a piece of a vehicle's sheet-metal side (its record, and only that side's triangles)
// pre: its meshes per shape, cut already (a vehicle side's piece, cut on a worker: SidePieceMeshes)
// topple: nv-visuals patch 14, a fallen-apart crate's face: it starts tipping outward
bool SpawnPiece(Obj& o, void* ref, void* root, const std::vector<int>& squares, int side = -1,
                const std::vector<nvd::Mesh>* pre = nullptr, bool topple = false)
{
    NVD_PERF("piece 1.0");
    void* parent = g::Parent(root);
    if (side >= 0 && (!o.shell || side >= (int)o.sides.size()))
        return false;
    const nvd::Record& rec = side >= 0 ? o.sides[side] : o.rec;
    nvd::PieceShape ps = nvd::ShapeOf(rec, squares);
    if (ps.squares == 0 || !parent)
        return false;
    const double t0 = NowMs();  // nv-visuals patch 17: the piece's time on the game's thread, logged
    void* vis = CloneModel(ModelOf(o.model));
    if (!vis)
        return false;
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
    float drawnIn = 0.f;
    if (!ClearBox(ps.box, g::World(root), ref, drawnIn))
    {
        g::DecRef(vis);
        Log("piece %08X: %d squares, all under the ground: left out", o.id, ps.squares);
        return true;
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
    float spin[3] = {0, 0, 0}, lean = 0;
    if (len > 0.3f)
    {
        float sgn = ((rec.seed + (UInt32)C.pieces) & 1) ? 1.f : -1.f;
        float rate = kTipStart;
        if (topple && outward != 0.f)
            sgn = outward, rate = 4.f * kTipStart;  // patch 14: world up x the outward normal: its top goes outward
        else
        {
            // enough to go over its foot's edge, its middle with it: a flat top set down on level ground stood there, cut
            // through and upright (Goodsprings' fences), as wide a foot as a fence post's needs three times kTipStart
            float tall = 0;
            for (int a : {rec.f.u, rec.f.v})
                tall += std::fabs(rw.r[6 + a]) * h[a];
            const float foot = h[k], reach = std::sqrt(tall * tall + foot * foot);
            if (tall > foot)
            {
                rate = std::min(kTipMost, std::max(kTipStart, 1.5f * std::sqrt(1.5f * kGravity * (reach - tall)) / reach));
                lean = rate * tall * sgn;
            }
        }
        spin[0] = ax[0] / len * rate * sgn, spin[1] = ax[1] / len * rate * sgn;
    }
    // patch 14: a fallen-apart crate's wall is pushed off outward (about 1 m/s), as its nails let go
    float vel[3] = {0, 0, 0};
    const bool push = topple && outward != 0.f && len > 0.3f;
    if (push)
        for (int a = 0; a < 3; ++a)
            vel[a] = n[a] * outward * kCratePush;
    void* body = hk::MakeBody(node, h, ps.kg, hk::kDynamic, hk::kLayerClutter, spin, push ? vel : nullptr, false, HavokOf(rec.mat));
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
    if (push || lean != 0.f)
        ((void(__thiscall*)(void*, const float*))0x00561630)(body, spin);
    if (lean != 0.f)
    {
        const float imp[3] = {n[0] * lean * ps.kg, n[1] * lean * ps.kg, 0.f};  // (as PushPieces)
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(body, imp);
    }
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
    while ((int)g_live.size() >= MaxPieces())
        EvictFarthest();
    {
        float w0[3], perHk = 1.f / hk::ToHk(1.f);
        hk::BodyPos(body, w0);
        g_live.push_back({o.id, parent, node, body, ps.kg, {w0[0] * perHk, w0[1] * perHk, w0[2] * perHk}, 0});
    }
    ++C.pieces;
    hk::ShakeFor(g::World(node).t, ps.kg);
    Log("piece %08X: %d squares, %.1f kg, box %.0f x %.0f x %.0f (drawn in %.0f); %.1f ms on the game's thread%s", o.id, ps.squares, ps.kg,
        h[0] * 2, h[1] * 2, h[2] * 2, drawnIn, NowMs() - t0, side >= 0 || panelPre ? " (cut on the worker)" : "");
    return true;
}

// The part left standing gets collision of its own: the model's collision out, then one fixed box per rectangle of
// solid squares, on one node at the root's place on the same parent, rebuilt each time.
void StandingCollision(Obj& o, void* ref, void* root)
{
    NVD_PERF("collision");
    if (o.collisionOut != root)
    {
        hk::CollisionOut(root, true);
        o.collisionOut = root;
    }
    std::vector<nvd::PieceBox> boxes;
    if (o.chain && !o.sides.empty())  // Q36: a chain-link corner's two faces
        for (const nvd::Record& r : o.sides)
        {
            const std::vector<nvd::PieceBox> b = nvd::StandingBoxes(r);
            boxes.insert(boxes.end(), b.begin(), b.end());
        }
    else
        boxes = nvd::StandingBoxes(o.rec);
    // nv-visuals patch 6: the boxes hang under the object's own root (identity), not beside it on the cell's node.
    // Beside it, a round that hit a box resolved to no reference (the game climbs parents to the ref's root), so after
    // the first fallen piece no round ever hit the panel again (the creator, 18 Dec: 581 hits, then none).
    const float s = g::World(root).s;
    std::vector<Obj::StandBody> want;
    if (g::Parent(root))
        for (const nvd::PieceBox& b : boxes)
            want.push_back({At(b.c), {b.h[0] * s, b.h[1] * s, b.h[2] * s}, o.chain ? hk::kLayerMesh : hk::kLayerStatic, HavokOf(o.rec.mat), nullptr});
    SetStanding(o, ref, root, want);
}

// nv-visuals patch 17: a holed vehicle's collision: the model's out, then fixed boxes over each side's standing metal
// and a slab on each face of its box with no side (nvd::VehicleBoxes), on one node under the root, rebuilt each time
// (as StandingCollision).
void VehicleCollision(Obj& o, void* ref, void* root)
{
    NVD_PERF("collision");
    if (o.collisionOut != root)
    {
        hk::CollisionOut(root, true);
        o.collisionOut = root;
    }
    // a floor that is a side brings its own boxes (with its holes); otherwise a slab at its height, or at the bottom
    const bool floorSide = o.shell && o.shell->sh.floor >= 0;
    std::vector<nvd::PieceBox> boxes = nvd::VehicleBoxes(o.sides, o.rec.f.lo, o.rec.f.hi,
                                                         floorSide || !o.floorKnown ? std::numeric_limits<float>::quiet_NaN() : o.floorZ);
    const float s = g::World(root).s;
    std::vector<Obj::StandBody> want;
    if (g::Parent(root))
        for (const nvd::PieceBox& b : boxes)
            want.push_back({At(b.c), {std::max(0.5f, b.h[0]) * s, std::max(0.5f, b.h[1]) * s, std::max(0.5f, b.h[2]) * s}, hk::kLayerStatic, kSheetHavok, nullptr});
    SetStanding(o, ref, root, want);
    static UInt32 s_logged = 0;
    if (s_logged++ < 50)
        Log("vehicle %08X: collision is %u boxes", o.id, (unsigned)boxes.size());
}

// Each frame: the pieces' nodes follow their bodies. Hung on the cell's node, nothing else updates them (lab 13 Dec:
// the body fell 19 units in Havok while its node stayed where it was made).
void SyncPieces()
{
    NVD_PERF("pieces follow");
    if (g_live.empty())
        return;
    float perHk = 1.f / hk::ToHk(1.f);  // game units per Havok unit
    for (LivePiece& lp : g_live)
    {
        // Q31: its object went to another cell's node (a ref moved over a cell border), the piece still on the old one: it
        // stood frozen where it was, its body gone on without it, and nothing of ours found it. It goes along.
        if (void* now = HangOn(lp.id); now && now != lp.parent && g::Parent(lp.node) == lp.parent && hk::HavokOf(lp.body))
        {
            hk::Detach(lp.parent, lp.node);
            hk::Attach(now, lp.node);
            Log("piece %08X (%.1f kg) follows its object to another cell's node", lp.id, lp.kg);
            lp.parent = now;
        }
        if (HangOn(lp.id) != lp.parent || g::Parent(lp.node) != lp.parent || !hk::HavokOf(lp.body))
            continue;
        float p[3], q[4];
        hk::BodyPos(lp.body, p);
        if (++lp.frames == 240)  // about 4 s: where it went (a vehicle side's piece must fall clear of the vehicle)
            Log("piece %08X (%.1f kg) after 4 s: at %.0f %.0f %.0f, moved %+.0f %+.0f %+.0f", lp.id, lp.kg, p[0] * perHk,
                p[1] * perHk, p[2] * perHk, p[0] * perHk - lp.at[0], p[1] * perHk - lp.at[1], p[2] * perHk - lp.at[2]);
        hk::BodyRot(lp.body, q);
        // 22 Dec: one that lies still is where its node is: left alone (100 lying about were 0.4 ms a frame, and each was a
        // moved object to the renderer)
        const float now[7] = {p[0], p[1], p[2], q[0], q[1], q[2], q[3]};
        if (lp.wasOn == lp.parent && !std::memcmp(now, lp.was, sizeof now))
            continue;
        std::memcpy(lp.was, now, sizeof now), lp.wasOn = lp.parent;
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

// Q30 (the creator, 21 Dec: "the parts of the RVs that come off kind of phase into each other"). A piece starts in its RV's
// system group, so it doesn't hang in the curved panels it begins inside; one group never collides with itself, so the
// pieces passed through each other as well, and through the floor. Once a piece is clear of all that stands of its RV
// and of its other free pieces, it leaves the group (0x00C85CE0: the filter's high half, then the world told).
inline nvd::OBox PieceBoxIn(const LivePiece& lp, const g::Xf& rootInv, float less)
{
    const g::Xf x = rootInv.After(g::World(lp.node));
    nvd::OBox B;
    for (int k = 0; k < 3; ++k)
    {
        B.c[k] = x.t[k];
        for (int j = 0; j < 3; ++j)
            B.a[k][j] = x.r[j * 3 + k];
        B.h[k] = std::max(0.5f, (k == 2 ? (lp.bodyH > 0 ? lp.bodyH : std::min(lp.h[2], 8.f)) : lp.h[k]) * x.s - less);
    }
    return B;
}
// Lab: how loose RV pieces lie: pairs of one object's that overlap by more than `deep` units each way, pieces, in the group.
void PieceOverlaps(float deep, int& pairs, int& pieces, int& grouped, int& freePairs)  // freePairs: both out of the group
{
    pairs = pieces = grouped = freePairs = 0;
    for (size_t i = 0; i < g_live.size(); ++i)
    {
        const LivePiece& a = g_live[i];
        void* ref = g::Ref(a.id);
        void* root = ref ? g::Node(ref) : nullptr;
        auto oi = g_objs.find(a.id);
        if (!a.loose || !root || oi == g_objs.end() || !oi->second.rv)
            continue;
        ++pieces, grouped += a.grouped;
        const g::Xf inv = g::World(root).Inverse();
        const nvd::OBox A = PieceBoxIn(a, inv, deep);
        for (size_t j = i + 1; j < g_live.size(); ++j)
            if (g_live[j].id == a.id && g_live[j].loose && nvd::BoxesOverlap(A, PieceBoxIn(g_live[j], inv, deep)))
            {
                const LivePiece& b = g_live[j];
                ++pairs, freePairs += !a.grouped && !b.grouped;
                Log("overlap: %d (%s, %d frames, %.0f x %.0f x %.1f) in %d (%s, %d frames, %.0f x %.0f x %.1f)", (int)i, a.grouped ? "in the group" : "free",
                    (int)a.frames, a.h[0], a.h[1], a.bodyH, (int)j, b.grouped ? "in the group" : "free", (int)b.frames, b.h[0], b.h[1], b.bodyH);
            }
    }
}
constexpr float kSmallSpeed = 9.f;  // Q36: m/s: what a small thing's boards fly at, at most (2 kg: a frag sent them 90 m up)
constexpr float kGentleSpeed = 1.5f;  // m/s
constexpr int kGentleFrames = 45;
void FreePieces()
{
    NVD_PERF("pieces free");
    if (!L.piecesMeet)
        return;
    static UInt32 turn = 0;
    ++turn;
    for (size_t i = 0; i < g_live.size(); ++i)
    {
        LivePiece& lp = g_live[i];
        if (lp.gentle > 0 && --lp.gentle == 0 && HangOn(lp.id) == lp.parent)
            hk::TopSpeed(lp.body, hk::kBodySpeed);
        if (!lp.grouped || !lp.loose || lp.frames < 4 || (turn + i) % 3 || HangOn(lp.id) != lp.parent || !hk::HavokOf(lp.body))
            continue;
        auto oi = g_objs.find(lp.id);
        void* ref = g::Ref(lp.id);
        void* root = ref ? g::Node(ref) : nullptr;
        if (oi == g_objs.end() || !root)
            continue;
        const g::Xf inv = g::World(root).Inverse();
        const nvd::OBox me = PieceBoxIn(lp, inv, 1.5f);
        bool clear = true;
        // (one that began inside the chassis, a skirt or a floor sheet, never comes clear of it: after 1.5 s it goes too,
        // and is pushed out of it)
        const nvd::Planks* pl = oi->second.planks.get();
        const size_t nb = oi->second.standBoxes.size(), frame = std::min(nb, oi->second.standFrames);  // the last ones
        for (size_t k = 0; k < nb; ++k)
            if ((k + frame < nb || lp.frames < 90) && nvd::BoxesOverlap(me, oi->second.standBoxes[k]))
            {
                clear = false;
                break;
            }
        for (size_t j = 0; clear && lp.frames < 90 && j < g_live.size(); ++j)
            if (j != i && g_live[j].id == lp.id && !g_live[j].grouped && g_live[j].loose && nvd::BoxesOverlap(me, PieceBoxIn(g_live[j], inv, 1.5f)))
                clear = false;
        if (!clear)
            continue;
        lp.grouped = false;
        // Q34: let go while still in something (after 1.5 s; a junk wall's scrap is piled into itself), Havok threw it out,
        // one 42 m (lab 22 Dec): it comes out at a walk instead
        if (lp.frames >= 90)
            hk::TopSpeed(lp.body, kGentleSpeed), lp.gentle = kGentleFrames, ++C.piecesGentle;
        ((void(__thiscall*)(void*, UInt32))0x00C85CE0)(lp.body, 0);
        hk::Activate(lp.body);
        ++C.piecesFreed;
    }
}

// Q30: a big creature on its way through shoves loose pieces out of its way (they stopped it: the creator, 21 Dec, "it's
// getting stuck on debris"). at: its place; dir: where it goes; r: its half width; tall: its height.
void ThingsAside(const float* at, const float* dir, float len, float r, float tall, float speed);
int ShovePieces(const float* at, const float* dir, float r, float tall)
{
    const float perHk = 1.f / hk::ToHk(1.f);
    const double now = NowMs();
    int n = 0;
    for (LivePiece& lp : g_live)
    {
        if (now - lp.shovedAt < 350.0 || HangOn(lp.id) != lp.parent || !hk::HavokOf(lp.body) || lp.kg > 400.f)
            continue;
        float p[3];
        hk::BodyPos(lp.body, p);
        const float s = g::World(lp.node).s;
        const float dx = p[0] * perHk - at[0], dy = p[1] * perHk - at[1], dz = p[2] * perHk - at[2];
        const float l = std::sqrt(dx * dx + dy * dy), big = std::max(lp.h[0], lp.h[1]) * s;
        const float ahead = dx * dir[0] + dy * dir[1];
        if (l > r + 45.f + big || ahead < -0.3f * r - big * 0.5f || dz < -40.f || dz > tall)
            continue;
        // aside, to the side of its way the piece lies on, and a little ahead and up
        const float side = dx * dir[1] - dy * dir[0] >= 0 ? 1.f : -1.f;
        const float v = 3.2f / nvd::kMetresPerUnit * lp.kg;
        float imp[3] = {(dir[1] * side * 0.8f + dir[0] * 0.45f) * v, (-dir[0] * side * 0.8f + dir[1] * 0.45f) * v, 0.35f * v};
        hk::Activate(lp.body);
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp.body, imp);
        lp.shovedAt = now;
        ++n;
    }
    C.piecesShoved += (UInt32)n;
    ThingsAside(at, dir, 45.f, r, tall, 2.5f);  // Q32
    return n;
}

// Q31 (the creator, sixth play: "it has trouble hitting the roof to keep advancing"): roof sheets that had come loose lay
// across the walls at its head's height; its swings cut them in two and the halves stayed ("moved -1 +0 -5"), nine swings
// in a row. A swing of its claws throws what lies loose in its way out to the side. len: how far ahead it reaches.
int FlingPieces(const float* at, const float* dir, float len, float r, float tall)
{
    const float perHk = 1.f / hk::ToHk(1.f);
    const double now = NowMs();
    int n = 0;
    for (LivePiece& lp : g_live)
    {
        if (now - lp.flungAt < 400.0 || HangOn(lp.id) != lp.parent || !hk::HavokOf(lp.body) || lp.kg > 400.f)
            continue;
        float p[3];
        hk::BodyPos(lp.body, p);
        const float s = g::World(lp.node).s;
        const float dx = p[0] * perHk - at[0], dy = p[1] * perHk - at[1], dz = p[2] * perHk - at[2];
        const float big = std::max(lp.h[0], lp.h[1]) * s, ahead = dx * dir[0] + dy * dir[1], side = dx * dir[1] - dy * dir[0];
        if (ahead < -0.5f * r - 0.5f * big || ahead > len + 0.6f * big || std::fabs(side) > r + 0.7f * big || dz < -20.f || dz > tall)
            continue;
        // to the side it lies on; what is overhead has the walls' tops to clear
        const bool over = dz > 0.4f * tall;
        const float to = side >= 0 ? 1.f : -1.f, out = over ? 5.f : 3.5f, up = over ? 2.6f : 1.2f, on = 0.8f;
        lp.fling[0] = dir[1] * to * out + dir[0] * on, lp.fling[1] = -dir[0] * to * out + dir[1] * on, lp.fling[2] = up;
        const float k = lp.kg / nvd::kMetresPerUnit;
        const float imp[3] = {lp.fling[0] * k, lp.fling[1] * k, lp.fling[2] * k};
        hk::Activate(lp.body);
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp.body, imp);
        lp.flungAt = lp.shovedAt = now;
        if (L.logHits)
            Log("fling %08X board %d: %.0f kg, %.0f ahead, %.0f aside, %.0f up, half %.0f x %.0f, %s, at %.0f %.0f", lp.id, lp.loose ? lp.loose->board : -1,
                lp.kg, ahead, side, dz, lp.h[0] * s, lp.h[1] * s, lp.grouped ? "in the group" : "free", p[0] * perHk, p[1] * perHk);
        ++n;
    }
    C.piecesFlung += (UInt32)n;
    ThingsAside(at, dir, len, r, tall, 4.f);  // Q32
    return n;
}

void RestBlast(const float* at, float kg, float reachM);  // Q32
// Blasts push fallen pieces (the creator, 13 Dec: one shove away from the blast, stronger the closer). The game's own
// blast push barely moves them (lab: a frag 5 cm, a missile 2 cm); rounds already do (3 AMR rounds: 288 cm), so only
// blasts are ours. Called once per explosion, right after it gathers the bodies near it (0x009AFEF0).
constexpr float kBlastPush = 1200.f;     // kg m/s per kg TNT at 1 m: a frag at 1 m gives a 100 kg piece 3 m/s
constexpr float kBlastMaxSpeed = 15.f;   // m/s at most, however close
UInt32 g_blastPushes = 0;
struct PushSeen { UInt32 gathers, unknown, unhung, outOfReach; float lastM; } g_push = {};
void PushPieces(void* explosion)
{
    NVD_PERF("blast pushes");
    ++g_push.gathers;
    if (!L.blastPush || !explosion)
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
    for (LivePiece& lp : g_live)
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
        // Q24: a fallen board or sheet takes the blast's damage as a standing one (its object's blastPerKg, to its
        // nearest point); out of health it breaks apart next frame (LooseStep), its parts thrown at the push's speed
        if (lp.loose && lp.vis && rM <= reachM + lp.h[0] * nvd::kMetresPerUnit && lp.loose->P.hp > 0)  // as standing ones: in reach
        {
            auto oi = g_objs.find(lp.id);
            if (oi != g_objs.end() && oi->second.planks)
            {
                const g::Xf vw = g::World(lp.vis);
                float c[3];
                vw.Inverse().Apply(at, c);
                const float s = std::max(0.05f, vw.s);
                const nvd::Material* car = nvd::MaterialByName("car");
                const float wipeKPa = oi->second.rv && L.vehicleWipe ? L.wipePressure * (car ? car->kPa : 120.f) * L.rvRules.tough : 0.f;
                const float dmg = nvd::LooseBlast(*lp.loose, c, kg / (s * s * s), oi->second.planks->rules, wipeKPa);
                ++C.looseBlasts;
                C.looseObliterated += lp.loose->obliterated;
                if (lp.loose->P.hp <= 0)
                    lp.blowV = std::min(kBlastMaxSpeed, kBlastPush * kg / std::max(0.25f, rM * rM) / std::max(1.f, lp.kg));
                if (L.logHits)
                    Log("loose %08X board %d: blast %.1f m, %.0f damage, %.0f health left", lp.id, lp.loose->board, rM, dmg,
                        lp.loose->P.hp);
            }
        }
        if (rM > reachM)
        {
            ++g_push.outOfReach;
            continue;
        }
        float j = std::min(kBlastPush * kg / std::max(0.25f, rM * rM), kBlastMaxSpeed * lp.kg);  // kg m/s
        // away from the blast, tipped up a little (as the game's fExplosionForceClutterUpBias)
        float len = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        // Q24: never down: a piece on a trailer's roof shoved down at 15 m/s went through it (the creator, 21 Dec: fallen
        // planks sank into the ground)
        float dir[3] = {d[0] / len, d[1] / len, std::max(0.2f, d[2] / len + 0.5f)};
        float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        float imp[3] = {dir[0] / dl * j / nvd::kMetresPerUnit, dir[1] / dl * j / nvd::kMetresPerUnit, dir[2] / dl * j / nvd::kMetresPerUnit};
        hk::Activate(lp.body);
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp.body, imp);  // the game's linear push (game units in)
        ++g_blastPushes;
        if (L.logHits)
            Log("blast push %08X: %.1f m, %.0f kg m/s on %.0f kg", lp.id, rM, j, lp.kg);
    }
    RestBlast(at, kg, reachM);
}

// ---- v2 (20 Dec, core/planks.h): boards and their pieces that fall one by one

// A box's place in the object's root space: its axes as the rotation's columns, its centre as the move.
inline g::Xf PlankXf(const nvd::OBox& P)
{
    g::Xf T;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            T.r[r * 3 + c] = P.a[c][r];
    T.t[0] = P.c[0], T.t[1] = P.c[1], T.t[2] = P.c[2];
    return T;
}

// What stands of a board model gets one fixed box per standing piece, turned as its board is (the boards tilt up to
// 14 degrees and cross: one box over the outline would cover the gaps, squares would cover a fallen board's place
// behind a standing one). The model's collision goes out first, as StandingCollision does it.
void PlankCollision(Obj& o, void* ref, void* root)
{
    NVD_PERF("board collision");
    if (!o.planks)
        return;
    if (Moves(o, ref))
    {
        // Q36: what moves keeps its own body while anything of it holds; then that goes, before its boards' bodies come
        DropStanding(o);
        o.standBoxes.clear();
        if (o.planks->Standing() == 0 && o.collisionOut != root)
        {
            if (void* node = CopyNode(o.id))
                hk::CollisionOut(node, true);
            else if (!(g::AvFlags(root) & 1u))  // (hidden: its copy came apart, its own body is out already)
                hk::CollisionOut(root, true);
            o.collisionOut = root;
        }
        return;
    }
    if (o.collisionOut != root)
    {
        hk::CollisionOut(root, true);
        o.collisionOut = root;
    }
    o.standBoxes.clear();
    std::vector<nvd::OBox> frames;  // Q32: an RV's frame sections, last
    o.standFrames = 0;
    const float s = g::World(root).s;
    std::vector<Obj::StandBody> want;
    for (const nvd::BoardPiece& bp : o.planks->pieces)
    {
        if (bp.fallen)
            continue;
        // Q26: an RV panel's boxes leave its doorway open (nvd::RVPieceBoxes); a board's one box over its span
        const std::vector<nvd::OBox> boxes = o.planks->rv ? nvd::RVPieceBoxes(*o.planks, bp)
                                                          : std::vector<nvd::OBox>{nvd::PieceBounds(o.planks->planks[(size_t)bp.board], bp)};
        for (const nvd::OBox& P : boxes)
        {
            want.push_back({PlankXf(P), {P.h[0] * s, P.h[1] * s, std::max(P.h[2], 0.7f) * s}, hk::kLayerStatic | o.hkGroup << 16, BoardHavok(o, bp.board), nullptr});
            if (o.hkGroup)
                (o.planks->planks[(size_t)bp.board].frame ? frames : o.standBoxes).push_back(P);
        }
    }
    o.standBoxes.insert(o.standBoxes.end(), frames.begin(), frames.end());
    o.standFrames = frames.size();
    for (const nvd::OBox& P : o.planks->restBoxes)  // Q36: a barrel pile's ground
        want.push_back({PlankXf(P), {P.h[0] * s, P.h[1] * s, P.h[2] * s}, hk::kLayerStatic, 2, nullptr});  // DIRT
    // Q26: an RV's chassis stands in one box until a blast wipes the RV out
    if (o.rv && !o.planks->restGone && o.planks->chassisParts)
    {
        const nvd::OBox& P = o.planks->restBox;
        want.push_back({PlankXf(P), {P.h[0] * s, P.h[1] * s, std::max(P.h[2], 0.7f) * s}, hk::kLayerStatic | o.hkGroup << 16, kSheetHavok, nullptr});  // its skirt panels begin inside it
        if (o.hkGroup)
            o.standBoxes.push_back(P), o.standFrames = 1;
    }
    SetStanding(o, ref, root, want);
}

// Q24: a node the game's hits find as the object's own: a BSFadeNode (0xE4 bytes, constructor 0x00B4E150) holding the
// object's reference at +0xCC (BSFadeNode::GetRef 0x009AD610), which the reference-for-3D walk (0x0056F930) reads on its
// way up from the collision struck. A fallen piece hung on the cell's node found no reference before: rounds hit it
// and nothing came of it.
inline void* NewFade(void* ref)
{
    void* n = g::NiNewObj(0xE4);
    ((void*(__thiscall*)(void*))0x00B4E150)(n);
    *(void**)((char*)n + 0xCC) = ref;
    return n;
}

// Q35 (game_paint.h): paint and posters on a breakable object: each one's object; a fallen piece takes its share along
std::unordered_map<UInt32, UInt32> g_paintIds;
constexpr char kPaintName[] = "NVDPaint";
void PaintOnPiece(const Obj& o, void* vis, const nvd::Loose& lo, bool first);

struct RestCopy;
extern std::vector<RestCopy> g_rest;
bool IsRestNode(void* n);
// Walks that would move the object's own reference onto a piece: the moved-body callback (0x00577450, called by
// bhkNiCollisionObject::UpdateWorldTransform 0x00C6BBB0 through 0x01267B68 for a collision object flagged 4, each frame a
// body moves: it finds the reference (call 0x00577469) and sets its place, 0x00575830) and the island listener
// (foislandactivationlistener 0x00624340 twice, 0x00624580, 0x00624720: marks the reference moved and files it again in
// its cell). Our pieces' fade nodes would hand them the object's reference (lab 21 Dec, a hardware watch on a barricade's
// place: a barricade knocked over whole had its place and angles moved to a board's, its 3D under another node). For
// our pieces they find none; every other walk (hits) still finds the object. Also the Havok entity's reference
// (0x0062B4E0, its walk at 0x0062B50C: the loaded-area bound's mover 0x00628F90 for a body out of the loaded area faulted
// reading the object it found (NVAC, lab 21 Dec), the trap and acoustic-space listeners).
// Q33: a piece just made is ours before it is in our lists: its body wakes as it enters the world, and the listener filed its
// object under the cell's other branch.
void* g_newPiece = nullptr;
struct NewPiece
{
    explicit NewPiece(void* n) { g_newPiece = n; }
    ~NewPiece() { g_newPiece = nullptr; }
};
inline bool IsOurPieceNode(void* n)
{
    for (int d = 0; n && d < 4; ++d, n = g::Parent(n))
    {
        if (n == g_newPiece)
            return true;
        for (const LivePiece& lp : g_live)
            if (lp.node == n)
                return true;
        if (IsRestNode(n))
            return true;
    }
    return false;
}
bool g_pieceOwners = false;  // a deathclaw's swing (game_claws.h) asks which object a fallen piece came from
#ifdef NVD_TESTBUS
// Lab: which body names an object that is gone? The last objects that lost their 3D, by address (OnUnload3D).
struct WentAway
{
    void* ref;
    UInt32 id, frame;
    std::string model;
};
std::deque<WentAway> g_wentAway;
inline void StaleRef(void* node)
{
    for (void* n = node; g::LiveObject(n); n = g::Parent(n))
    {
        if (std::strcmp(g::RttiName(n), "BSFadeNode") != 0)
            continue;
        void* ref = *(void**)((char*)n + 0xCC);
        if (!ref || (!IsBadReadPtr(ref, 0x24) && g::LiveObject(ref)))
            return;
        std::string way;
        for (void* m = node; g::LiveObject(m); m = g::Parent(m))
            way += std::string(way.empty() ? "" : " < ") + g::RttiName(m) + " '" + g::NodeName(m) + "'";
        UInt32 id = 0, frame = 0;
        std::string model = "?";
        for (const WentAway& w : g_wentAway)
            if (w.ref == ref)
                id = w.id, frame = w.frame, model = w.model;
        Log("STALE: a body's node names %08X, an object that is gone (%08X %s, 3D gone in frame %u, now %u): %s", (UInt32)(uintptr_t)ref, id, model.c_str(), frame, g_frame, way.c_str());
        return;
    }
}
#endif
inline void* __cdecl IslandRefFor(void* node)
{
    if (node && !g_pieceOwners && IsOurPieceNode(node))
    {
        ++C.islandSkips;
        return nullptr;
    }
#ifdef NVD_TESTBUS
    StaleRef(node);
#endif
    return ((void*(__cdecl*)(void*))0x0056F930)(node);
}

// Q34 (the creator, ninth play: "sometimes when I hit wooden barricades or wooden beams, it's like that blood comes out"): a
// piece they knocked loose hurt them as it brushed past (fPhysicsDamage1Mass: 1 health a contact from 10 kg up at 500
// units/s or more, 15 from 200 kg), and the screen shows blood when the player is hurt. Two ways there, both only for the
// player: what their walking body meets (0x008B8F90: the reference of the body met, asked at 0x008B9064: none found, no
// harm) and the collision listener (0x006238B0, called at 0x00623FF1 with both bodies and their actors: the player left
// out). A piece still hurts everyone else.
bool IsOurs3D(void* node) { return node && IsOurPieceNode(node); }
inline void* NodeOfBody(void* body)  // the body's collision object's node (0x004B5A20, +8)
{
    void* co = body ? ((void*(__cdecl*)(void*))0x004B5A20)(body) : nullptr;
    return co ? *(void**)((char*)co + 8) : nullptr;
}
void* __cdecl MetRefFor(void* node)
{
    // the caller's frame (it keeps ebp): the actor walking at [ebp-0x3C]
    void** frame = (void**)__builtin_frame_address(0);
    void* actor = *(void**)((char*)frame[0] - 0x3C);
    if (L.piecesSpare && actor == g::Player() && IsOurs3D(node))
    {
        ++C.spared;
        return nullptr;
    }
    return ((void*(__cdecl*)(void*))0x0056F930)(node);
}
void __fastcall HitEntries(void* self, void*, float speed, void* a, void* b, void* actorA, void* actorB)
{
    void* pl = g::Player();
    if (L.piecesSpare && pl && actorA != actorB && ((actorA == pl && IsOurs3D(NodeOfBody(b))) || (actorB == pl && IsOurs3D(NodeOfBody(a)))))
    {
        ++C.spared;
        return;
    }
    ((void(__thiscall*)(void*, float, void*, void*, void*, void*))0x006238B0)(self, speed, a, b, actorA, actorB);
}

// Q24: the smallest half thickness of a board's body (units): a 2 cm box let a long plank's spinning end through the
// ground (the creator, 21 Dec)
constexpr float kBoardMinHalf = 1.75f;

// A fallen piece of wood or metal as a body: the model loaded again with only lo's triangles (meshes, per shape), on a
// dynamic box its size. objLocal: the object's frame in the parent's space (as it stood: the object's root; a part of a
// broken piece: where that piece lay). vel: its speed (units/s) or null.
LivePiece* SpawnBoard(Obj& o, void* ref, void* parent, const g::Xf& objLocal, const nvd::Loose& lo,
                      PieceVis& pv, const float* vel, float* kgOut = nullptr, UInt32* trisOut = nullptr,
                      const float* turn = nullptr)
{
    // Q26: an RV panel falls as its metal slab, not its grown box (core/planks.h SkinOf)
    const nvd::OBox Pg = nvd::LooseBounds(lo), P = nvd::SkinOf(lo.B, Pg);
    const float pieceKg = lo.B.kg * (P.h[0] / std::max(1e-3f, lo.B.h[0]));
    void* vis = pv.vis;  // made out of sight (MakeVis): ours to hang up from here
    pv.vis = nullptr;
    if (!vis)
        return nullptr;
    PaintOnPiece(o, vis, lo, true);  // Q35
    NVD_PERF("piece body");
    const g::Xf T = PlankXf(P);
    void* node = L.loose ? NewFade(ref) : hk::NewNode();
    g::SetLocal(node, objLocal.After(T));
    g::SetLocal(vis, T.Inverse());
    hk::Attach(node, vis);
    g::DecRef(vis);
    const g::Xf rw = g::World(parent).After(objLocal);
    {
        // Not begun in the ground: the boards on the ground under Violet's camp lie 4 units into the terrain as placed,
        // and a body begun there is pushed out through the terrain's underside, to settle 2 m under it (lab 21 Dec: the
        // creator's "boards phase through the earth"). Lifted clear by the terrain's own height at its middle and ends.
        g::Xf nw = rw.After(T);
        const float s = nw.s;
        const float across = s * (std::fabs(nw.r[7]) * P.h[1] + std::fabs(nw.r[8]) * P.h[2]);
        float lift = 0.f;
        // only a board lying about flat (its length within 30 degrees of level): a brace with one end set in the ground
        // (a barricade's) is pushed out upward by itself, and lifting it puts it into the boards it crosses (lab)
        for (int e = std::fabs(nw.r[6]) < 0.5f ? -1 : 2; e <= 1; ++e)
        {
            const float x = nw.t[0] + nw.r[0] * P.h[0] * s * e, y = nw.t[1] + nw.r[3] * P.h[0] * s * e;
            const float low = nw.t[2] + nw.r[6] * P.h[0] * s * e - across;
            float land;
            if (g::LandZ(g::Cell(ref), x, y, low, land) && land > low - 0.5f && land - low < L.groundLiftMax)
                lift = std::max(lift, land + 0.5f - low);
        }
        // Q34: an RV's or a wall's sheet however it stands, by its four corners (22 Dec: a junk wall's foot is sunk in the
        // ground, and those sheets fell through it); it passes through its own object's others, so lifting it is safe
        for (int c = 0; c < 4 && o.hkGroup; ++c)
        {
            const float a = (c & 1 ? 1.f : -1.f) * P.h[0] * s, b = (c & 2 ? 1.f : -1.f) * P.h[1] * s;
            const float x = nw.t[0] + nw.r[0] * a + nw.r[1] * b, y = nw.t[1] + nw.r[3] * a + nw.r[4] * b;
            const float low = nw.t[2] + nw.r[6] * a + nw.r[7] * b - s * std::fabs(nw.r[8]) * P.h[2];
            float land;
            if (g::LandZ(g::Cell(ref), x, y, low, land) && land > low - 0.5f && land - low < L.groundLiftMax)
                lift = std::max(lift, land + 0.5f - low);
        }
        if (lift > 0.f)
        {
            nw.t[2] += lift;
            g::SetLocal(node, g::World(parent).Inverse().After(nw));
            ++C.groundLifts;
            if (L.logHits)
                Log("piece %08X board %d: lifted %.1f units out of the ground", o.id, lo.board, lift);
        }
    }
    // a little short of the board on its long and across sides: the modeller let neighbours pass up to 2.8 cm into
    // each other (research/MESH_OUTLINES.md 2), and a body begun inside a fixed box is thrown out of it
    float h[3] = {std::max(1.f, P.h[0] - 1.5f) * rw.s, std::max(1.f, P.h[1] - 1.f) * rw.s, std::max(P.h[2], L.boardMinHalf) * rw.s};
    if (o.hkGroup)  // Q30: a crumpled sheet lies on its folds: half their depth, so sheets don't sink into each other
        h[2] = std::max(h[2], std::min(8.f, 0.55f * Pg.h[2]) * rw.s);
    // a slow tip about its long axis, either way (seeded): a board let go of drops, its top edge leaning off
    float ax[3];
    rw.Rotate(P.a[0], ax);
    const float sgn = ((o.rec.seed + (UInt32)(lo.board * 31 + (int)lo.P.cells.size()) * 2654435761u) >> 7 & 1) ? 1.f : -1.f;
    float spin[3] = {ax[0] * kTipStart * sgn, ax[1] * kTipStart * sgn, ax[2] * kTipStart * sgn};
    if (turn)  // Q29: as the blow turned it (object space, rad/s)
        rw.Rotate(turn, spin);
    const float kg = std::max(nvd::kPieceMinKg, pieceKg);
    void* body = hk::MakeBody(node, h, kg, hk::kDynamic, hk::kLayerClutter | o.hkGroup << 16, spin, vel, true, BoardHavok(o, lo.board));
    g::IncRef(node);
    hk::Attach(parent, node);
    ((void(__thiscall*)(void*))0x00A5A040)(node);  // as SpawnPiece: render state for a tree we loaded
    ((void(__cdecl*)(void*, bool, bool))0x00B57E30)(node, false, false);
    const NewPiece fresh(node);  // until it is in g_live, below
    if (!hk::AddToWorld(ref, node))
    {
        hk::Detach(parent, node);
        g::DecRef(node);
        return nullptr;
    }
    hk::Activate(body);
    while ((int)g_live.size() >= MaxPieces())
        EvictFarthest();
    {
        float w0[3], perHk = 1.f / hk::ToHk(1.f);
        hk::BodyPos(body, w0);
        LivePiece lp{o.id, parent, node, body, kg, {w0[0] * perHk, w0[1] * perHk, w0[2] * perHk}, 0};
        if (L.loose)
        {
            lp.loose = std::make_shared<nvd::Loose>(lo);
            lp.vis = vis;
            std::copy(P.h, P.h + 3, lp.h);
            lp.h[2] = std::max(P.h[2], Pg.h[2] + std::fabs(lo.B.skinK));  // rounds find all of it (LooseAt)
        }
        static UInt32 s_serial = 0;
        lp.serial = ++s_serial;
        lp.grouped = o.hkGroup != 0, lp.bodyH = h[2] / rw.s;
        g_live.push_back(lp);
    }
    ++C.pieces;
    if (kgOut)
        *kgOut = kg;
    if (trisOut)
        *trisOut = pv.tris;
    return &g_live.back();
}

// One piece of a board falls (its board cut down to its squares, made on the cut's worker: meshes, per shape), turned
// as the board is. A piece blown off (its health ran out) leaves along the last hit at [Planks] fBlowSpeed.
bool SpawnPlank(Obj& o, void* ref, void* root, const nvd::BoardPiece& bp, const nvd::Board& board, PieceVis pv)
{
    void* copy = CopyNode(o.id);  // Q36: off a copy: its boards hang on the cell, not on the copy
    void* parent = g::Parent(copy ? copy : root);
    if (!o.planks || bp.board < 0 || bp.board >= (int)o.planks->planks.size() || !parent)
    {
        pv.Drop();
        return false;
    }
    const double t0 = NowMs();
    const nvd::Loose lo = nvd::MakeLoose(board, bp);
    float kg = 0;
    UInt32 tris = 0;
    const nvd::OBox P = nvd::SkinOf(board, nvd::PieceBounds(board, bp));
    const bool light = o.small != nvd::SmallKind::None;  // Q36: a crate's slat or a barrel's stave: kSmallSpeed at most
    const float speed = bp.broken ? std::min(light ? kSmallSpeed : 1e3f, std::max(L.plankBlowSpeed, bp.throwV)) : bp.shoved ? bp.throwV : 0.f;
    float turn[3] = {0, 0, 0};
    const bool sheet = board.sheet && bp.broken;
    if (sheet)
    {
        // Q29: a sheet turns as a blow off its middle turns it (r x v over a plate's inertia, half of it lost to the
        // rivets), at most 2.5 rad/s: struck low, its foot goes first
        const float hit[3] = {bp.hitU, bp.hitV, 0.f};
        float w[3], rr[3], n[3] = {bp.push[0], bp.push[1], bp.push[2]};
        board.FromLocal(hit, w);
        for (int k = 0; k < 3; ++k)
            rr[k] = (w[k] - P.c[k]) * nvd::kMetresPerUnit;
        const float a = 2.f * P.h[0] * nvd::kMetresPerUnit, b = 2.f * P.h[1] * nvd::kMetresPerUnit;
        const float k = 0.5f * speed * 12.f / std::max(1.f, a * a + b * b);
        turn[0] = (rr[1] * n[2] - rr[2] * n[1]) * k, turn[1] = (rr[2] * n[0] - rr[0] * n[2]) * k, turn[2] = (rr[0] * n[1] - rr[1] * n[0]) * k;
        const float l = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2]);
        for (float& t : turn)
            t *= l > 2.5f ? 2.5f / l : 1.f;
    }
    LivePiece* lp = SpawnBoard(o, ref, parent, copy ? g::World(parent).Inverse().After(g::World(root)) : g::Local(root), lo, pv, nullptr, &kg, &tris, sheet ? turn : nullptr);
    if (!lp)
        return false;
    if (light)
        hk::TopSpeed(lp->body, kSmallSpeed);
    const g::Xf rw = g::World(root);
    if ((bp.broken || bp.shoved) && L.plankBlowSpeed > 0)
    {
        // blown off: along the last hit (object space to world), a push of kg x speed (the game's linear push, game units);
        // as hard as the swing or blast that did it (BoardPiece::throwV), else [Planks] fBlowSpeed. Tipped up a little,
        // never down (Q24: a piece shoved down went through the roof under it)
        float dw[3];
        rw.Rotate(bp.push, dw);
        nvd::Normalize(dw);
        dw[2] = sheet ? std::max(0.05f, dw[2] + 0.08f) : std::max(0.15f, dw[2] + 0.3f);  // Q29: a sheet isn't scooped up
        nvd::Normalize(dw);
        const float j = kg * speed;  // kg m/s
        float imp[3] = {dw[0] * j / nvd::kMetresPerUnit, dw[1] * j / nvd::kMetresPerUnit, dw[2] * j / nvd::kMetresPerUnit};
        ((void(__thiscall*)(void*, const float*))0x009B0BF0)(lp->body, imp);
    }
    ++C.planksFell;
    hk::ShakeFor(g::World(lp->node).t, kg);
    Log("plank %08X board %d %s: %.0f x %.0f x %.0f units, %.1f kg, %u triangles, %.1f m/s; %.1f ms", o.id, bp.board,
        bp.broken ? "blown off" : bp.shoved ? "thrown" : "falls", P.h[0] * 2, P.h[1] * 2, P.h[2] * 2, kg, tris,
        speed, NowMs() - t0);
    return true;
}

// ---- Q24 (21 Dec): fallen boards and sheets stay wood and metal (core/loose.h)

// The fallen piece of object id whose box holds a world point (its node's box, a few units grown), or null.
LivePiece* LooseAt(UInt32 id, const float* world, float grow = 4.f)
{
    LivePiece* best = nullptr;
    float bestOut = 1e30f;
    for (LivePiece& lp : g_live)
    {
        if (lp.id != id || !lp.loose || !lp.vis || HangOn(lp.id) != lp.parent || g::Parent(lp.node) != lp.parent)
            continue;
        float q[3];
        g::World(lp.node).Inverse().Apply(world, q);
        float out = 0;
        for (int k = 0; k < 3; ++k)
            out = std::max(out, std::fabs(q[k]) - std::max(lp.h[k], kBoardMinHalf));
        if (out <= grow && out < bestOut)
            best = &lp, bestOut = out;
    }
    return best;
}

// A round struck a fallen piece of o (OnRound): its own record takes it. Returns false if no fallen piece is there.
// through: it came out (or passed an opening: opened), kept: its energy share left, thick: units to its far side.
bool LooseOnRound(Obj& o, const float* world, const float* dirW, const nvd::Round& rd, bool& through, bool& opened,
                  float& kept, float& thick)
{
    if (!L.loose || !o.planks)
        return false;
    LivePiece* lp = LooseAt(o.id, world);
    if (!lp)
        return false;
    const g::Xf vw = g::World(lp->vis);
    const g::Xf inv = vw.Inverse();
    float q[3], dq[3], st[3];
    inv.Apply(world, q);
    inv.Rotate(dirW, dq);
    nvd::Normalize(dq);
    for (int k = 0; k < 3; ++k)
        st[k] = q[k] - dq[k] * 10.f;
    const nvd::LooseRoundResult r = nvd::LooseRound(*lp->loose, st, dq, rd, o.planks->rules, L.ragged);
    opened = !r.struck;
    through = r.through;
    kept = r.struck ? nvd::kThroughKept : 1.f;
    float dn[3];  // the line in the body's frame: its thin side is z
    g::World(lp->node).Inverse().Rotate(dirW, dn);
    nvd::Normalize(dn);
    thick = 2.f * std::max(lp->h[2], kBoardMinHalf) * vw.s / std::max(0.2f, std::fabs(dn[2])) + 6.f;
    if (r.struck)
    {
        ++C.looseHits;
        lp->dirty = lp->dirty || r.holed;
        if (lp->loose->P.hp <= 0)
            lp->blowV = L.plankBlowSpeed;
    }
    else
        ++C.looseGaps;
    if (L.logHits)
        Log("loose %08X board %d: round %s, %.0f damage, %.0f health left", o.id, lp->loose->board,
            r.struck ? (r.through ? "through" : "stopped") : "through an opening", r.damage, lp->loose->P.hp);
    return true;
}

// A swing landed on a fallen piece of o (OnSwing): its health takes the swing (x meleeMul), no hole.
bool LooseOnSwing(Obj& o, const float* world, const float* dirW, float damage)
{
    if (!L.loose || !o.planks)
        return false;
    LivePiece* lp = LooseAt(o.id, world, 8.f);
    if (!lp)
        return false;
    lp->loose->P.hp -= damage * o.planks->rules.meleeMul;
    float dq[3];
    g::World(lp->vis).Inverse().Rotate(dirW, dq);
    nvd::Normalize(dq);
    std::copy(dq, dq + 3, lp->loose->P.push);
    if (lp->loose->P.hp <= 0)
    {
        const bool sheet = lp->loose->B.sheet;  // Q29: a sheet isn't batted away
        lp->blowV = std::max(L.plankBlowSpeed, std::min(sheet ? nvd::kSheetThrowMax : nvd::kSwingThrowMax,
                                                        (sheet ? nvd::kSheetKgMsPerHp : nvd::kSwingKgMsPerHp) * damage *
                                                            o.planks->rules.meleeMul / std::max(1.f, lp->kg)));
    }
    ++C.looseSwings;
    if (L.logHits)
        Log("loose %08X board %d: swing %.0f, %.0f health left", o.id, lp->loose->board, damage * o.planks->rules.meleeMul,
            lp->loose->P.hp);
    return true;
}

// (Pieces holed or broken: game_loose.h.)

// ---- Q32 (22 Dec): what rests on what breaks is dynamic (the creator after the seventh play: ammo boxes, tool crates, a
// mattress and shelves "floating in the air ... a lot of this stuff needs to be dynamic as well and be able to move
// around a little more"; "anything that's a container should not be able to be destroyed, or anything you could
// interact with, like sleep on"). Q25 (21 Dec) before it: only what lay on a shack's deck fell, and once still the
// object itself was moved there; the game saved that place, the mod's damage isn't saved, and after a load the props
// hung in the air round whole trailers.
//
// Now the object itself never moves: it is hidden with its collision out, and a copy of its model is a body that stays
// one (it is pushed, thrown, falls again when what it lies on goes). The copy hangs on a fade node that names the
// object (NewFade), so hits and the crosshair find it: a footlocker opens where it lies. After a load the game has the
// object whole and in its place, as it has the RV.
//   - props: containers, furniture and small clutter (statics and movable statics under clutter\ or furniture\, at most
//     kPropMaxUnits long); never destroyed
//   - shelves ([Shacks] sShelves): whole, they fall and tumble as a prop does; a blow takes them apart (core/shack.h)
//   - ramps ([Shacks] sRamps): sheets of a planks object: let go of, they come down as loose sheet metal
//   - shacks: held by the trailers' roofs under them; with under kShackHeld of that left, the shack comes down
// A thing lets go when a piece it touched falls, or a thing it touched does; whether it then falls is Havok's to decide.

std::vector<UInt32> g_fences;  // Q36: the chain-link fences loaded
std::vector<UInt32> g_loaded;  // refs (not actors) whose 3D loaded, newest last (OnSet3D)
inline void NoteLoaded(void* ref)
{
    if (g_loaded.size() > 40000)
        g_loaded.erase(g_loaded.begin(), g_loaded.begin() + 10000);
    g_loaded.push_back(g::Id(ref));
    void* base = L.small ? g::Base(ref) : nullptr;
    if (base && g::Type(base) == g::kStatic && ListHas(L.chainLink, Lower(g::Model(base))))
    {
        if (g_fences.size() > 4000)
            g_fences.erase(g_fences.begin(), g_fences.begin() + 1000);
        if (std::find(g_fences.begin(), g_fences.end(), g::Id(ref)) == g_fences.end())
            g_fences.push_back(g::Id(ref));
    }
    if (L.rvPanels && g_rvLoaded.size() < 40000)
        g_rvLoaded.push_back(g::Id(ref));
}

constexpr float kPropMaxUnits = 260.f;   // 3.7 m
constexpr float kPropKgM3 = 150.f, kPropMinKg = 2.f, kPropMaxKg = 250.f;
constexpr float kPropThrowMax = 6.f;     // m/s from a swing
constexpr float kShackHeld = 0.35f;
constexpr float kShelfBreaks = 40.f;     // a swing's damage (weapon damage x [Planks] fMeleeDamage) that takes a fallen shelf apart

enum class ThingKind { Item, Prop, Shelf, Ramp, Shack };
struct Thing
{
    UInt32 id = 0;
    ThingKind kind = ThingKind::Prop;
    nvd::OBox box;       // the world box of its 3D where it was placed (level)
    bool down = false;   // let go: a copy is out, or it came apart
    bool copied = false; // it is a copy (else pieces)
    bool hidden = false; // its own 3D is hidden, its collision out (DropCopy)
    bool lost = false;   // its copy went with the cell's 3D: made again at `at` when it loads
    g::Xf at;            // its copy's place (world, of the model)
    float hours = 0;     // game hours when last loaded
};
std::unordered_map<UInt32, Thing> g_things;
std::unordered_map<UInt32, std::vector<uint8_t>> g_fell;   // per planks object: its pieces whose fall was acted on
struct Holder
{
    UInt32 rv;
    float share;              // of the shack's footprint over this RV
    std::vector<int> panels;  // its panels under the shack (once the RV has a record: till then it stands whole)
    bool read = false;
};
std::unordered_map<UInt32, std::vector<Holder>> g_heldBy;  // per shack
struct RestCopy
{
    UInt32 id;
    void* parent;
    void* node;
    void* body;
    void* vis;
    float h[3];  // its half sizes (units)
    float kg;
    float last[3];
    int still, frames;
    double hitAt = -1e9;
    float was[7] = {0, 0, 0, 0, 0, 0, 0};  // its body's place and turn when its node was last put there
    void* wasOn = nullptr;
};
std::vector<RestCopy> g_rest;
UInt32 g_restWoken = 0, g_restCopies = 0, g_restSettled = 0, g_restFails = 0, g_restPushed = 0, g_restBroken = 0, g_restLetGo = 0;
double g_restMsMax = 0;

// FNV form types (the base's, as measured at Violet's camp: STAT 20, MSTT 22, CONT 1B, FURN 27, MISC 1F, ALCH 2F)
inline bool RestItemKind(uint8_t t)  // ARMO BOOK CLOT INGR MISC WEAP AMMO KEYM ALCH NOTE
{
    return t == 0x18 || t == 0x19 || t == 0x1A || t == 0x1D || t == 0x1F || t == 0x28 || t == 0x29 || t == 0x2E || t == 0x2F ||
           t == 0x31;
}

inline bool WorldBox(void* root, float* lo, float* hi)
{
    for (int k = 0; k < 3; ++k)
        lo[k] = 1e30f, hi[k] = -1e30f;
    bool any = false;
    g::ForGeometryXf(root, g::World(root), [&](void* shape, const g::Xf& toWorld) {
        nvd::Mesh m;
        if (!g::ReadMesh(shape, toWorld, m))
            return;
        for (const nvd::Vtx& v : m.v)
            for (int k = 0; k < 3; ++k)
                lo[k] = std::min(lo[k], v.p[k]), hi[k] = std::max(hi[k], v.p[k]), any = true;
    });
    return any;
}

template <class F> void ForBodies(void* av, F&& f, int depth = 0)
{
    if (!g::LiveObject(av) || depth > 12)
        return;
    if (void* co = g::Collision(av))
        if (void* body = *(void**)((char*)co + 0x10))
            if (g::IsKind(body, "bhkRigidBody") && hk::HavokOf(body))
                f(body);
    if (g::IsKind(av, "NiNode"))
        g::ForChildren(av, [&](void* c) { ForBodies(c, f, depth + 1); });
}
// Each body in a tree woken (the game's own clutter: asleep where it was placed).
inline int WakeBodies(void* av)
{
    int n = 0;
    ForBodies(av, [&](void* b) { hk::Activate(b), ++n; });
    return n;
}
// Does it move by itself already: a body whose motion (hkpEntity +0xE0, its type at +8) is neither fixed (5) nor keyframed (4).
inline bool MovesItself(void* av)
{
    bool yes = false;
    ForBodies(av, [&](void* b) {
        const uint8_t t = *((const uint8_t*)hk::HavokOf(b) + 0xE8);
        yes |= t != 5 && t != 4 && t != 0;
    });
    return yes;
}

// What is under a thing: rays down from its middle and four points of its foot (world box), its own collision passed
// over. The smallest gap (units; 1e9: nothing within depth), what: the ref there (null: land, or no ref), moving: a loose piece.
inline float GapUnder(void* self, const float* lo, const float* hi, float depth, void** what = nullptr)
{
    float best = 1e9f;
    const float mx = 0.5f * (lo[0] + hi[0]), my = 0.5f * (lo[1] + hi[1]), ex = 0.35f * (hi[0] - lo[0]), ey = 0.35f * (hi[1] - lo[1]);
    const float up = std::min(20.f, 0.5f * (hi[2] - lo[2]));
    const float pts[5][2] = {{mx, my}, {mx - ex, my - ey}, {mx + ex, my - ey}, {mx - ex, my + ey}, {mx + ex, my + ey}};
    for (const auto& q : pts)
    {
        float from[3] = {q[0], q[1], lo[2] + up}, to[3] = {q[0], q[1], lo[2] - depth};
        for (int t = 0; t < 5 && from[2] > to[2] + 1.f; ++t)
        {
            void* coll = nullptr;
            const float f = g::Ray(from, to, 6, &coll);
            if (f >= 1.f)
                break;
            const float z = from[2] + (to[2] - from[2]) * f;
            g_pieceOwners = true;
            void* r = coll ? ((void*(__cdecl*)(void*))0x0062B4E0)(coll) : nullptr;
            g_pieceOwners = false;
            if (r == self || (r && (g::Type(r) == g::kCharacter || g::Type(r) == g::kCreature)))
            {
                from[2] = z - 2.f;
                continue;
            }
            if (lo[2] - z < best)
            {
                best = lo[2] - z;
                if (what)
                    *what = r;
            }
            break;
        }
    }
    return best;
}

// A fixed thing's model path (its base's TESModel: a static's at +0x30, a container's at +0x48, a movable static's and
// furniture's at +0x3C after their names; the path at +4), or "" if it doesn't read as a .nif
inline const char* RestModel(void* base)
{
    size_t at = 0;
    switch (g::Type(base))
    {
    case 0x20: at = 0x34; break;
    case 0x1B: at = 0x4C; break;
    case 0x22:
    case 0x27: at = 0x40; break;
    default: return "";
    }
    auto nif = [&](size_t off) -> const char* {
        const char* p = *(const char**)((char*)base + off);
        if (!p || (uintptr_t)p < 0x10000 || IsBadReadPtr(p, 8))
            return nullptr;
        const size_t n = strnlen(p, 260);
        return n > 4 && n < 260 && _stricmp(p + n - 4, ".nif") == 0 ? p : nullptr;
    };
    if (const char* p = nif(at))
        return p;
    for (size_t off = 0x34; off <= 0x80; off += 4)  // a layout we have wrong (lab): the first .nif path in the form
        if (const char* p = nif(off))
            return p;
    return "";
}

inline bool ThingsOn(void* ref) { return L.restFalls && L.shacks && L.pieces && !g::Interior(g::Cell(ref)); }
inline RestCopy* CopyOf(UInt32 id)
{
    for (RestCopy& rc : g_rest)
        if (rc.id == id)
            return &rc;
    return nullptr;
}

// Q36: has a crate or barrel come apart?
inline bool SmallGone(UInt32 id)
{
    auto it = g_objs.find(id);
    return it != g_objs.end() && it->second.small != nvd::SmallKind::None && it->second.planks && it->second.planks->Standing() == 0;
}

// What a reference is to us (false: nothing we let go), its world box.
bool ThingOf(void* r, Thing& th)
{
    void* base = r && !g_paintIds.count(g::Id(r)) && !(g::Flags(r) & (0x20u | 0x800u)) ? g::Base(r) : nullptr;
    void* root = base ? g::Node(r) : nullptr;
    if (!g::LiveObject(root) || !g::Parent(root))
        return false;
    const uint8_t t = g::Type(base);
    th.id = g::Id(r);
    if (RestItemKind(t))
        th.kind = ThingKind::Item;
    else
    {
        const std::string m = Lower(RestModel(base));
        const bool small = m.rfind("clutter\\", 0) == 0 || m.rfind("furniture\\", 0) == 0 || m.find("\\clutter\\") != std::string::npos ||
                           m.find("\\furniture\\") != std::string::npos;
        if (m.empty())
            return false;
        if (t == 0x20 && ListHas(L.shackModels, m))
            th.kind = ThingKind::Shack;
        else if (t == 0x20 && ListHas(L.rampModels, m))
            th.kind = ThingKind::Ramp;
        else if (t == 0x20 && (ListHas(L.shelfModels, m) || ListHas(L.woodShelfModels, m)))
            th.kind = ThingKind::Shelf;
        else if (t == 0x20 || t == 0x22)
        {
            // not what 1.0 breaks where it stands, nor what is fixed in the ground
            if (!small || ListHas("sign,fence,billboard,barricade,door,pole,wire,rock,road", m))
                return false;
            auto oi = g_objs.find(th.id);
            if (oi != g_objs.end() && oi->second.rec.version > 0 && (oi->second.small == nvd::SmallKind::None || SmallGone(th.id)))
                return false;
            th.kind = t == 0x22 && MovesItself(root) ? ThingKind::Item : ThingKind::Prop;
        }
        else if (t == 0x1B || t == 0x27)  // containers and furniture: never destroyed
            th.kind = ThingKind::Prop;
        else
            return false;
    }
    float lo[3], hi[3];
    if (!WorldBox(root, lo, hi))
        return false;
    for (int k = 0; k < 3; ++k)
    {
        th.box.c[k] = 0.5f * (lo[k] + hi[k]), th.box.h[k] = 0.5f * (hi[k] - lo[k]);
        if (th.kind == ThingKind::Prop && hi[k] - lo[k] > kPropMaxUnits)
            return false;
    }
    th.hours = GameHours();
    return true;
}

// Every such thing whose 3D is loaded in a world box (grown a little) is known from now on.
void NoteThings(const float* lo, const float* hi)
{
    static std::unordered_set<UInt32> seen;
    seen.clear();
    int n = 0;
    for (auto it = g_loaded.rbegin(); it != g_loaded.rend(); ++it)
    {
        const UInt32 id = *it;
        if (!seen.insert(id).second || g_things.count(id) || g_paintIds.count(id))
            continue;
        void* r = g::Ref(id);
        if (!r || !g::Node(r))
            continue;
        const float* p = g::Pos(r);
        bool in = true;
        for (int k = 0; k < 3; ++k)
            in = in && p[k] > lo[k] - 330.f && p[k] < hi[k] + 330.f;
        Thing th;
        if (!in || !ThingOf(r, th))
            continue;
        for (int k = 0; k < 3; ++k)
            in = in && th.box.c[k] + th.box.h[k] > lo[k] - 40.f && th.box.c[k] - th.box.h[k] < hi[k] + 40.f;
        if (in)
            g_things[id] = th, ++n;
    }
    if (n)
        Log("things: %d more known (%zu in all)", n, g_things.size());
}

inline void PushBody(void* body, float kg, const float* v)  // v: m/s
{
    const float k = kg / nvd::kMetresPerUnit;
    const float imp[3] = {v[0] * k, v[1] * k, v[2] * k};
    hk::Activate(body);
    ((void(__thiscall*)(void*, const float*))0x009B0BF0)(body, imp);
}

inline void SpinBody(void* body, const float* w)  // rad/s (bhkRigidBody::SetAngularVelocity)
{
    ((void(__thiscall*)(void*, const float*))0x00561630)(body, w);
}
// Q36: a swing on a metal barrel: thrown along (dirW), tipped over the way it goes. vel m/s, spin rad/s.
constexpr float kBarrelKg = 60.f, kBarrelPushMax = 3.f, kBarrelTip = 1.6f;
inline void BarrelTip(const float* dirW, float damage, float* vel, float* spin)
{
    float d[3] = {dirW[0], dirW[1], 0.f};
    if (d[0] * d[0] + d[1] * d[1] < 1e-4f)
        d[0] = 1;
    nvd::Normalize(d);
    const float v = std::min(kBarrelPushMax, nvd::kSwingKgMsPerHp * damage / kBarrelKg);
    vel[0] = d[0] * v, vel[1] = d[1] * v, vel[2] = 0.35f * v;
    spin[0] = -d[1] * v * kBarrelTip, spin[1] = d[0] * v * kBarrelTip, spin[2] = 0;
}

// A copy of a thing's model as a body, where the thing stands (or at a place: `at`, its model's); the object itself
// hidden, its collision out. vel: units/s or null.
bool DropCopy(Thing& th, void* r, const float* vel, const g::Xf* at, float ownKg = 0, const float* spin = nullptr)
{
    void* root = g::Node(r);
    void* parent = root ? g::Parent(root) : nullptr;
    void* base = g::Base(r);
    if (!g::LiveObject(root) || !parent || !base)
    {
        Log("rest %08X: no 3D to copy", g::Id(r));
        return false;
    }
    const char* model = RestModel(base);
    std::string path = std::string("meshes\\") + model;
    void* vis = *model ? g::LoadNif(path.c_str()) : nullptr;
    if (!vis)
    {
        Log("rest %08X: its model '%s' did not load (base type %02X)", g::Id(r), model, g::Type(base));
        return false;
    }
    hk::StripCollision(vis);
    // (the game's own copy of the model may be an object we have cut: whole again; a barrel's own cut goes on it next)
    g::ForGeometry(vis, [&](void* shape) {
        auto it = g_cutData.find(g::GeomData(shape));
        if (it != g_cutData.end())
            g::SetData(shape, it->second);
    });
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    g::ForGeometryXf(vis, g::Xf(), [&](void* shape, const g::Xf& toRoot) {
        nvd::Mesh m;
        if (g::ReadMesh(shape, toRoot, m))
            for (const nvd::Vtx& v : m.v)
                for (int k = 0; k < 3; ++k)
                    lo[k] = std::min(lo[k], v.p[k]), hi[k] = std::max(hi[k], v.p[k]);
    });
    if (lo[0] > hi[0])
    {
        g::DecRef(vis);
        return false;
    }
    g::Xf c;
    float h[3], back[3];
    for (int k = 0; k < 3; ++k)
        c.t[k] = 0.5f * (lo[k] + hi[k]), h[k] = std::max(2.f, 0.5f * (hi[k] - lo[k])), back[k] = -c.t[k];
    g::Xf w = (at ? *at : g::World(root)).After(c);
    const float s = w.s;
    // not begun in the ground (as SpawnBoard): its lowest corners' ground, lifted clear of it
    float lift = 0;
    for (int q = 0; q < 8; ++q)
    {
        const float l[3] = {q & 1 ? h[0] : -h[0], q & 2 ? h[1] : -h[1], q & 4 ? h[2] : -h[2]};
        float p[3], land;
        w.Apply(l, p);
        if (g::LandZ(g::Cell(r), p[0], p[1], p[2], land) && land > p[2] - 0.5f && land - p[2] < L.groundLiftMax)
            lift = std::max(lift, land + 0.5f - p[2]);
    }
    w.t[2] += lift;
    void* node = NewFade(r);
    g::SetLocal(node, g::World(parent).Inverse().After(w));
    hk::SetPos(vis, back);
    hk::Attach(node, vis);
    g::DecRef(vis);
    float hw[3] = {std::max(1.5f, h[0] * 0.97f) * s, std::max(1.5f, h[1] * 0.97f) * s, std::max(h[2] * 0.97f, kBoardMinHalf) * s};
    const float m3 = 8.f * h[0] * h[1] * h[2] * s * s * s * nvd::kMetresPerUnit * nvd::kMetresPerUnit * nvd::kMetresPerUnit;
    const float kg = ownKg > 0 ? ownKg : std::min(kPropMaxKg, std::max(kPropMinKg, m3 * (th.kind == ThingKind::Shelf ? 45.f : kPropKgM3)));
    void* body = hk::MakeBody(node, hw, kg, hk::kDynamic, hk::kLayerClutter, spin, vel, true,
                              th.kind == ThingKind::Shelf ? kSheetHavok : (UInt32)std::max(0, HavokByName(Lower(model))));
    g::IncRef(node);
    hk::Attach(parent, node);
    ((void(__thiscall*)(void*))0x00A5A040)(node);
    ((void(__cdecl*)(void*, bool, bool))0x00B57E30)(node, false, false);
    const NewPiece fresh(node);  // until it is in g_rest, below
    if (!hk::AddToWorld(r, node))
    {
        Log("rest %08X: its copy did not go into the world", g::Id(r));
        hk::Detach(parent, node);
        g::DecRef(node);
        return false;
    }
    hk::Activate(body);
    if (spin)
        SpinBody(body, spin);  // (again in the world, as SpawnBoard's)
    *(UInt32*)((char*)root + 0x30) |= 1;  // NiAVObject flags: app-culled (hidden)
    hk::CollisionOut(root, true);
    g_rest.push_back({g::Id(r), parent, node, body, vis, {h[0] * s, h[1] * s, h[2] * s}, kg, {w.t[0], w.t[1], w.t[2]}, 0, 0});
    th.down = th.copied = th.hidden = true, th.lost = false;
    th.at = w.After(c.Inverse());
    ++g_restCopies;
    Log("rest %08X (%s): %s, %.0f x %.0f x %.0f units, %.1f kg", g::Id(r), model, at ? "back where it lay" : "let go", h[0] * 2 * s,
        h[1] * 2 * s, h[2] * 2 * s, kg);
    return true;
}

// Angles (radians, as a reference stores them) of a rotation, the game's way: R = Rx(-x) Ry(-y) Rz(-z) read as the
// node's rows (checked in the lab against placed references: nvd angles).
inline void RotAngles(const g::Xf& w, float* a)
{
    const float* r = w.r;
    const float sy = std::max(-1.f, std::min(1.f, r[2]));
    a[1] = std::asin(sy);
    if (std::fabs(sy) < 0.9999f)
        a[0] = std::atan2(-r[5], r[8]), a[2] = std::atan2(-r[1], r[0]);
    else
        a[0] = std::atan2(r[7], r[4]), a[2] = 0;
    for (int k = 0; k < 3; ++k)
        a[k] = -a[k];
}

inline nvd::OBox ToWorldBox(const nvd::OBox& b, const g::Xf& w)
{
    nvd::OBox o;
    w.Apply(b.c, o.c);
    for (int k = 0; k < 3; ++k)
    {
        w.Rotate(b.a[k], o.a[k]);
        nvd::Normalize(o.a[k]);
        o.h[k] = b.h[k] * w.s;
    }
    return o;
}

// All of a planks object comes down at its next rebuild (core/planks.h PlankStep).
inline void ReleaseObj(Obj& o, const char* why)
{
    if (!o.planks || o.planks->restGone || o.planks->release || o.planks->Standing() == 0)
        return;
    o.planks->release = true;
    ++o.rec.version;
    ++g_restLetGo;
    Log("things: %08X comes down whole: %s", o.id, why);
}

// The RVs under a shack, found once by their boxes as placed. (Not their panels: an RV nobody hit has no record, and
// making one takes about 100 ms, a shack's 30: the lab, 22 Dec, 340 ms in one frame.)
std::vector<Holder>& HeldBy(const Thing& th)
{
    auto had = g_heldBy.find(th.id);
    if (had != g_heldBy.end())
        return had->second;
    std::vector<Holder>& out = g_heldBy[th.id];
    std::unordered_set<UInt32> seen;
    for (auto it = g_loaded.rbegin(); it != g_loaded.rend(); ++it)
    {
        void* v = seen.insert(*it).second ? g::Ref(*it) : nullptr;
        if (!v || !g::Node(v) || !g::Base(v) || g::Type(g::Base(v)) != g::kStatic)
            continue;
        const float* p = g::Pos(v);
        float lo[3], hi[3];
        if (std::hypot(p[0] - th.box.c[0], p[1] - th.box.c[1]) > 1200.f || !ListHas(L.rvModels, Lower(g::Model(g::Base(v)))) ||
            !WorldBox(g::Node(v), lo, hi))
            continue;
        const float x = std::min(hi[0], th.box.c[0] + th.box.h[0]) - std::max(lo[0], th.box.c[0] - th.box.h[0]);
        const float y = std::min(hi[1], th.box.c[1] + th.box.h[1]) - std::max(lo[1], th.box.c[1] - th.box.h[1]);
        const float under = th.box.c[2] - th.box.h[2];  // its underside: the RV's roof reaches it
        if (x > 40.f && y > 40.f && hi[2] > under - 14.f && lo[2] < under)
            out.push_back({*it, x * y, {}, false});
    }
    Log("things: shack %08X stands on %u RVs", th.id, (unsigned)out.size());
    return out;
}

// Is a shack still held up: the share of what is under it that stands.
bool ShackHeld(const Thing& th)
{
    float all = 0, up = 0;
    for (Holder& h : HeldBy(th))
    {
        all += h.share;
        auto it = g_objs.find(h.rv);
        const nvd::Planks* pl = it == g_objs.end() ? nullptr : it->second.planks.get();
        void* v = g::Ref(h.rv);
        if (!pl || !v || !g::Node(v))
        {
            up += h.share;
            continue;
        }
        if (!h.read)
        {
            h.read = true;
            const g::Xf w = g::World(g::Node(v));
            for (size_t b = 0; b < pl->planks.size(); ++b)
                if (nvd::BoxesOverlap(ToWorldBox(nvd::SkinOf(pl->planks[b], pl->planks[b]), w), th.box, 14.f))
                    h.panels.push_back((int)b);
        }
        if (h.panels.empty())  // (only their boxes meet: it holds nothing)
        {
            all -= h.share;
            continue;
        }
        std::vector<uint8_t> stands(pl->planks.size(), 0);
        for (const nvd::BoardPiece& p : pl->pieces)
            stands[(size_t)p.board] |= !p.fallen;
        up += h.share * (float)std::count_if(h.panels.begin(), h.panels.end(), [&](int b) { return stands[(size_t)b] != 0; }) / (float)h.panels.size();
    }
    if (all > 0 && up < kShackHeld * all)
        Log("things: shack %08X: %.0f%% of what held it is left", th.id, 100.0 * up / all);
    return all <= 0 || up >= kShackHeld * all;
}

struct DropDue
{
    UInt32 id;
    float vel[3];  // units/s
    float kg = 0, spin[3] = {0, 0, 0};  // Q36: as ThingDue's
};
std::vector<DropDue> g_drops;  // copies to make
constexpr double kDropMs = 3.0;  // a frame, at least one

// One thing lets go.
bool LetGo(Thing& th, const float* vel, float kg = 0, const float* spin = nullptr)
{
    void* r = g::Ref(th.id);
    if (!r || th.down || !g::Node(r) || SmallGone(th.id))
        return false;
    if (th.kind == ThingKind::Item)
    {
        g_restWoken += (UInt32)(WakeBodies(g::Node(r)) > 0);
        return false;
    }
    if (th.kind != ThingKind::Prop)
    {
        if (th.kind == ThingKind::Shack && ShackHeld(th))
            return false;
        Obj* o = th.kind == ThingKind::Shelf ? Find(r, -1, false) : Find(r, -1, true);
        const bool pieces = o && o->planks && (th.kind != ThingKind::Shelf || o->planksFell || o->rec.version > 0);
        if (th.kind == ThingKind::Shack && !pieces)
            return false;
        if (pieces)
        {
            th.down = true;
            ReleaseObj(*Find(r, -1, false), "what held it is gone");
            return true;
        }
    }
    th.down = true;  // its copy is made in the next frames, a few a frame (RestStep)
    g_drops.push_back({th.id, {vel ? vel[0] : 0.f, vel ? vel[1] : 0.f, vel ? vel[2] : 0.f}, kg,
                       {spin ? spin[0] : 0.f, spin ? spin[1] : 0.f, spin ? spin[2] : 0.f}});
    return true;
}

// Boxes (world) of what just fell: what touched them lets go, then what touched that; bodies near are woken.
void Follow(std::vector<nvd::OBox> fell)
{
    const size_t first = fell.size();
    for (size_t i = 0; i < fell.size() && fell.size() < 400; ++i)
    {
        const nvd::OBox b = fell[i];
        for (auto& kv : g_things)
        {
            Thing& th = kv.second;
            if (th.down || !nvd::BoxesOverlap(b, th.box, th.kind == ThingKind::Item ? 40.f : th.kind == ThingKind::Shack ? 20.f : 8.f))
                continue;
            if (th.kind == ThingKind::Shack && i >= first)
                continue;  // (asked once per fall)
            if (LetGo(th, nullptr))
                fell.push_back(th.box);
        }
    }
    const float perHk = 1.f / hk::ToHk(1.f);
    auto wake = [&](void* body) {
        float p[3];
        hk::BodyPos(body, p);
        for (const nvd::OBox& b : fell)
        {
            const float d = std::sqrt((p[0] * perHk - b.c[0]) * (p[0] * perHk - b.c[0]) + (p[1] * perHk - b.c[1]) * (p[1] * perHk - b.c[1]) +
                                      (p[2] * perHk - b.c[2]) * (p[2] * perHk - b.c[2]));
            if (d < b.h[0] + b.h[1] + b.h[2] + 120.f)
            {
                hk::Activate(body);
                return;
            }
        }
    };
    for (const RestCopy& rc : g_rest)
        if (hk::HavokOf(rc.body))
            wake(rc.body);
    for (const LivePiece& lp : g_live)
        if (HangOn(lp.id) == lp.parent && hk::HavokOf(lp.body))
            wake(lp.body);
}

// After pieces of an RV, a shack, a ramp or a shelf fell (or were blown to nothing).
void DropResting(Obj& o, void* ref, void* root)
{
    NVD_PERF("things fall");
    if (!o.planks || !ThingsOn(ref))
        return;
    const double t0 = NowMs();
    std::vector<uint8_t>& did = g_fell[o.id];
    const nvd::Planks& pl = *o.planks;
    if (did.empty())
    {
        const float lo[3] = {o.center[0] - o.radius, o.center[1] - o.radius, o.center[2] - o.radius};
        const float hi[3] = {o.center[0] + o.radius, o.center[1] + o.radius, o.center[2] + o.radius};
        NoteThings(lo, hi);
    }
    did.resize(std::max(did.size(), pl.pieces.size()), 0);
    const g::Xf w = g::World(root);
    std::vector<nvd::OBox> fell;
    for (size_t i = 0; i < pl.pieces.size(); ++i)
    {
        const nvd::BoardPiece& P = pl.pieces[i];
        if (!P.fallen || did[i])
            continue;
        did[i] = 1;
        const nvd::Board& B = pl.planks[(size_t)P.board];
        fell.push_back(ToWorldBox(P.cells.empty() ? nvd::SkinOf(B, B) : nvd::SkinOf(B, nvd::PieceBounds(B, P)), w));
    }
    if (fell.empty())
        return;
    const size_t n = fell.size();
    Follow(fell);
    const double ms = NowMs() - t0;
    g_restMsMax = std::max(g_restMsMax, ms);
    if (ms > 3.0)
        Log("things: %u fallen pieces followed in %.1f ms", (unsigned)n, ms);
}

// What a blow or a blast does to a thing waits for the frame (RestStep): the caller may hold the body.
struct ThingDue
{
    UInt32 id;
    float vel[3];  // m/s
    bool breaks;   // a fallen shelf comes apart
    float kg = 0;                // Q36: its weight when it isn't its box's (a metal barrel, empty)
    float spin[3] = {0, 0, 0};   // Q36: tips it over (rad/s)
};
std::vector<ThingDue> g_due;

// A swing at a thing (OnSwing, before the breakable objects). True: it was one, and took it.
bool ThingOnSwing(void* ref, const float* dirW, float damage)
{
    if (!ThingsOn(ref))
        return false;
    const UInt32 id = g::Id(ref);
    const RestCopy* rc = CopyOf(id);
    auto it = g_things.find(id);
    if (it == g_things.end())
    {
        Thing th;
        if (!ThingOf(ref, th) || th.kind != ThingKind::Prop)
            return false;
        it = g_things.emplace(id, th).first;
    }
    Thing& th = it->second;
    if (!rc && (th.down || th.kind != ThingKind::Prop))
        return false;  // a shelf or a ramp standing: its pieces take it
    const float m3 = 8.f * th.box.h[0] * th.box.h[1] * th.box.h[2] * nvd::kMetresPerUnit * nvd::kMetresPerUnit * nvd::kMetresPerUnit;
    const float kg = rc ? rc->kg : std::min(kPropMaxKg, std::max(kPropMinKg, m3 * kPropKgM3));
    float d[3] = {dirW[0], dirW[1], std::max(0.35f, dirW[2])};
    nvd::Normalize(d);
    const float v = std::min(kPropThrowMax, nvd::kSwingKgMsPerHp * damage / kg);
    if (SmallRef(ref) == nvd::SmallKind::MetalBarrel)
    {
        // Q36: an empty barrel, struck high up: it goes over
        ThingDue due = {id, {0, 0, 0}, false, kBarrelKg};
        BarrelTip(dirW, damage, due.vel, due.spin);
        g_due.push_back(due);
        return true;
    }
    g_due.push_back({id, {d[0] * v, d[1] * v, d[2] * v}, th.kind == ThingKind::Shelf && damage * L.plankRules.meleeMul >= kShelfBreaks * Tough(kTShacks)});
    return true;
}
void* CopyNode(UInt32 id)
{
    const RestCopy* rc = g_rest.empty() ? nullptr : CopyOf(id);
    return rc ? rc->node : nullptr;
}
void* At3D(void* ref)
{
    const RestCopy* rc = g_rest.empty() ? nullptr : CopyOf(g::Id(ref));
    return rc && SmallRef(ref) != nvd::SmallKind::None ? rc->vis : g::Node(ref);
}
bool Moves(const Obj& o, void*)
{
    if (o.small == nvd::SmallKind::None)
        return false;
    auto it = g_things.find(o.id);
    return o.movable || (it != g_things.end() && it->second.hidden);
}
// Its copy came apart: the copy goes, what it was stays hidden until a load.
void CopyGone(Obj& o)
{
    for (size_t i = 0; i < g_rest.size(); ++i)
        if (g_rest[i].id == o.id)
        {
            Unhang(g_rest[i].node);
            g_rest.erase(g_rest.begin() + (long)i);
            g_things[o.id].copied = false;
            o.root = o.collisionOut = nullptr;  // (they were the copy's)
            break;
        }
}
// A swing pushes a metal barrel over (one that stands still in the level as a copy, as other props), and whatever lies
// about as a copy already.
void SmallPush(void* ref, nvd::SmallKind kind, const float* dirW, float damage)
{
    const UInt32 id = g::Id(ref);
    if (SmallGone(id))
        return;
    void* base = g::Base(ref);
    if (base && g::Type(base) != g::kStatic)
    {
        if (kind != nvd::SmallKind::MetalBarrel)
            return;
        float vel[3], spin[3];
        BarrelTip(dirW, damage, vel, spin);
        ForBodies(g::Node(ref), [&](void* body) { PushBody(body, kBarrelKg, vel), SpinBody(body, spin); });
    }
    else if (kind == nvd::SmallKind::MetalBarrel || CopyOf(id))
        ThingOnSwing(ref, dirW, damage);
}
// Q36: the game's explosions don't ask for chain-link (its collision is on the layer rounds and blasts pass): ours do.
void BlastFences(void* explosion)
{
    NVD_PERF("blast fences");
    if (!explosion || g_fences.empty())
        return;
    const float* at = g::Pos(explosion);
    auto it = g_expl.find(g::Base(explosion));
    if (it == g_expl.end() || it->second <= 0)
        return;
    const float reach = nvd::OpensWithin(it->second, 100.f * std::min(1.f, Tough(kTChain))) * nvd::kUnitsPerM;
    for (UInt32 id : std::vector<UInt32>(g_fences))
    {
        void* r = g::Ref(id);
        void* node = r ? g::Node(r) : nullptr;
        const float* sph = g::LiveObject(node) ? *(const float* const*)((const char*)node + 0x20) : nullptr;  // its bounding sphere
        if (!sph || (*(UInt32*)((char*)node + 0x30) & 1))
            continue;
        const float d[3] = {sph[0] - at[0], sph[1] - at[1], sph[2] - at[2]};
        if (std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) < sph[3] + reach)
            OnBlast(r, explosion);
    }
}
// Is this thing out as a copy: hits on it aren't hits on the object where it was placed.
bool ThingCopied(void* ref) { return !g_rest.empty() && CopyOf(g::Id(ref)) != nullptr; }

// A blast: what is loose is thrown away from it (as PushPieces), what stands lets go and is thrown.
void RestBlast(const float* at, float kg, float reachM)
{
    if (!ThingsOn(g::Player()))
        return;
    const float R = reachM / nvd::kMetresPerUnit;
    const float lo[3] = {at[0] - R, at[1] - R, at[2] - R}, hi[3] = {at[0] + R, at[1] + R, at[2] + R};
    NoteThings(lo, hi);
    for (auto& kv : g_things)
    {
        Thing& th = kv.second;
        const RestCopy* rc = th.copied ? CopyOf(th.id) : nullptr;
        if (!rc && th.kind == ThingKind::Prop && !th.down)  // Q36: a crate comes apart where it stands
            if (const nvd::SmallKind kind = SmallRef(g::Ref(th.id)); kind != nvd::SmallKind::None && kind != nvd::SmallKind::MetalBarrel)
                continue;
        if (th.kind == ThingKind::Item || (!rc && (th.down || th.kind != ThingKind::Prop)))
            continue;
        const float* c = rc ? rc->last : th.box.c;
        float d[3] = {c[0] - at[0], c[1] - at[1], c[2] - at[2]};
        const float len = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])), rM = len * nvd::kMetresPerUnit;
        if (rM > reachM)
            continue;
        const float w = rc ? rc->kg : 20.f;
        const float v = std::min(0.7f * kBlastMaxSpeed, kBlastPush * kg / std::max(0.25f, rM * rM) / w);
        float dir[3] = {d[0] / len, d[1] / len, std::max(0.2f, d[2] / len + 0.5f)};
        nvd::Normalize(dir);
        g_due.push_back({th.id, {dir[0] * v, dir[1] * v, dir[2] * v}, th.kind == ThingKind::Shelf && rM < 0.6f * reachM});
    }
}

// A big creature's swing or stride (FlingPieces, ShovePieces): props and shelves in its way go aside.
void ThingsAside(const float* at, const float* dir, float len, float r, float tall, float speed)
{
    if (!ThingsOn(g::Player()))
        return;
    const double now = NowMs();
    static double noted = -1e9;
    if (now - noted > 1000.0)
    {
        noted = now;
        const float R = len + r;
        const float lo[3] = {at[0] - R, at[1] - R, at[2] - 40.f}, hi[3] = {at[0] + R, at[1] + R, at[2] + tall};
        NoteThings(lo, hi);
    }
    for (auto& kv : g_things)
    {
        Thing& th = kv.second;
        RestCopy* rc = th.copied ? CopyOf(th.id) : nullptr;
        if (rc ? now - rc->hitAt < 400.0 : th.down || (th.kind != ThingKind::Prop && th.kind != ThingKind::Shelf))
            continue;
        const float* c = rc ? rc->last : th.box.c;
        const float dx = c[0] - at[0], dy = c[1] - at[1], dz = c[2] - at[2];
        const float big = rc ? std::max(rc->h[0], rc->h[1]) : std::max(th.box.h[0], th.box.h[1]);
        const float ahead = dx * dir[0] + dy * dir[1], side = dx * dir[1] - dy * dir[0];
        if (ahead < -0.5f * r - 0.5f * big || ahead > len + 0.6f * big || std::fabs(side) > r + 0.7f * big || dz < -20.f || dz > tall)
            continue;
        const float to = side >= 0 ? speed : -speed;
        if (rc)
            rc->hitAt = now;
        g_due.push_back({th.id, {dir[1] * to + dir[0] * 0.8f, -dir[0] * to + dir[1] * 0.8f, 0.35f * speed}, false});
    }
}

// A fallen shelf comes apart where it lies: each of its pieces a body of its own.
void BreakShelf(size_t i, const float* v)
{
    const RestCopy rc = g_rest[i];
    void* r = g::Ref(rc.id);
    Obj* o = r ? Find(r, -1, true) : nullptr;
    if (!o || !o->planks || !o->planks->mesh)
    {
        PushBody(rc.body, rc.kg, v);
        return;
    }
    const g::Xf objLocal = g::World(rc.parent).Inverse().After(g::World(rc.vis));
    Unhang(rc.node);
    g_rest.erase(g_rest.begin() + (long)i);
    g_things[rc.id].copied = false;
    nvd::Planks& pl = *o->planks;
    const float vel[3] = {v[0] / nvd::kMetresPerUnit, v[1] / nvd::kMetresPerUnit, v[2] / nvd::kMetresPerUnit};
    int n = 0;
    std::vector<uint8_t>& did = g_fell[rc.id];
    did.resize(pl.pieces.size(), 1);
    for (size_t k = 0; k < pl.pieces.size(); ++k)
    {
        did[k] = 1;
        if (pl.pieces[k].fallen)
            continue;
        const nvd::Loose lo = nvd::MakeLoose(pl.planks[(size_t)pl.pieces[k].board], pl.pieces[k]);
        std::vector<g::Prepared> meshes;
        const std::vector<Piece>& shapes = ModelOf(o->model).pieces;
        for (size_t s = 0; s < shapes.size(); ++s)
            meshes.push_back(PreparePiece(nvd::LooseMesh(lo, *pl.mesh, s, L.rims, L.ragged), shapes[s]));
        PieceVis pv = MakeVis(ModelOf(o->model), meshes);
        n += SpawnBoard(*o, r, rc.parent, objLocal, lo, pv, vel) != nullptr;
        pl.pieces[k].fallen = true;
        nvd::LeaveBoard(pl, (int)k);
    }
    o->planksFell = true;
    ++o->rec.version;
    ++g_restBroken;
    Log("rest %08X: the shelf comes apart: %d pieces", rc.id, n);
}

// Each frame: what is due; the copies' nodes follow their bodies; a copy whose cell went is made again when it is back.
void RestStep()
{
    NVD_PERF("things step");
    if (!g_due.empty())
    {
        std::vector<ThingDue> due;
        due.swap(g_due);
        for (const ThingDue& d : due)
        {
            auto it = g_things.find(d.id);
            if (it == g_things.end())
                continue;
            size_t i = 0;
            while (i < g_rest.size() && g_rest[i].id != d.id)
                ++i;
            if (i < g_rest.size())
            {
                if (HangOn(d.id) != g_rest[i].parent || !hk::HavokOf(g_rest[i].body))
                    continue;
                ++g_restPushed;
                if (d.breaks)
                    BreakShelf(i, d.vel);
                else
                {
                    PushBody(g_rest[i].body, g_rest[i].kg, d.vel);
                    if (d.kg > 0)
                        SpinBody(g_rest[i].body, d.spin);
                }
                continue;
            }
            const float vel[3] = {d.vel[0] / nvd::kMetresPerUnit, d.vel[1] / nvd::kMetresPerUnit, d.vel[2] / nvd::kMetresPerUnit};
            if (LetGo(it->second, vel, d.kg, d.spin))
                ++g_restPushed, Follow({it->second.box});
        }
    }
    const double d0 = NowMs();
    size_t made = 0;
    while (made < g_drops.size() && (made == 0 || NowMs() - d0 < kDropMs))
    {
        const DropDue d = g_drops[made++];
        auto it = g_things.find(d.id);
        void* r = it == g_things.end() ? nullptr : g::Ref(d.id);
        if (r && !it->second.copied && !DropCopy(it->second, r, d.vel, nullptr, d.kg, d.kg > 0 ? d.spin : nullptr))
            ++g_restFails;
    }
    g_drops.erase(g_drops.begin(), g_drops.begin() + (long)made);
    static UInt32 turn = 0;
    if (++turn % 15 == 0 && !g_things.empty())
    {
        const float now = GameHours();
        for (auto it = g_things.begin(); it != g_things.end();)
        {
            Thing& th = it->second;
            void* r = g::Ref(th.id);
            void* root = r ? g::Node(r) : nullptr;
            const bool here = g::LiveObject(root) && g::Parent(root);
            if (here && now - th.hours > ResetHours())
            {
                it = g_things.erase(it);  // away longer than the game keeps a cell: it is where it was placed again
                continue;
            }
            if (here)
                th.hours = now;
            if (here && th.lost)
            {
                const g::Xf at = th.at;
                if (!DropCopy(th, r, nullptr, &at))
                    ++g_restFails;  // still lost: asked again (the thing itself is hidden, a container with what it holds)
            }
            ++it;
        }
    }
    const float perHk = 1.f / hk::ToHk(1.f);
    for (size_t i = 0; i < g_rest.size();)
    {
        RestCopy& rc = g_rest[i];
        Thing& th = g_things[rc.id];
        if (void* now = HangOn(rc.id); now && now != rc.parent && g::Parent(rc.node) == rc.parent && hk::HavokOf(rc.body))
        {
            hk::Detach(rc.parent, rc.node);  // as SyncPieces: its object went to another cell's node
            hk::Attach(now, rc.node);
            rc.parent = now;
        }
        if (HangOn(rc.id) != rc.parent || g::Parent(rc.node) != rc.parent || !hk::HavokOf(rc.body))
        {
            Log("rest %08X: its cell's 3D went; it lay at %.0f %.0f %.0f", rc.id, rc.last[0], rc.last[1], rc.last[2]);
            th.lost = true;
            Unhang(rc.node);  // Q33: off whatever it still hangs on
            g_rest.erase(g_rest.begin() + (long)i);
            continue;
        }
        float p[3], q[4];
        hk::BodyPos(rc.body, p);
        hk::BodyRot(rc.body, q);
        g::Xf w;
        hk::QuatRows(q, w.r);
        for (int k = 0; k < 3; ++k)
            w.t[k] = p[k] * perHk;
        w.s = g::Local(rc.node).s * g::World(rc.parent).s;
        const float d = std::sqrt((w.t[0] - rc.last[0]) * (w.t[0] - rc.last[0]) + (w.t[1] - rc.last[1]) * (w.t[1] - rc.last[1]) +
                                  (w.t[2] - rc.last[2]) * (w.t[2] - rc.last[2]));
        std::copy(w.t, w.t + 3, rc.last);
        const float now[7] = {p[0], p[1], p[2], q[0], q[1], q[2], q[3]};
        if (rc.wasOn != rc.parent || std::memcmp(now, rc.was, sizeof now))  // 22 Dec: as SyncPieces: left alone while it lies still
        {
            std::memcpy(rc.was, now, sizeof now), rc.wasOn = rc.parent;
            g::SetLocal(rc.node, g::World(rc.parent).Inverse().After(w));
            hk::Update(rc.node);
            th.at = g::World(rc.vis);
        }
        rc.still = d < 0.4f ? rc.still + 1 : 0;
        if (rc.still == 90)
        {
            ++g_restSettled;
            Log("rest %08X: lies still after %d frames at %.0f %.0f %.0f", rc.id, rc.frames, w.t[0], w.t[1], w.t[2]);
        }
        // (never lost under the ground: a container keeps what it holds)
        float land;
        if (++rc.frames % 60 == 0 && g::LandZ(g::Cell(g::Ref(rc.id)), w.t[0], w.t[1], w.t[2], land) && land > w.t[2] + 150.f && land < w.t[2] + 20000.f)
        {
            g::Xf at = th.at;
            at.t[2] += land - w.t[2] + rc.h[0] + rc.h[1] + rc.h[2];
            Log("rest %08X: %.0f units under the ground: put back on it", rc.id, land - w.t[2]);
            Unhang(rc.node);
            g_rest.erase(g_rest.begin() + (long)i);
            void* r = g::Ref(th.id);
            if (!DropCopy(th, r, nullptr, &at))
                th.at = at, th.lost = true, ++g_restFails;  // made again in the next frames
            continue;
        }
        ++i;
    }
}
int RestMoving()
{
    int n = 0;
    for (const RestCopy& rc : g_rest)
        n += rc.still < 90;
    return n;
}

// A load or the main menu: every thing is what the game says it is.
void ClearThings()
{
    for (const RestCopy& rc : g_rest)
        Unhang(rc.node);
    for (const auto& kv : g_things)
    {
        void* r = kv.second.hidden ? g::Ref(kv.first) : nullptr;  // (a shelf that came apart too: it has no copy)
        void* root = r ? g::Node(r) : nullptr;
        if (g::LiveObject(root) && g::Parent(root) && (*(UInt32*)((char*)root + 0x30) & 1u))
        {
            *(UInt32*)((char*)root + 0x30) &= ~1u;
            hk::AddToWorld(r, root);
        }
    }
    g_rest.clear(), g_things.clear(), g_fell.clear(), g_due.clear(), g_drops.clear(), g_heldBy.clear();
}

bool IsRestNode(void* n)
{
    for (const RestCopy& rc : g_rest)
        if (rc.node == n)
            return true;
    return false;
}

// The game is about to take an object's 3D away (its Set3D 0x005702E0 with none: a cell unloading, a disable, the object's
// end). Its loose pieces and its copy leave the Havok world first. Their fade nodes name the object (NewFade), and until 22 Dec
// they stayed in the world until the next frame of ours: an area change with a pile still sliding, the object (a placed one)
// deleted, and Havok's contact listener (0x00623CB0, through 0x0056F930) read the freed object: a crash (lab_planks, "doors").
UInt32 g_unloadPieces = 0, g_unloadCopies = 0, g_unloadOff = 0;
unsigned long g_loopThread = 0;  // the game's loop (Frame)
void OnUnload3D(void* ref)
{
#ifdef NVD_TESTBUS
    g_wentAway.push_back({ref, g::Id(ref), g_frame, g::Model(g::Base(ref))});
    if (g_wentAway.size() > 6000)
        g_wentAway.pop_front();
#endif
    if (g_live.empty() && g_rest.empty())
        return;
    const UInt32 id = g::Id(ref);
    const bool here = GetCurrentThreadId() == g_loopThread;
    for (auto it = g_live.begin(); it != g_live.end();)
    {
        if (it->id != id)
        {
            ++it;
            continue;
        }
        if (!here)  // (not seen so far; our lists are the loop's: only the name goes)
        {
            if (L.loose && it->loose)
                *(void**)((char*)it->node + 0xCC) = nullptr;
            ++g_unloadOff, ++it;
            continue;
        }
        RemovePiece(*it);
        it = g_live.erase(it);
        ++g_unloadPieces;
    }
    for (size_t i = 0; i < g_rest.size();)
    {
        if (g_rest[i].id != id)
        {
            ++i;
            continue;
        }
        if (!here)
        {
            *(void**)((char*)g_rest[i].node + 0xCC) = nullptr;
            ++g_unloadOff, ++i;
            continue;
        }
        g_things[id].lost = true;  // made again where it lay when its 3D is back (RestStep)
        Unhang(g_rest[i].node);
        g_rest.erase(g_rest.begin() + (long)i);
        ++g_unloadCopies;
    }
}
