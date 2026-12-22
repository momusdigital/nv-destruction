// Q35 (22 Dec 2026): graffiti, posters and flat signs laid on an RV, a bus, a wall of sheets or a shack go with the panel
// under them (core/paint.h has the why and the cutting). Included inside namespace dmg, after NewShape.
//
// Found when the object is first broken: every static in reach whose surface lies on its boards. The reference is never
// moved or hidden; its shapes get a cut mesh on a new shape as a broken object's do (g_cutData keeps the original), so a load
// or a cell reset shows it whole. A fallen piece takes a copy of its share along (PaintOnPiece, from SpawnBoard).

struct PaintShape
{
    nvd::Paint paint;
    uint16_t flags = 0;
    void* original = nullptr;
    void* written = nullptr;
};
struct PaintRef
{
    UInt32 id = 0;
    std::vector<PaintShape> shapes;  // in the walk's order
    uint64_t sig = 0;
    void* root = nullptr;     // the 3D it was last written on
    bool body = false;        // it has collision of its own
    void* bodyOut = nullptr;  // taken out of the world on this 3D
};
struct PaintOn
{
    std::vector<PaintRef> refs;
};
std::unordered_map<UInt32, PaintOn> g_paint;  // per broken object (an entry: looked for)
std::vector<UInt32> g_paintDue;               // objects whose paint's 3D came back
UInt32 g_paintFound = 0, g_paintWrites = 0, g_paintFell = 0;

inline bool PaintName(const std::string& m)
{
    return ListHas("graffiti,decal,poster,stain,wallpaper,signnv\\,\\nvsign", m);
}

// Every static that lies on o's boards, taken in (once per object).
void FindPaint(Obj& o, void* ref, void* root)
{
    const double t0 = NowMs();
    PaintOn& po = g_paint[o.id];
    const g::Xf inv = g::World(root).Inverse();
    std::unordered_set<UInt32> seen;
    int looked = 0;
    for (auto it = g_loaded.rbegin(); it != g_loaded.rend(); ++it)
    {
        const UInt32 id = *it;
        if (id == o.id || !seen.insert(id).second || g_paintIds.count(id))
            continue;
        void* r = g::Ref(id);
        void* node = r && !(g::Flags(r) & (0x20u | 0x800u)) ? g::Node(r) : nullptr;
        if (!node)
            continue;
        const float* p = g::Pos(r);
        const float reach = o.radius + 400.f;
        if (std::fabs(p[0] - o.center[0]) > reach || std::fabs(p[1] - o.center[1]) > reach || std::fabs(p[2] - o.center[2]) > reach)
            continue;
        void* base = g::Base(r);
        if (!base || g::Type(base) != 0x20 || !g::LiveObject(node) || !g::Parent(node))
            continue;
        const std::string m = Lower(RestModel(base));
        if (m.empty() || ListHas(L.rvModels, m) || ListHas(L.shackModels, m) || ListHas(L.rampModels, m) || ListHas(L.shelfModels, m) ||
            ListHas(L.woodShelfModels, m) || ListHas(L.plankModels, m))
            continue;
        auto oi = g_objs.find(id);
        if (oi != g_objs.end() && oi->second.rec.version > 0)
            continue;
        auto ti = g_things.find(id);
        if (ti != g_things.end() && ti->second.down)
            continue;
        ++looked;
        PaintRef pr;
        pr.id = id;
        float share = 0, area = 0, thick = 0;
        bool readable = true;
        size_t verts = 0;
        g::ForGeometryXf(node, inv.After(g::World(node)), [&](void* shape, const g::Xf& toRoot) {
            PaintShape ps;
            nvd::Mesh mesh;
            verts += g::Info(shape).verts;
            if (!readable || verts > 6000 || !g::ReadMesh(shape, toRoot, mesh))
            {
                readable = false;
                return;
            }
            float n[3], a = 0;
            for (size_t t = 0; t + 2 < mesh.idx.size(); t += 3)
                a += nvd::paint_detail::Area(mesh.v[mesh.idx[t]], mesh.v[mesh.idx[t + 1]], mesh.v[mesh.idx[t + 2]], n);
            ps.flags = g::Info(shape).flags;
            ps.paint = nvd::StickPaint(mesh, o.planks->planks);
            share += ps.paint.share * a, area += a, thick = std::max(thick, ps.paint.thick);
            pr.shapes.push_back(std::move(ps));
        });
        if (!readable || area <= 0 || share < nvd::kPaintShare * area || (thick > nvd::kPaintThick && !PaintName(m)))
            continue;
        ForBodies(node, [&](void*) { pr.body = true; });
        Log("paint %08X (%s) lies on %08X: %.0f%% of it on its panels, %.1f units thick%s", id, m.c_str(), o.id, 100.f * share / area, thick,
            pr.body ? ", with collision" : "");
        g_paintIds[id] = o.id;
        g_things.erase(id);
        ++g_paintFound;
        po.refs.push_back(std::move(pr));
    }
    const double ms = NowMs() - t0;
    if (!po.refs.empty() || ms > 3.0)
        Log("paint: %u on %08X, %d looked at in %.1f ms", (unsigned)po.refs.size(), o.id, looked, ms);
}

