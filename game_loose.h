// Loose pieces holed or broken (part of game_damage.h). 22 Dec: cut on a worker (LooseJob), put on here in steps that share
// the frame's few milliseconds with the finished cuts (FinishCuts).
int g_looseFlight = 0;                // jobs handed over and not finished
std::deque<LooseJob*> g_looseReady;   // done on their worker

void QueueLoose(LivePiece& lp, const Obj& o, bool breaks)
{
    LooseJob* j = new LooseJob;
    j->piece = lp.serial, j->gen = g_gen, j->id = lp.id, j->breaks = breaks;
    j->loose = *lp.loose, j->mesh = o.planks->mesh, j->model = &ModelOf(o.model).pieces;
    j->rims = L.rims, j->ragged = L.ragged, j->begun = NowMs();
    lp.cutting = true;
    if (!breaks)
        lp.dirty = false;  // a hole from now on is another job
    ++g_looseFlight;
    if (L.backgroundCuts && pool::Start())
        pool::Queue(j);
    else
    {
        RunLoose(*j);
        g_looseReady.push_back(j);
    }
}

// The piece's parts in its place, all at once; without any (blown to nothing, or its object gone) it is only gone.
void BreakPiece(UInt32 serial, LooseJob* j)
{
    NVD_PERF("piece breaks");
    auto it = std::find_if(g_live.begin(), g_live.end(), [&](const LivePiece& x) { return x.serial == serial; });
    if (it == g_live.end())
        return;
    const LivePiece was = *it;
    auto oi = g_objs.find(was.id);
    void* ref = g::Ref(was.id);
    const g::Xf vw = g::World(was.vis);
    const g::Xf objLocal = g::World(was.parent).Inverse().After(vw);
    RemovePiece(was);
    g_live.erase(it);
    ++C.looseBroken;
    if (oi == g_objs.end() || !oi->second.planks || !oi->second.planks->mesh || !ref)
        return;
    Obj& o = oi->second;
    const size_t parts = j && !was.loose->obliterated ? j->parts.size() : 0;
    if (!parts)
        ++C.looseSplinters;
    float push[3];
    vw.Rotate(was.loose->P.push, push);
    nvd::Normalize(push);
    const nvd::OBox whole = nvd::LooseBounds(*was.loose);
    const bool flung = (j ? j->begun : NowMs()) - was.flungAt < 600.0;
    for (size_t n = 0; n < parts; ++n)
    {
        // thrown along the last hit, and apart from the piece's middle along its length (1 m/s)
        const nvd::OBox pb = nvd::LooseBounds(j->parts[n]);
        float off[3] = {pb.c[0] - whole.c[0], pb.c[1] - whole.c[1], pb.c[2] - whole.c[2]}, ow[3];
        vw.Rotate(off, ow);
        nvd::Normalize(ow);
        const float v = std::max(1.f, was.blowV) / nvd::kMetresPerUnit, apart = 1.f / nvd::kMetresPerUnit;
        float vel[3];
        for (int k = 0; k < 3; ++k)
            vel[k] = (flung ? was.fling[k] / nvd::kMetresPerUnit : push[k] * v) + ow[k] * apart;
        vel[2] = std::max(vel[2], 0.2f * v);  // never down (as PushPieces)
        SpawnBoard(o, ref, was.parent, objLocal, j->parts[n], j->vis[n], vel);
    }
    Log("loose %08X board %d breaks apart: %zu parts", was.id, was.loose->board, parts);
}

// One step of a job a worker is done with: a part's 3D made, or the change shown. True: the job is over.
bool LooseShow(LooseJob& j)
{
    auto it = std::find_if(g_live.begin(), g_live.end(), [&](const LivePiece& x) { return x.serial == j.piece; });
    if (j.gen != g_gen || it == g_live.end())
        return true;  // gone meanwhile (the cap, its cell, a load)
    LivePiece& lp = *it;
    if (j.failed)
    {
        lp.cutting = false;
        if (j.breaks)
            BreakPiece(j.piece, nullptr);
        return true;
    }
    auto oi = g_objs.find(j.id);
    if (j.breaks)
    {
        const ModelShapes* ms = oi != g_objs.end() && !lp.loose->obliterated ? &ModelOf(oi->second.model) : nullptr;
        if (ms && j.vis.size() < j.parts.size())
        {
            j.vis.push_back(MakeVis(*ms, j.prep[j.vis.size()]));
            return false;
        }
        BreakPiece(j.piece, ms ? &j : nullptr);
        return true;
    }
    lp.cutting = false;
    if (oi == g_objs.end() || !oi->second.planks || !lp.vis)
        return true;
    NVD_PERF("piece holed");
    size_t i = 0;
    g::ForGeometry(lp.vis, [&](void* shape) {
        if (i < j.prep[0].size())
            g::WritePrepared(shape, j.prep[0][i++]);
    });
    PaintOnPiece(oi->second, lp.vis, *lp.loose, false);  // Q35
    ++C.looseRecuts;
    return true;
}

// Each frame: fallen pieces holed since their last cut get their mesh again, and pieces out of health break apart: their
// solid parts, big ones cut across (core/loose.h LooseBreak), thrown along the last hit.
void LooseStep()
{
    NVD_PERF("loose step");
    std::vector<UInt32> gone;
    if (L.loose)
        for (LivePiece& lp : g_live)
        {
            const bool breaks = lp.loose && lp.loose->P.hp <= 0;
            if (!lp.loose || !lp.vis || lp.cutting || (!breaks && !lp.dirty) || HangOn(lp.id) != lp.parent || g::Parent(lp.node) != lp.parent)
                continue;
            auto oi = g_objs.find(lp.id);
            const bool known = oi != g_objs.end() && oi->second.planks && oi->second.planks->mesh;
            if (breaks && (!known || lp.loose->obliterated))
                gone.push_back(lp.serial);
            else if (known)
                QueueLoose(lp, oi->second, breaks);
        }
    for (UInt32 s : gone)
        BreakPiece(s, nullptr);
    for (LooseJob* j : pool::TakeLoose())
        g_looseReady.push_back(j);
    while (!g_looseReady.empty() && (g_stepAll || g_stepMs < kStepMs))
    {
        LooseJob* j = g_looseReady.front();
        const double t0 = NowMs();
        if (LooseShow(*j))
        {
            g_looseReady.pop_front();
            delete j;
            --g_looseFlight;
        }
        g_stepMs += NowMs() - t0;
    }
}