// A paint reference's shapes as its object's boards stand now.
void WritePaint(Obj& o, PaintRef& pr)
{
    void* r = g::Ref(pr.id);
    void* node = r ? g::Node(r) : nullptr;
    if (!g::LiveObject(node) || !g::Parent(node))
        return;
    uint64_t sig = 1469598103934665603ull;
    auto mix = [&](uint64_t x) { sig = (sig ^ x) * 1099511628211ull; };
    for (size_t b = 0; b < o.planks->planks.size(); ++b)
    {
        bool mine = false;
        for (const PaintShape& ps : pr.shapes)
            mine |= b < ps.paint.local.size() && !ps.paint.local[b].idx.empty();
        const nvd::Board& B = o.planks->planks[b];
        float dent = 0;
        for (const nvd::Dent& d : B.dents)
            dent += std::fabs(d.depth) + d.r;
        if (mine)
            mix(b), mix(B.fallen), mix((uint64_t)B.rec.version), mix(B.dents.size()), mix((uint64_t)(int64_t)(dent * 16.f)), mix((uint64_t)B.rec.OpenCells());
    }
    if (pr.root == node && pr.sig == sig)
        return;
    const g::Xf objInv = g::World(g::Node(g::Ref(o.id))).Inverse();
    std::vector<std::pair<void*, g::Xf>> at;
    g::ForGeometryXf(node, objInv.After(g::World(node)), [&](void* shape, const g::Xf& x) { at.push_back({shape, x}); });
    if (at.size() != pr.shapes.size())
        return;
    float most = 0;
    for (size_t i = 0; i < at.size(); ++i)
    {
        PaintShape& ps = pr.shapes[i];
        float left = 0;
        nvd::Mesh m = nvd::PaintStanding(ps.paint, o.planks->planks, L.ragged, &left);
        most = std::max(most, left);
        const bool gone = m.idx.empty();
        void* shape = at[i].first;
        void* now = g::GeomData(shape);
        if (!ps.original || (ps.written != now && !g_cutData.count(now)))
        {
            ps.original = now;
            g::IncRef(now);
        }
        if (gone)
        {
            float mid[3];
            at[i].second.Apply(std::vector<float>(3, 0.f).data(), mid);
            nvd::Vtx v{};
            std::copy(mid, mid + 3, v.p);
            m.v.assign(3, v), m.idx = {0, 1, 2};
        }
        void* d = NewShape(shape, at[i].second, m, ps.flags, nullptr, gone);
        if (!d)
            continue;
        if (ps.written && g_cutData.erase(ps.written))
            g::DecRef(ps.written);
        ps.written = d;
        g::IncRef(d);
        g_cutData[d] = ps.original;
        ++g_paintWrites;
    }
    if (pr.body && most < 0.5f && pr.bodyOut != node)
        hk::CollisionOut(node, true), pr.bodyOut = node;
    pr.root = node, pr.sig = sig;
}

// After an object's cut went on its 3D.
void SyncPaint(Obj& o, void* ref, void* root)
{
    NVD_PERF("paint");
    if (!L.paint || !o.planks)
        return;
    auto it = g_paint.find(o.id);
    if (it == g_paint.end())
    {
        FindPaint(o, ref, root);
        it = g_paint.find(o.id);
    }
    const double t0 = NowMs();
    for (PaintRef& pr : it->second.refs)
        WritePaint(o, pr);
    if (NowMs() - t0 > 3.0)
        Log("paint: %u on %08X written in %.1f ms", (unsigned)it->second.refs.size(), o.id, NowMs() - t0);
}

// The paint on a fallen piece (or a part of one): a copy of each shape that has some of it, on the piece's model. First: the
// piece is new; else the copies it has are cut again (a hole, core/loose.h).
void PaintOnPiece(const Obj& o, void* vis, const nvd::Loose& lo, bool first)
{
    NVD_PERF("paint");
    auto it = L.paint ? g_paint.find(o.id) : g_paint.end();
    if (it == g_paint.end() || it->second.refs.empty() || !g::Ref(o.id) || !g::Node(g::Ref(o.id)))
        return;
    std::vector<void*> have;
    if (!first)
        g::ForChildren(vis, [&](void* c) {
            const char* n = g::NodeName(c);
            if (n && !strncmp(n, kPaintName, sizeof kPaintName - 1))
                have.push_back(c);
        });
    const g::Xf objInv = g::World(g::Node(g::Ref(o.id))).Inverse();
    size_t k = 0;
    for (PaintRef& pr : it->second.refs)
    {
        void* r = g::Ref(pr.id);
        void* node = r ? g::Node(r) : nullptr;
        if (!g::LiveObject(node))
            continue;
        size_t i = 0;
        g::ForGeometryXf(node, objInv.After(g::World(node)), [&](void* shape, const g::Xf& x) {
            if (i >= pr.shapes.size())
                return;
            const PaintShape& ps = pr.shapes[i++];
            if ((size_t)lo.board >= ps.paint.local.size() || ps.paint.local[(size_t)lo.board].idx.empty())
                return;
            nvd::Mesh m = nvd::PaintLoose(ps.paint, lo, L.ragged);
            const size_t slot = k++;
            if (!first)
            {
                if (slot < have.size() && !m.idx.empty())
                    g::WriteMesh(have[slot], g::Local(have[slot]), m, ps.flags);
                return;
            }
            void* c = g::Collision(shape) ? nullptr : ((void*(__thiscall*)(void*))0x00A5D680)(shape);
            if (!c)
                return;
            g::IncRef(c);
            g::SetName(c, kPaintName);
            g::SetLocal(c, x);
            if (m.idx.empty())
            {
                nvd::Vtx v{};
                std::copy(x.t, x.t + 3, v.p);
                m.v.assign(3, v), m.idx = {0, 1, 2};
            }
            else
                ++g_paintFell;
            if (g::WriteMesh(c, x, m, ps.flags))
                hk::Attach(vis, c);
            g::DecRef(c);
        });
    }
}

// An object's damage is forgotten (id), or everyone's (0): its paint whole again.
void ForgetPaint(UInt32 id, std::unordered_map<void*, int>* held = nullptr)
{
    for (auto it = g_paint.begin(); it != g_paint.end();)
    {
        if (id && it->first != id)
        {
            ++it;
            continue;
        }
        for (PaintRef& pr : it->second.refs)
        {
            g_paintIds.erase(pr.id);
            void* r = g::Ref(pr.id);
            void* node = r ? g::Node(r) : nullptr;
            if (!g::LiveObject(node))
                continue;
            WholeAgain(node, [](void*) { return true; }, held);
            if (pr.bodyOut == node)
                hk::AddToWorld(r, node);
        }
        it = g_paint.erase(it);
    }
}

// A reference's 3D came (back): is it paint of ours; its object's paint is written again next frame.
inline bool OwnPaintData(UInt32 id, void* d)
{
    auto it = g_paintIds.find(id);
    if (it == g_paintIds.end())
        return false;
    for (const PaintRef& pr : g_paint[it->second].refs)
        for (const PaintShape& ps : pr.shapes)
            if (pr.id == id && ps.written == d)
                return true;
    return false;
}
void PaintDue()
{
    NVD_PERF("paint");
    std::vector<UInt32> due;
    due.swap(g_paintDue);
    for (UInt32 id : due)
    {
        auto oi = g_objs.find(id);
        void* ref = g::Ref(id);
        void* root = ref ? g::Node(ref) : nullptr;
        if (oi != g_objs.end() && root && g::Parent(root) && g_paint.count(id))
            SyncPaint(oi->second, ref, root);
    }
}
