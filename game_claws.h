#pragma once
// Deathclaws break cover (the creator, 21 Dec: "let deathclaws and their melee attacks act as super sledges since they're
// so powerful while also updating their AI to swing if they can't reach us but inbetween us or their target is something
// destructible"; "Deathclaw only for now").
//
// What the game does (FNV decomp): a melee attack's hit (ZActor::FUN_00899200, fallout/ai/actor.cpp) looks for an actor
// in reach (the combat package's target list, then 0x008990F0). With none found, only the player swings at objects:
// `if (!target && player()) attackPlayer(arg1)` (vtable +0x360 at 0x008997E4, then 0x008AE660, where H7 sits). A
// creature's swing at a wall plays its sound and does nothing. H8 replaces that +0x360 call (8 bytes, as H7's gate): the
// vanilla answer is kept, and for a creature named in [Creatures] sModels our swing reaches out along its facing and hits
// the first of our objects there as the weapon iWeapon (a super sledge) would, through OnSwing.
//
// Breaking through is ours: the game's melee procedure (0x009CD430, combatprocedureattackmelee.cpp) attacks only an
// actor in reach and cone, so a deathclaw whose target is inside a trailer walks the navmesh round it. Each quarter
// second, a deathclaw in combat (combat controller: actor vtable +0x428, its target +0xC0, as NV Ballistics reads it)
// that has got no closer to its target for fStallSecs, with one of our objects on the straight line to it within reach,
// turns to it and starts an attack the way the melee procedure does (Pawn::TryAttack 0x008935F0 with an animation group:
// UpdateMeleeCombat 0x009CE1D0 asks 26 AttackLeft or 32 AttackRight through 0x009CCE70; the group table at 0x011977D8,
// 0x24 bytes an entry, its name first). The attack's own hit then lands through H8. (PlayGroup through the console
// played no attack a creature's hit came from: lab 21 Dec, 12 started, 0 swings.)
//
// Coming in (Q29, Q30; the creator, 21 Dec: "It would run for a little bit in place ... and then run away"; "It should be
// able to tear straight through the world to get to me"). The navmesh has no way into a trailer. The melee procedure's
// update (0x009CC240) sees the mover's path failed (ActorMover +0x70) for 2 s, marks the target unreachable (combat
// state +4 bit 2) and ends, "Could not reach target"; the planner then sends the creature off. Now, when its path fails
// (or it stalls) and something breakable stands between them, or either is in or on one of our objects:
//   - it goes straight for its target on the mover's own manual mode (ActorMover vtable +0xC: byte +0x71, flags +0x38;
//     the step is the walk animation's own, 0x009DDC00, with the character controller's collision). A failed path wipes
//     that mode every frame, and it stood frozen: H11 (the one call of 0x009DDC00, at 0x009DC509) sets it again there;
//   - whatever breakable is in its way it swings at, each swing raking an opening as wide as its body; what can't be
//     broken (a rock, a building, a car's body) or won't give after kTries swings it goes round;
//   - loose pieces in its way it shoves aside (dmg::ShovePieces);
//   - at its target with nothing between them it is handed back to the game's own melee;
//   - H9 (the call of 0x008D7F80 at 0x009CC307) holds the 2 s off meanwhile.
//
// People (Q34; the creator, ninth play: "targeting for things like death claws or essentially other people that ... might
// have the same kind of weapons like sledges or hammers"): anyone whose equipped weapon breaks cover in the player's hands
// (nvd::MeleeSwing: two-handed and heavy one-handed blunt weapons, power fists; no blades, no bare fists). Their swing
// counts as their own weapon, one hit where it lands as the player's does (no raking), and they come in as a deathclaw
// does, at a person's size and reach.
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>

namespace claws {

struct Settings
{
    bool claws = true;                   // [Creatures] bClaws: their swings hit our objects
    bool on = true;                      // bClaws or bPeople: the hooks they share
    bool breakThrough = true;            // [Creatures] bBreakThrough: they swing at what stands between them and their target
    std::string models = "deathclaw";    // [Creatures] sModels: words in the creature's model path (or name)
    UInt32 weapon = 0x00004352;          // [Creatures] iWeapon: the weapon a swing counts as (Super Sledge)
    float reach = 220.f;                 // [Creatures] fReach: units from the creature's middle a swing reaches
    float stallS = 0.7f;                 // [Creatures] fStallSecs: no closer to its target this long = it can't get there
    float swingS = 1.1f;                 // [Creatures] fSwingSecs: between swings it starts itself
    float progress = 50.f;               // units closer that count as getting closer
    float look = 2000.f;                 // [Creatures] fLook: how far off it comes in to its target from
    float bodyHalf = 38.f;               // [Creatures] fBodyHalf: half the width it needs to get through (x its scale)
    float bodyTall = 156.f;              // [Creatures] fBodyTall: its height (skeleton.nif's bound: 152; x its scale)
    std::string groups = "AttackRight,AttackLeft,AttackForwardPower";  // h2h*.kf in meshes\creatures\deathclaw  // [Creatures] sAttackGroups, taken in turn
    // Q34: people with a sledgehammer or the like
    bool people = true;                  // [Creatures] bPeople
    float peopleReach = 130.f;           // [Creatures] fPeopleReach: the game's own reach at objects is 80-112 units from the eyes
    float peopleHalf = 21.f;             // half the width a person needs to get through (x their scale)
    std::string peopleGroups = "AttackRight,AttackLeft,AttackPower";  // [Creatures] sPeopleAttackGroups
} S;

struct Counts
{
    UInt32 swings = 0, clawSwings = 0, hits = 0, misses = 0, forced = 0, notOurs = 0, refused = 0;
    UInt32 holds = 0, heldOff = 0, reached = 0, stuck = 0, walled = 0, raked = 0, renewed = 0, roofs = 0, both = 0, people = 0, climbs = 0, chased = 0;  // Q29: comings-in started, give-ups held off, target reached, stuck
} N;

// An animation group's id by its name (the game's table at 0x011977D8: 245 entries of 0x24 bytes, the name first).
inline int GroupId(const std::string& name)
{
    for (int i = 0; i < 245; ++i)
    {
        const char* n = *(const char**)(0x011977D8 + 0x24 * i);
        if (n && _stricmp(n, name.c_str()) == 0)
            return i;
    }
    return -1;
}

// Pawn::TryAttack (0x008935F0, thiscall): plays the attack group if the actor can attack now (claws out, not staggered
// or reloading; never while the AI is off, 0x011DF6C4); true when an attack group is playing.
inline bool TryAttack(void* actor, int group)
{
    return group >= 0 && ((bool(__thiscall*)(void*, int))0x008935F0)(actor, group);
}

typedef bool (*RunLineFn)(const char* line, void* callingRef, bool suppressOutput);
RunLineFn g_run = nullptr;  // NVSE's console RunScriptLine2

struct State
{
    float best = -1.f;     // nearest it got to its target (units)
    double since = 0;      // when it last got closer (ms)
    double lastSwing = -1e9;
    float aim[3] = {};     // where its last started swing was aimed, and when
    double aimAt = -1e9;
    unsigned group = 0;
    UInt32 target = 0;
    bool roof = false;   // that aim is a roof over its way (Q31)
    bool power = false;  // the attack it was asked for was a power attack
    // coming in to its target (Q29)
    bool hold = false;
    UInt32 what = 0;         // what it last swung at, how many swings running without getting on, and what it gave up on
    int tries = 0;
    float triedAt[2] = {};
    UInt32 barred[4] = {};
    double barredAt[4] = {-1e9, -1e9, -1e9, -1e9};
    int bar = 0;
    double holdAt = 0, failAt = 0, clearAt = 0;
    int drive = -1;          // the flags its mover was given (-1: the game's own moves)
    float heading = 0;       // where it is to face
    float heading0 = 0;      // the way it was last sent
    float badWay[4] = {};    // ways it got stuck on, and when
    double badAt[4] = {-1e9, -1e9, -1e9, -1e9};
    double lowUntil = 0;     // something its lines don't meet held it: it feels for low walls till then (Q31)
    int bad = 0, stuck = 0, failed = 0;
    int detour = 0;          // the side it goes round something else on (0: none)
    // Q34: a person stepping up onto a ledge (a trailer's floor): from, which way, how high, since when
    float from[3] = {}, up = 0, way[2] = {};
    double climbAt = -1e9;
    float lift = 0;          // a ledge ahead with no room over it yet: it clears its way that much higher, until then
    double liftUntil = 0;
    double forceUntil = 0;   // Q35: a person with their target in the open: the game has no way there, on in through things till then
    double openAt = 0;       // and since when it has been so (0: not)
    float goal[3] = {};      // where to, meanwhile: a few steps on the way the game was taking them (byGoal)
    bool byGoal = false;
    double freedAt = -1e9;   // when it was last handed back from that
    std::vector<std::array<float, 3>> trail;  // the way it came in, from where the game's own way still worked
    bool back = false;       // on its way back along it
    double crumbAt = 0, saidAt = 0;
    float from0[2] = {};     // where this hold began
    float at[2] = {}, moved = 0;  // where it stood when last seen moving
    double movedAt = 0;
};
std::unordered_map<UInt32, State> g_state;
std::unordered_map<void*, bool> g_kind;  // creature bases logged once

volatile UInt32 g_held[32] = {};  // the ids of those coming in (Hold)

void ClearOrders();
inline void Reset()
{
    g_state.clear();
    g_kind.clear();
    for (int i = 0; i < 32; ++i)
        g_held[i] = 0;
    ClearOrders();
}

inline bool IsActorRef(void* ref) { return ref && ((bool(__thiscall*)(void*))(*(void***)ref)[0x100 / 4])(ref); }

// Our objects' refs from a collidable (0x0062B4E0: its owner's node, then the reference-for-3D walk). Its walk skips our
// fallen pieces (game_pieces.h IslandRefFor) for the island listeners; a claw wants the object a piece came from.
inline void* RefOfCollidable(void* coll)
{
    if (!coll)
        return nullptr;
    dmg::g_pieceOwners = true;
    void* r = ((void*(__cdecl*)(void*))0x0062B4E0)(coll);
    dmg::g_pieceOwners = false;
    return r;
}

inline bool WordIn(const std::string& low, const std::string& words)
{
    for (size_t a = 0, b; a <= words.size(); a = b + 1)
    {
        b = words.find(',', a);
        if (b == std::string::npos)
            b = words.size();
        std::string w = dmg::Lower(words.substr(a, b - a));
        if (!w.empty() && low.find(w) != std::string::npos)
            return true;
    }
    return false;
}

// TESCreature (form type 0x2B), read off a placed deathclaw and coyote in the lab (`nvd formstrings`, 21 Dec): its model
// path at +0xE0 (the skeleton: creatures\deathclaw\skeleton.nif for every deathclaw in FalloutNV.esm), its name at +0xD4,
// the template actor at +0x54 for a creature that takes its model from a template.
inline bool IsClaw(void* actor)
{
    void* base = actor && S.claws ? g::Base(actor) : nullptr;
    if (!base)
        return false;
    // no cache by base: spawned and levelled creatures' bases are temporary forms the game reuses (a young gecko's base
    // was a void's next, lab 21 Dec); the strings are read each time (a few per creature a quarter second)
    bool yes = false;
    std::string model, name;
    void* b = base;
    for (int i = 0; i < 6 && b && g::Type(b) == 0x2B && model.empty(); ++i)
    {
        const char* m = *(const char**)((char*)b + 0xE0);
        model = m ? dmg::Lower(m) : "";
        if (name.empty())
        {
            const char* n = *(const char**)((char*)b + 0xD4);
            name = n ? dmg::Lower(n) : "";
        }
        if (model.empty())
            b = *(void**)((char*)b + 0x54);
    }
    yes = (g::Type(base) == 0x2B) && (WordIn(model, S.models) || WordIn(name, S.models));
    if (g::Type(base) == 0x2B && g_kind.emplace(base, yes).second)
        dmg::Log("creature %08X (%s, %s): %s", (unsigned)g::Id(base), name.c_str(), model.c_str(),
                 yes ? "its swings break our objects" : "not one of [Creatures] sModels");
    return yes;
}

// The weapon an actor has out: process (+0x68) vtable +0x148 the equipped item, its form at +8 (as 0x008AE660 asks);
// nothing equipped: null.
inline void* WeaponOf(void* actor)
{
    void* proc = actor ? *(void**)((char*)actor + 0x68) : nullptr;
    void* item = proc ? ((void*(__thiscall*)(void*))(*(void***)proc)[0x148 / 4])(proc) : nullptr;
    void* weap = item ? *(void**)((char*)item + 8) : nullptr;
    return weap && g::Type(weap) == 0x28 ? weap : nullptr;  // TESObjectWEAP
}
inline bool IsPerson(void* actor)  // TESNPC, not the player
{
    void* base = actor && actor != g::Player() ? g::Base(actor) : nullptr;
    return base && g::Type(base) == 0x2A;
}
// The weapon a person breaks cover with, or null: the player's own rule (dmg::OnSwing).
inline void* PersonWeapon(void* actor)
{
    if (!S.people || !IsPerson(actor))
        return nullptr;
    void* w = WeaponOf(actor);
    return w && nvd::MeleeSwing(dmg::WeaponType(w), dmg::WeaponDamage(w), false, dmg::WeaponBlade(w)).t >= 0 ? w : nullptr;
}
inline bool Breaks(void* actor) { return IsClaw(actor) || PersonWeapon(actor); }

// Its size against a deathclaw's (every height and width here is a deathclaw's): a person stands 128 units to its 156.
inline float Scale(void* ref)
{
    const float s = std::max(0.3f, std::min(4.f, *(float*)((char*)ref + 0x3C)));
    return IsPerson(ref) ? 0.82f * s : s;
}
inline float HalfWidth(void* ref) { return IsPerson(ref) ? S.peopleHalf * std::max(0.3f, *(float*)((char*)ref + 0x3C)) : S.bodyHalf * Scale(ref); }
inline float Reach(void* ref) { return IsPerson(ref) ? S.peopleReach : S.reach * std::max(1.f, Scale(ref)); }

// The first thing on a line that isn't an actor (nor a limb: no ref, within the creature's own body): 0 nothing, 1 one of
// our objects, 2 anything else.
inline int FirstOn(void* a, const float* from0, const float* to, float* at, void** ref)
{
    const float* p = g::Pos(a);
    const float own = 75.f * Scale(a);
    float from[3] = {from0[0], from0[1], from0[2]};
    for (int tries = 0; tries < 6; ++tries)
    {
        void* coll = nullptr;
        const float f = g::Ray(from, to, 6, &coll);
        if (f >= 1.f)
            return 0;
        float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float full = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int k = 0; k < 3; ++k)
            at[k] = from[k] + d[k] * f;
        void* r = RefOfCollidable(coll);
        const float ox = at[0] - p[0], oy = at[1] - p[1];
        if ((r && IsActorRef(r)) || (!r && ox * ox + oy * oy < own * own))
        {
            if (full * (1.f - f) < 10.f)
                return 0;
            for (int k = 0; k < 3; ++k)
                from[k] = at[k] + d[k] / full * 8.f;
            continue;
        }
        *ref = r;
        return r && dmg::Find(r, -1, true) ? 1 : 2;
    }
    return 0;
}

inline void* OursOnLine(void* a, const float* from, const float* to, float* at)
{
    void* ref = nullptr;
    return FirstOn(a, from, to, at, &ref) == 1 ? ref : nullptr;
}

inline void Facing(void* actor, float* d)
{
    const float yaw = *(float*)((char*)actor + 0x2C);  // TESObjectREFR rotation z (radians; 0 = north, +y)
    d[0] = std::sin(yaw), d[1] = std::cos(yaw), d[2] = 0.f;
}

// Q36: nor does the game's swing at objects (0x008AE660: the ray goes by the layer rounds go by): the player's swing that met
// no actor, looked for on the fences ourselves: from the eyes the way they look (0x008AFF80), as far as a two-hander reaches.
constexpr float kFenceReach = 112.f;
bool SwingFences(void* actor, void* weap, bool power)
{
    if (!weap || dmg::g_fences.empty())
        return false;
    float at[3], dir[3];
    ((void(__thiscall*)(void*, float*, float*, bool))0x008AFF80)(actor, at, dir, false);
    void* best = nullptr;
    float bestT = kFenceReach;
    for (UInt32 id : std::vector<UInt32>(dmg::g_fences))
    {
        void* r = g::Ref(id);
        void* node = r ? g::Node(r) : nullptr;
        const float* sph = g::LiveObject(node) ? *(const float* const*)((const char*)node + 0x20) : nullptr;
        if (!sph || (*(UInt32*)((char*)node + 0x30) & 1))
            continue;
        const float d[3] = {sph[0] - at[0], sph[1] - at[1], sph[2] - at[2]};
        if (std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) > sph[3] + kFenceReach)
            continue;
        const dmg::Obj* o = dmg::Find(r, -1, true);
        if (!o || !o->chain)
            continue;
        const g::Xf inv = g::World(node).Inverse();
        auto stands = [](const nvd::Record& c, const float* p) {
            const int i = (int)std::floor((p[c.f.u] - c.u0) / nvd::kCell), j = (int)std::floor((p[c.f.v] - c.v0) / nvd::kCell);
            if (i < 0 || j < 0 || i >= c.nu || j >= c.nv)
                return false;
            const size_t q = (size_t)(j * c.nu + i);
            return c.state[q] == nvd::kSolid && q < c.kLo.size() && p[c.f.k] > c.kLo[q] - 3.f && p[c.f.k] < c.kHi[q] + 3.f;
        };
        for (float t = 0; t < bestT; t += 2.f)
        {
            const float w[3] = {at[0] + dir[0] * t, at[1] + dir[1] * t, at[2] + dir[2] * t};
            float p[3];
            inv.Apply(w, p);
            if (o->sides.empty() ? stands(o->rec, p) : std::any_of(o->sides.begin(), o->sides.end(), [&](const nvd::Record& c) { return stands(c, p); }))
            {
                best = r, bestT = t;
                break;
            }
        }
    }
    if (!best)
        return false;
    const float hit[3] = {at[0] + dir[0] * bestT, at[1] + dir[1] * bestT, at[2] + dir[2] * bestT};
    const float to[3] = {hit[0] - 4.f * dir[0], hit[1] - 4.f * dir[1], hit[2] - 4.f * dir[2]};
    float on[3];
    void* first = nullptr;
    if (bestT > 8.f && FirstOn(actor, at, to, on, &first) != 0 && first != best)
        return false;  // something else is in the way
    dmg::OnSwing(best, actor, weap, power, hit, -1);
    return true;
}

// H8: a creature's swing that met no actor.
inline void OnSwing(void* actor)
{
    ++N.swings;
    void* own = S.on ? PersonWeapon(actor) : nullptr;
    if (!S.on || (!own && !IsClaw(actor)))
        return;
    ++N.clawSwings;
    N.people += own != nullptr;
    void* weap = own ? own : g::Form(S.weapon);
    if (!weap)
        return;
    const float* p = g::Pos(actor);
    float dirs[2][3];
    int nd = 0;
    Facing(actor, dirs[nd++]);
    auto st = g_state.find(g::Id(actor));
    if (st != g_state.end() && dmg::NowMs() - st->second.aimAt < 3000.0)
    {
        // a swing we started: towards what it was aimed at (the AI may have turned it since)
        float* d = dirs[nd++];
        d[0] = st->second.aim[0] - p[0], d[1] = st->second.aim[1] - p[1], d[2] = 0.f;
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1]);
        if (l > 1.f)
            d[0] /= l, d[1] /= l;
        else
            --nd;
    }
    auto land = [&](void* ref, const float* at) {
        ++N.hits;
        dmg::Log("claws %08X: swing hits %08X at %.0f units (as %08X)", (unsigned)g::Id(actor), (unsigned)g::Id(ref),
                 std::sqrt((at[0] - p[0]) * (at[0] - p[0]) + (at[1] - p[1]) * (at[1] - p[1])), (unsigned)g::Id(weap));
        const bool power = st != g_state.end() && dmg::NowMs() - st->second.aimAt < 3000.0 && st->second.power;
        dmg::OnSwing(ref, actor, weap, power, at, -1);
        if (own)
            return;  // a hammer's head is one hit, as the player's
        // Q30: its claws rake: what stands across its own width and height at the hit takes the swing as well, so one
        // or two open a way its body fits
        const float sc = Scale(actor), w = S.bodyHalf * sc;
        float d[3] = {at[0] - p[0], at[1] - p[1], 0.f};
        const float l = std::max(1.f, std::sqrt(d[0] * d[0] + d[1] * d[1]));
        d[0] /= l, d[1] /= l;
        if (l > 8.f)
            dmg::FlingPieces(p, d, l + 45.f * sc, w, (S.bodyTall + 40.f) * sc);
        std::vector<std::array<float, 3>> done{{at[0], at[1], at[2]}};
        auto also = [&](const float* from, const float* to) {
            float e[3];
            void* o = OursOnLine(actor, from, to, e);
            if (!o || std::any_of(done.begin(), done.end(), [&](const std::array<float, 3>& q) {
                    return std::fabs(q[0] - e[0]) + std::fabs(q[1] - e[1]) + std::fabs(q[2] - e[2]) < 35.f;
                }))
                return;
            done.push_back({e[0], e[1], e[2]});
            ++N.raked;
            dmg::OnSwing(o, actor, weap, power, e, -1);
        };
        if (at[2] < p[2] + 25.f * sc)
        {
            // down through what it stands on: round it as wide as it is
            for (int k = 0; k < 6; ++k)
            {
                const float x = at[0] + 1.2f * w * std::sin(k * 1.0472f), y = at[1] + 1.2f * w * std::cos(k * 1.0472f);
                const float from[3] = {x, y, p[2] + 60.f * sc}, to[3] = {x, y, at[2] - 40.f};
                also(from, to);
            }
            return;
        }
        for (float side : {-w, w, 0.f})
            for (float h : {60.f, 130.f, 25.f})
            {
                const float from[3] = {p[0] - d[1] * side, p[1] + d[0] * side, p[2] + h * sc};
                const float to[3] = {from[0] + d[0] * (l + 60.f), from[1] + d[1] * (l + 60.f), from[2]};
                also(from, to);
            }
        // and the roof over the way it opens, as far up as it stands
        for (float f : {0.35f * l, l + 45.f * sc})
            for (float side : {-1.2f * w, 1.2f * w, 0.f})
            {
                const float from[3] = {p[0] + d[0] * f - d[1] * side, p[1] + d[1] * f + d[0] * side, p[2] + 100.f * sc};
                const float to[3] = {from[0], from[1], p[2] + (S.bodyTall + 8.f) * sc};
                const size_t n = done.size();
                also(from, to);
                N.roofs += (UInt32)(done.size() - n);
            }
    };
    if (nd == 2)
    {
        // at the very point it was aimed at first (the edge of a hole its body doesn't fit through)
        const float* e = st->second.aim;
        // level with it, or down (up) on it from its chest: a roof under it, its target below
        const float sc = Scale(actor), rise = e[2] - p[2];
        const bool roof = rise > 104.f * sc && st->second.roof;  // straight up under it: a level line runs along a roof
        const float from[3] = {roof ? e[0] : p[0], roof ? e[1] : p[1],
                               !roof && rise > 20.f * sc && rise < 180.f * sc ? e[2] : p[2] + 100.f * sc};
        const float v[3] = {e[0] - from[0], e[1] - from[1], e[2] - from[2]};
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1.f && l <= Reach(actor))
        {
            const float k = (l + 15.f) / l;
            const float to[3] = {from[0] + v[0] * k, from[1] + v[1] * k, from[2] + v[2] * k};
            float at[3];
            if (void* ref = OursOnLine(actor, from, to, at))
            {
                land(ref, at);
                return;
            }
        }
    }
    const float reach = Reach(actor), tall = own ? Scale(actor) : 1.f;
    for (int i = nd - 1; i >= 0; --i)
        for (float h : {110.f * tall, 60.f * tall, 160.f * tall})
        {
            const float* d = dirs[i];
            const float from[3] = {p[0], p[1], p[2] + h};
            const float to[3] = {p[0] + d[0] * reach, p[1] + d[1] * reach, p[2] + h};
            float at[3];
            if (void* ref = OursOnLine(actor, from, to, at))
            {
                land(ref, at);
                return;
            }
        }
    ++N.misses;
    dmg::FlingPieces(p, dirs[0], 120.f * Scale(actor), S.bodyHalf * Scale(actor), (S.bodyTall + 40.f) * Scale(actor));
    dmg::Log("claws %08X: a swing meets nothing (aimed %.0f units off, %.0f up)", (unsigned)g::Id(actor),
             st == g_state.end() ? -1.f : std::hypot(st->second.aim[0] - p[0], st->second.aim[1] - p[1]), st == g_state.end() ? 0.f : st->second.aim[2] - p[2]);
}

template <class F> void ForEachHighActor(F f)
{
    // ProcessLists 0x011E0E80 +4, the mobile objects (head 0x005DE0F0, tail 0x005BE5C0, item 0x00968670), as NV Ballistics
    char* arr = (char*)0x011E0E80 + 4;
    const unsigned head = ((unsigned(__thiscall*)(void*, int))0x005DE0F0)(arr, 0);
    const unsigned tail = ((unsigned(__thiscall*)(void*, int))0x005BE5C0)(arr, 0);
    for (unsigned i = head; i < tail; ++i)
    {
        void* o = ((void*(__thiscall*)(void*, unsigned))0x00968670)(arr, i);
        if (!o || !IsActorRef(o))
            continue;
        const UInt32 fl = g::Flags(o);
        if ((fl & (0x20u | 0x800u | 0x800000u)) || !*(void**)((char*)o + 0x68) || !g::Cell(o))
            continue;
        f(o);
    }
}

inline void* CombatTarget(void* actor)
{
    void* cc = ((void*(__thiscall*)(void*))(*(void***)actor)[0x428 / 4])(actor);
    return cc ? *(void**)((char*)cc + 0xC0) : nullptr;
}

inline std::string Group(unsigned i, bool person)
{
    const std::string& all = person ? S.peopleGroups : S.groups;
    std::vector<std::string> gs;
    for (size_t a = 0, b; a <= all.size(); a = b + 1)
    {
        b = all.find(',', a);
        if (b == std::string::npos)
            b = all.size();
        if (b > a)
            gs.push_back(all.substr(a, b - a));
    }
    return gs.empty() ? "AttackRight" : gs[i % gs.size()];
}

// ---- the mover (Actor +0x190, ActorMover vtable 0x0109223C)
inline char* Mover(void* actor) { return *(char**)((char*)actor + 0x190); }
inline bool PathFailed(void* actor)  // 0x008B3B90: no way to where the game sent it
{
    char* m = Mover(actor);
    return m && m[0x70] != 0;
}
constexpr int kStand = 0, kWalk = 0x101, kRun = 0x201;  // forward 1, walk 0x100, run 0x200
struct Order { volatile UInt32 id; volatile int flags; };
Order g_order[32] = {};  // the walk each one coming in was given, read by H11 (a fixed list: the movers may run on another thread)
inline void SetOrder(UInt32 id, int flags)  // -1: none
{
    int free = -1;
    for (int i = 0; i < 32; ++i)
    {
        if (g_order[i].id == id)
        {
            g_order[i].flags = flags;
            if (flags < 0)
                g_order[i].id = 0;
            return;
        }
        if (!g_order[i].id && free < 0)
            free = i;
    }
    if (flags >= 0 && free >= 0)
        g_order[free].flags = flags, g_order[free].id = id;
}
void ClearOrders()
{
    for (Order& o : g_order)
        o.id = 0, o.flags = -1;
}
// H11: the mover's step (0x009DDC00, its one call at 0x009DC509). The path handler just above it wipes the manual mode
// while the path counts as failed (lab 21 Dec: flags 0, +0x71 0 at every look), so it is set again right here.
void __fastcall MoverStep(void* mover, void*)
{
    char* m = (char*)mover;
    void* actor = *(void**)(m + 0x28);
    if (actor)
    {
        const UInt32 id = g::Id(actor);
        for (int i = 0; i < 32; ++i)
            if (g_order[i].id == id && g_order[i].flags >= 0)
            {
                N.renewed += m[0x71] == 0;
                m[0x70] = 0, m[0x71] = 1;
                *(int*)(m + 0x38) = g_order[i].flags;
                break;
            }
    }
    ((void(__thiscall*)(void*))0x009DDC00)(mover);
}
inline void Drive(void* actor, State& st, int flags)
{
    char* m = Mover(actor);
    if (!m)
        return;
    ((void(__thiscall*)(void*, int))(*(void***)m)[0xC / 4])(m, flags);
    SetOrder(g::Id(actor), flags);
    st.drive = flags;
}
// The mover's own state, for the log: its motion this frame (none: no walk animation runs; some: something stops it).
inline std::string Said(void* actor, State& st)
{
    char* m = Mover(actor);
    if (!m)
        return "none";
    const float* d = (const float*)(m + 0x10);
    char b[200];
    snprintf(b, sizeof b, "motion %.2f %.2f %.2f, flags %X mode %X, state %d, bytes %d%d%d%d%d%d%d%d%d, action %d, failed %d times", d[0], d[1], d[2],
             *(UInt32*)(m + 0x38), *(UInt32*)(m + 0x3C), *(int*)(m + 0x6C), m[0x70], m[0x71], m[0x72], m[0x73], m[0x74], m[0x75],
             m[0x76], m[0x77], m[0x78], ((int(__thiscall*)(void*))0x008A7570)(actor), st.failed);
    st.failed = 0;
    return b;
}
inline void LetGo(void* actor, State& st)
{
    char* m = Mover(actor);
    SetOrder(g::Id(actor), -1);
    if (st.drive >= 0 && m)
        ((void(__thiscall*)(void*))(*(void***)m)[0x10 / 4])(m);
    st.drive = -1;
}

// Who is coming in, for H9: the combat update can run on the game's AI threads, so it reads plain ids, never the map.
inline void Hold(UInt32 id, bool on)
{
    int free = -1;
    for (int i = 0; i < 32; ++i)
    {
        if (g_held[i] == id)
        {
            if (!on)
                g_held[i] = 0;
            return;
        }
        if (g_held[i] == 0 && free < 0)
            free = i;
    }
    if (on && free >= 0)
        g_held[free] = id;
}
inline bool Held(UInt32 id)
{
    for (int i = 0; i < 32; ++i)
        if (g_held[i] == id)
            return true;
    return false;
}

// H9: the melee procedure's give-up timer (this = procedure +0x48; its controller +4; the actor +0xBC). Started again
// while the actor is on its way in.
bool __fastcall GiveUpTimer(float* timer, void*)
{
    char* ctrl = *(char**)((char*)timer - 0x48 + 4);
    void* actor = ctrl ? *(void**)(ctrl + 0xBC) : nullptr;
    if (actor && Held(g::Id(actor)))
    {
        ++N.heldOff;
        ((void(__thiscall*)(void*, float))0x008D7F40)(timer, 2.f);
        return false;
    }
    return ((bool(__thiscall*)(void*))0x008D7F80)(timer);
}
inline void Reachable(void* actor)  // the unreachable mark (combat state, controller +0x9C; +4 bit 2) taken off
{
    char* cc = ((char*(__thiscall*)(void*))(*(void***)actor)[0x428 / 4])(actor);
    char* cs = cc ? *(char**)(cc + 0x9C) : nullptr;
    if (cs)
        *(UInt32*)(cs + 4) &= ~2u;
}

// The object of ours an actor stands in or on: its floor under it, or its roof over it.
inline void* InOrOn(void* t)
{
    const float* q = g::Pos(t);
    for (float dz : {-70.f, 320.f})
    {
        const float from[3] = {q[0], q[1], q[2] + 40.f};
        const float to[3] = {q[0], q[1], q[2] + 40.f + dz};
        float at[3];
        if (void* ref = OursOnLine(t, from, to, at))
            return ref;
    }
    return nullptr;
}

// Can it break this? Boards, sheets, RVs, shacks and flat things; not a lump (rock, concrete) nor a car's body, nor what
// it gave up on a moment ago.
constexpr double kStoodMs = 2500.0;  // Q35: a person with the way open to them who hasn't moved this long can't
constexpr int kTries = 7, kPeopleTries = 24;  // (a person's hammer takes several swings a panel, and a panel or two to fit)
inline bool Breakable(void* ref, const State& st, double now)
{
    dmg::Obj* o = ref ? dmg::Find(ref, -1, true) : nullptr;
    if (!o || !(o->planks || o->rec.shape == nvd::Shape::Panel))
        return false;
    for (int i = 0; i < 4; ++i)
        if (st.barred[i] == g::Id(ref) && now - st.barredAt[i] < 8000.0)
            return false;
    return true;
}

// Why the game has no way to its target: something breakable first on the line between them, or either of them in or on
// one of ours (the navmesh has no way into a trailer or out of it; a hole in it leaves a clear line).
inline void* Between(void* a, void* t, const State& st, double now)
{
    if (void* ref = InOrOn(t))
        return ref;
    const float* p = g::Pos(a);
    const float* q = g::Pos(t);
    for (float h : {90.f, 50.f})
    {
        const float from[3] = {p[0], p[1], p[2] + 100.f * Scale(a)};
        const float to[3] = {q[0], q[1], q[2] + h};
        float at[3];
        void* ref = OursOnLine(a, from, to, at);
        if (ref && Breakable(ref, st, now))
            return ref;
    }
    return InOrOn(a);
}

// What stops its body going along (dx, dy), a unit vector, for `reach` units: rays as wide and tall as it is.
struct Way
{
    float wall = -1.f;     // the nearest hit on something it can break, where, and what
    float at[3] = {};
    UInt32 wallId = 0;
    float other = -1.f;    // the nearest hit on anything else
    UInt32 what = 0;       // its form id
    bool Open(float room) const { return other < 0 || other > room; }  // (what it can break is no obstacle)
    bool roof = false;     // it is a roof over its way
    bool low = false;      // it is lower than its level lines
    bool OtherFirst() const { return other >= 0 && (wall < 0 || other < wall - 20.f); }
};
inline Way BodyWay(void* a, float dx, float dy, float reach, const State& st, double now, bool roofs = false)
{
    Way y;
    const float* p = g::Pos(a);
    const float sc = Scale(a), w = HalfWidth(a), lift = now < st.liftUntil ? st.lift : 0.f;
    for (float side : {0.f, -w, w})
        for (float h : {100.f, 55.f, 140.f})
        {
            const float from[3] = {p[0] - dy * side, p[1] + dx * side, p[2] + h * sc + lift};
            // level near it; over a distance the ground may rise into a level line: only the middle one looks far
            const float len = side == 0.f && h == 100.f ? reach : std::min(reach, 400.f);
            const float to[3] = {from[0] + dx * len, from[1] + dy * len, from[2]};
            float e[3];
            void* ref = nullptr;
            const int kind = FirstOn(a, from, to, e, &ref);
            if (!kind)
                continue;
            const float off = std::sqrt((e[0] - from[0]) * (e[0] - from[0]) + (e[1] - from[1]) * (e[1] - from[1]));
            if (kind == 1 && Breakable(ref, st, now))
            {
                if (y.wall < 0 || off < y.wall - 5.f)
                    y.wall = off, y.wallId = g::Id(ref), std::copy(e, e + 3, y.at);
            }
            else if (y.other < 0 || off < y.other)
                y.other = off, y.what = ref ? g::Id(ref) : 0;
        }
    // Q31: held by what no line met: a wall lower than its lowest line (a trailer's end wall, 72 units: the lowest is at 88
    // for a 1.6x one, whose legs stood against it). Only then, and only what it can break: outside, low lines meet ground.
    if (roofs && now < st.lowUntil)
        for (float side : {0.f, -w, w})
            for (float h : {40.f, 24.f})
            {
                const float len = std::min(reach, 200.f * sc);
                const float from[3] = {p[0] - dy * side, p[1] + dx * side, p[2] + h * sc};
                const float to[3] = {from[0] + dx * len, from[1] + dy * len, from[2]};
                float e[3];
                void* ref = OursOnLine(a, from, to, e);
                if (!ref || !Breakable(ref, st, now))
                    continue;
                const float off = std::sqrt((e[0] - from[0]) * (e[0] - from[0]) + (e[1] - from[1]) * (e[1] - from[1]));
                if (y.wall < 0 || off < y.wall - 5.f)
                    y.wall = off, y.wallId = g::Id(ref), y.low = true, std::copy(e, e + 3, y.at);
            }
    // Q31 (the creator, sixth play: "once it's inside the RV, the same level as you, it has trouble hitting the roof to keep
    // advancing"): a roof lower than it is tall crosses no level line, and its head stood against it. From its chest up to
    // its height, over it and ahead of it; only what it can break, the nearest (a wall before it comes first).
    if (roofs)
        for (float ahead : {10.f, 60.f, 115.f})
        {
            const float f = ahead * sc;
            if (f > reach || (y.wall >= 0 && f > y.wall) || (y.other >= 0 && f > y.other))
                break;
            bool found = false;
            for (float side : {0.f, -w, w})
            {
                const float from[3] = {p[0] + dx * f - dy * side, p[1] + dy * f + dx * side, p[2] + 100.f * sc + lift};
                const float to[3] = {from[0], from[1], p[2] + S.bodyTall * sc + lift};
                float e[3];
                void* ref = OursOnLine(a, from, to, e);
                if (!ref || !Breakable(ref, st, now))
                    continue;
                y.wall = f, y.wallId = g::Id(ref), y.roof = true, std::copy(e, e + 3, y.at);
                found = true;
                break;
            }
            if (found)
                break;
        }
    return y;
}

// H10: whom a melee hit found in reach (0x008990F0, called at 0x008997BC in the hit 0x00899200). It looks at distance and
// facing only, so a big deathclaw's claws hurt the player through a trailer's wall (lab 21 Dec: 140 health from 4 m, no panel
// off). With one of our objects between them the answer is no one, and the swing goes on to H8: the wall takes it.
void* __fastcall FoundTarget(void* actor, void*)
{
    void* t = ((void*(__thiscall*)(void*))0x008990F0)(actor);
    if (!t || !S.on || !IsActorRef(t) || !Breaks(actor))
        return t;
    const float* p = g::Pos(actor);
    const float* q = g::Pos(t);
    float at[3];
    for (float h : {90.f, 50.f})
    {
        const float from[3] = {p[0], p[1], p[2] + 100.f * Scale(actor)};
        const float to[3] = {q[0], q[1], q[2] + h};
        void* ref = nullptr;
        if (FirstOn(actor, from, to, at, &ref) != 1)
        {
            // a clear line to its chest or its legs (or something not ours between: the game's own answer). Q31: a swing we
            // started at what is in its way lands there too: a 1.6x one reaches 370 units, and stood clawing the player from afar
            // with its head under the roof, the metal untouched
            auto st = g_state.find(g::Id(actor));
            if (st != g_state.end() && st->second.hold && dmg::NowMs() - st->second.aimAt < 3000.0)
                ++N.both, dmg::Guarded("a creature's swing", [&] { OnSwing(actor); });
            return t;
        }
    }
    ++N.walled;
    return nullptr;
}

inline void End(void* a, State& st, const char* why)
{
    if (st.hold)
        dmg::Log("claws %08X: %s after %.1f s", (unsigned)g::Id(a), why, (dmg::NowMs() - st.holdAt) / 1000.0);
    LetGo(a, st);
    Hold(g::Id(a), false);
    st.hold = false, st.failAt = 0, st.clearAt = 0;
}

// Q34: what a person can't walk up but could step onto (a trailer's floor stands 37 units over the ground, lab 22 Dec: a
// deathclaw's body walks up it, a person's stood against it): the height of the ledge right ahead, 15 to 78 units, with
// room to stand over it; 0: none.
constexpr double kClimbMs = 380.0;
// The mover's direction bits for a way `rel` radians to the right of where one faces: 1 forward, 2 back, 4 left, 8 right.
inline int Sidestep(float rel)
{
    const float deg = std::fabs(rel) * 57.29578f;
    const int side = rel > 0 ? 8 : 4;
    return deg < 22.5f ? 1 : deg < 67.5f ? 1 | side : deg < 112.5f ? side : deg < 157.5f ? 2 | side : 2;
}
constexpr float kClimbOn = 48.f;  // units forward onto it
// A ray past the climber's own body (lab 22 Dec: its arms and weapon ahead of it hid the floor's edge in 14 of 16 looks).
inline float RayPast(void* self, const float* from, const float* to, void** ref)
{
    float a[3] = {from[0], from[1], from[2]};
    float at = 0;  // share of the way from `from` that `a` stands at
    *ref = nullptr;
    for (int n = 0; n < 6; ++n)
    {
        void* coll = nullptr;
        const float t = g::Ray(a, to, 6, &coll);
        if (t >= 1.f)
            return 1.f;
        const float hit = at + (1.f - at) * t;
        void* r = RefOfCollidable(coll);
        if (r != self)
        {
            *ref = r;
            return hit;
        }
        at = hit + 0.03f;
        if (at >= 1.f)
            return 1.f;
        for (int k = 0; k < 3; ++k)
            a[k] = from[k] + (to[k] - from[k]) * at;
    }
    return 1.f;
}
inline float Ledge(void* a, float dx, float dy, bool* room)
{
    *room = false;
    const float* p = g::Pos(a);
    float top = 0;
    for (float f : {24.f, 36.f, kClimbOn})
        for (float side : {0.f, -12.f, 12.f})
        {
            const float x = p[0] + dx * f - dy * side, y = p[1] + dy * f + dx * side;
            const float from[3] = {x, y, p[2] + 84.f}, to[3] = {x, y, p[2] + 12.f};
            void* r = nullptr;
            const float t = RayPast(a, from, to, &r);
            if (t < 1.f)
            {
                if (r && IsActorRef(r))
                    return 0;
                top = std::max(top, 84.f - 72.f * t);
            }
        }
    if (top < 15.f || top > 78.f)
        return 0;
    for (float side : {0.f, -16.f, 16.f})
        for (float h : {14.f, 50.f, 90.f, 118.f})
        {
            const float from[3] = {p[0] - dy * side, p[1] + dx * side, p[2] + top + h};
            const float to[3] = {from[0] + dx * (kClimbOn + 18.f), from[1] + dy * (kClimbOn + 18.f), from[2]};
            void* r = nullptr;
            if (RayPast(a, from, to, &r) < 1.f)
                return top;
        }
    *room = true;
    return top;
}
// Each frame of it: up first, then on (0x00931620: the game's own setter of a moving thing's place, its controller with it).
inline bool Climbing(const State& st, double now) { return now - st.climbAt < kClimbMs; }
inline void ClimbStep(void* a, State& st, double now)
{
    const float t = (float)std::min(1.0, (now - st.climbAt + 16.0) / kClimbMs);
    const float u = std::min(1.f, t / 0.65f), f = std::max(0.f, (t - 0.45f) / 0.55f);
    float to[3] = {st.from[0] + st.way[0] * kClimbOn * f, st.from[1] + st.way[1] * kClimbOn * f, st.from[2] + st.up * u * (2.f - u)};
    ((void(__thiscall*)(void*, float*))0x00931620)(a, to);
}

// Back along the way it came in, if that is any way at all.
inline bool WayBack(State& st, const float* p, double now)
{
    if (st.trail.empty())
        return false;
    const auto& s = st.trail.front();
    if ((p[0] - s[0]) * (p[0] - s[0]) + (p[1] - s[1]) * (p[1] - s[1]) < 90.f * 90.f)
        return false;
    std::copy(st.trail.back().begin(), st.trail.back().end(), st.goal);
    st.back = true, st.crumbAt = now, st.forceUntil = now + 12000.0;
    return true;
}

inline void Decide(void* a, double now)
{
    void* t = CombatTarget(a);
    const auto seen = g_state.emplace(g::Id(a), State());
    State& st = seen.first->second;
    // first seen since a load: a save made while one was coming in may bring back a mover still in manual mode
    if (seen.second && Mover(a) && Mover(a)[0x71])
        st.drive = kStand, LetGo(a, st);
    if (!t || (g::Flags(t) & (0x20u | 0x800u)) || !g::Cell(t))
    {
        End(a, st, "its target is gone");
        st.best = -1.f, st.target = 0;
        return;
    }
    const float* p = g::Pos(a);
    // Q35: a person whose target is out in the open (below); forced: held by something on the game's own way there, they
    // clear that much of it only
    const bool open = IsPerson(a) && !InOrOn(t);
    const bool forced = st.hold && st.byGoal && open && now < st.forceUntil;
    const float* q = forced ? st.goal : g::Pos(t);
    const float dx = q[0] - p[0], dy = q[1] - p[1], dz = forced ? 0.f : q[2] - p[2];
    const float d = std::sqrt(dx * dx + dy * dy);
    if (forced && st.back && (d < 45.f || now - st.crumbAt > 1800.0) && st.trail.size() > 1)
    {
        if (dmg::L.logHits)
            dmg::Log("claws %08X: back out, step %u at %.0f %.0f %.0f, %.0f off after %.1f s; drive %X, facing %.0f; mover %s", (unsigned)g::Id(a), (unsigned)st.trail.size(),
                     p[0], p[1], p[2], d, (now - st.crumbAt) / 1000.0, st.drive, *(float*)((char*)a + 0x2C) * 57.3f, Said(a, st).c_str());
        st.trail.pop_back();
        std::copy(st.trail.back().begin(), st.trail.back().end(), st.goal);
        st.crumbAt = now;
        return;
    }
    if (forced && d < (st.back ? 45.f : 70.f))
    {
        st.trail.clear(), st.back = false;
        End(a, st, "past what held it: after them");
        st.since = st.movedAt = st.freedAt = now, st.at[0] = p[0], st.at[1] = p[1];
        return;
    }
    if (st.target != g::Id(t) || (!forced && (st.best < 0 || d < st.best - S.progress)))
    {
        if (st.target != g::Id(t))
            End(a, st, "another target");
        st.best = d, st.since = now, st.target = g::Id(t);
    }
    if (Climbing(st, now))
        return;
    if (!PathFailed(a))
        st.failAt = 0;
    else if (st.failAt == 0)
        st.failAt = now;
    // Q35 (the creator, tenth play: "they just start attacking anything that they can break as opposed to chasing after you when
    // you're out in the open"): walking round a trailer brings a person no closer for a while, and that counted as no way (0.7 s),
    // with whatever stood on the line between them: 80 s of hammering it. With the target not in or on something of ours a
    // person now walks the game's own way, and breaks through only if that way fails or they stand still.
    if (!st.hold && open)
    {
        if (dmg::L.logHits && now - st.saidAt > 1500.0)
        {
            st.saidAt = now;
            dmg::Log("claws %08X: the game's way, at %.0f %.0f %.0f, facing %.0f, %.0f off; mover %s", (unsigned)g::Id(a), p[0], p[1], p[2], *(float*)((char*)a + 0x2C) * 57.3f, d,
                     Said(a, st).c_str());
        }
        const float mx = p[0] - st.at[0], my = p[1] - st.at[1];
        if (mx * mx + my * my > 25.f * 25.f || st.movedAt == 0)
            st.at[0] = p[0], st.at[1] = p[1], st.movedAt = now;
    }
    if (!st.hold)
    {
        // the game's own moves until they fail: no path for a third of a second, or no closer for fStallSecs
        if (!(st.failAt > 0 && now - st.failAt > 100.0) && now - st.since < S.stallS * 1000.0)
            return;
        if (open && !(st.failAt > 0 && now - st.failAt > 100.0) && now - st.movedAt < kStoodMs)
            return;
        void* sh = d < S.look ? Between(a, t, st, now) : nullptr;
        if (!sh && open && now - st.movedAt >= kStoodMs)
            sh = InOrOn(a);  // nothing between them, but it is in there and the game knows no way out
        if (!sh)
        {
            ++N.notOurs;  // nothing of ours between them: left to the game
            return;
        }
        st.forceUntil = open ? now + 6000.0 : 0, st.openAt = 0;
        // (held again right after: straight for the target this time)
        st.byGoal = open && st.failAt == 0 && now - st.freedAt > 8000.0;
        // The game's own way just took it back into the same spot: through to its target, with the time that takes
        st.from0[0] = p[0], st.from0[1] = p[1];
        if (open && !st.byGoal)
            st.forceUntil = now + 14000.0;
        float yaw = *(float*)((char*)a + 0x2C);
        float out = 0, run = 230.f;
        std::string looks;
        if (st.byGoal)
        {
            // wedged (lab: at the end of one parked trailer, against the next): the way with the most room for its body, before
            // breaking anything. The nearest of the roomiest, if it is more than a step.
            float most = 0, mostDeg = 0;
            for (float deg : {30.f, -30.f, 60.f, -60.f, 90.f, -90.f, 120.f, -120.f, 150.f, -150.f, 180.f})
            {
                const float h = yaw + deg / 57.29578f;
                const Way w = BodyWay(a, std::sin(h), std::cos(h), 230.f, st, now, true);
                const float clear = std::min(w.wall < 0 ? 230.f : w.wall, w.other < 0 ? 230.f : w.other);
                char t[48];
                snprintf(t, sizeof t, " %.0f:%.0f%s", deg, clear, clear >= 230.f ? "" : w.OtherFirst() ? "x" : w.roof ? "r" : "w");
                looks += t;
                if (clear > most + 1.f)
                    most = clear, mostDeg = deg;
            }
            if (most > 110.f)
                yaw += mostDeg / 57.29578f, out = mostDeg, run = most + 20.f;  // (there at 70 off the goal, so 50 short of what stands there)
        }
        st.goal[0] = p[0] + run * std::sin(yaw), st.goal[1] = p[1] + run * std::cos(yaw), st.goal[2] = p[2];
        const double stood = st.movedAt;
        ++N.holds;
        Hold(g::Id(a), true);
        st.hold = true, st.tries = 0, st.holdAt = now, st.clearAt = 0;
        st.at[0] = p[0], st.at[1] = p[1], st.movedAt = now;
        if (!(open && now - stood >= kStoodMs))
            st.trail.clear();  // the game's own way brought it here; else it stands where the last way in left it
        if (st.byGoal && WayBack(st, p, now))
            out = 0, looks = " the way it came";
        else
            st.back = false;
        if (st.trail.empty())
            st.trail.push_back({p[0], p[1], p[2]});
        Reachable(a);
        st.detour = 0;
        if (open && dmg::L.logHits)
            dmg::Log("claws %08X: in the open, stood %.1f s at %.0f %.0f %.0f, no path %.1f s, out at %.0f degrees (%s); mover %s", (unsigned)g::Id(a), (now - stood) / 1000.0,
                     p[0], p[1], p[2], st.failAt > 0 ? (now - st.failAt) / 1000.0 : 0.0, out, looks.c_str(), Said(a, st).c_str());
        dmg::Log("claws %08X: %s to %08X (%.0f units), %08X between: coming in", (unsigned)g::Id(a),
                 st.failAt > 0 ? "no way" : "no closer", (unsigned)g::Id(t), d, (unsigned)g::Id(sh));
        if (st.byGoal)
            return;  // from the next look on it goes for that, not for its target
    }
    // through and out of it: no need for the rest of that time
    if (open && !st.byGoal && now < st.forceUntil && (p[0] - st.from0[0]) * (p[0] - st.from0[0]) + (p[1] - st.from0[1]) * (p[1] - st.from0[1]) > 150.f * 150.f && !InOrOn(a))
        st.forceUntil = now;
    // Q35: the target came out into the open: the game's own way there is tried again
    if (!open || now < st.forceUntil)
        st.openAt = 0;
    else if (st.openAt == 0)
        st.openAt = now;
    if (!st.back && st.trail.size() < 40)
    {
        const auto& c = st.trail.back();
        if ((p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) > 50.f * 50.f)
            st.trail.push_back({p[0], p[1], p[2]});
    }
    if (st.openAt > 0 && now - st.openAt > 400.0 && !st.byGoal && Between(a, t, st, now) && WayBack(st, p, now))
    {
        // it is in there and its target is out: back the way it came, and the game's own way from there
        st.byGoal = true, st.openAt = 0;
        dmg::Log("claws %08X: its target is in the open: back out, %u steps", (unsigned)g::Id(a), (unsigned)st.trail.size());
        return;
    }
    if (st.openAt > 0 && now - st.openAt > 400.0)
    {
        ++N.chased;
        End(a, st, "its target is in the open: after them");
        st.freedAt = st.byGoal ? now : st.freedAt;
        st.since = st.movedAt = now, st.at[0] = p[0], st.at[1] = p[1], st.openAt = 0;
        return;
    }
    if (forced && st.back)
    {
        // (it came this way: nothing to look for on it)
        st.heading = st.heading0 = std::atan2(dx, dy), st.clearAt = 0, st.detour = 0;
        Drive(a, st, (kRun & ~0xF) | Sidestep(std::remainder(st.heading - *(float*)((char*)a + 0x2C), 6.2831853f)));
        return;
    }
    // nothing of ours between them for a while and it is the game's again, which finds its own way in the open
    if (forced || Between(a, t, st, now))
        st.clearAt = 0;
    else if (st.clearAt == 0)
        st.clearAt = now;
    if ((st.clearAt > 0 && now - st.clearAt > 600.0) || d > S.look * 1.25f)
    {
        End(a, st, d > S.look * 1.25f ? "its target is far off" : "its target is out in the open");
        st.since = now;
        return;
    }
    st.heading = std::atan2(dx, dy);
    const float sc = Scale(a), arm = 0.6f * Reach(a);
    const float ux = dx / std::max(1.f, d), uy = dy / std::max(1.f, d);
    const Way way = BodyWay(a, ux, uy, std::max(40.f, d - 20.f), st, now, true);
    float b = way.OtherFirst() ? -1.f : way.wall;
    UInt32 wallId = way.wallId;
    float at[3] = {way.at[0], way.at[1], way.at[2]};
    bool roof = way.roof && b >= 0;
    if (roof && d < 130.f * sc && std::fabs(dz) < 120.f)
    {
        // at its target already with only a roof low over it: nothing to clear if the line between them is
        const float from[3] = {p[0], p[1], p[2] + 100.f * sc}, to[3] = {q[0], q[1], q[2] + 90.f};
        float e[3];
        if (!OursOnLine(a, from, to, e))
            b = -1.f, roof = false;
    }
    // right over (or under) its target: down through what is between them first (lab 21 Dec: it walked over the roof and off
    // the far side)
    const bool over = std::fabs(dz) > 120.f && d < 170.f * std::max(1.f, sc);
    if (over || (b < 0 && !way.OtherFirst() && d < 220.f * sc))
    {
        // nothing before its body, but its target above or below it (it stands on the roof): what is on the line there
        const float from[3] = {p[0], p[1], p[2] + 100.f * sc};
        const float to[3] = {q[0], q[1], q[2] + 60.f};
        void* ref = nullptr;
        float e[3];
        if (FirstOn(a, from, to, e, &ref) == 1 && Breakable(ref, st, now))
        {
            b = (over ? 0.4f : 0.7f) * std::sqrt((e[0] - from[0]) * (e[0] - from[0]) + (e[1] - from[1]) * (e[1] - from[1]) + (e[2] - from[2]) * (e[2] - from[2]));
            std::copy(e, e + 3, at);
            wallId = g::Id(ref);
            roof = false;
        }
    }
    if (st.drive > 0)
    {
        const float go[2] = {std::sin(st.heading0), std::cos(st.heading0)};
        dmg::ShovePieces(p, go, HalfWidth(a), 200.f * sc);
    }
    if (st.drive > 0)
    {
        const float mx = p[0] - st.at[0], my = p[1] - st.at[1];
        if (mx * mx + my * my > 15.f * 15.f)
            st.at[0] = p[0], st.at[1] = p[1], st.movedAt = now;
    }
    else
        st.at[0] = p[0], st.at[1] = p[1], st.movedAt = now;
    if (b < 0 && !way.OtherFirst() && d < 130.f * sc && std::fabs(dz) < 120.f)
    {
        // at its target, nothing between them: the game's own melee has it
        N.reached += st.drive >= 0;
        LetGo(a, st);
        return;
    }
    // an attack takes about 2 s; asked again meanwhile the game said yes and nothing came of it (sixth play: 138 asked, 56 swung).
    // 2..5: attack, eject, follow through, throw (the process's current action, 0x008A7570)
    const int act = ((int(__thiscall*)(void*))0x008A7570)(a);
    const bool swinging = now - st.lastSwing < S.swingS * 1000.0 || (act >= 2 && act <= 5 && now - st.lastSwing < 4000.0);
    if (b >= 0 && b <= arm)
    {
        Drive(a, st, kStand);
        if (swinging)
            return;
        // the same thing over and over from the same place: it won't give; round it for a while
        const float tx = p[0] - st.triedAt[0], ty = p[1] - st.triedAt[1];
        if (wallId != st.what || tx * tx + ty * ty > 60.f * 60.f)
            st.what = wallId, st.tries = 0, st.triedAt[0] = p[0], st.triedAt[1] = p[1];
        if (++st.tries > (IsPerson(a) ? kPeopleTries : kTries))
        {
            st.bar = (st.bar + 1) & 3;
            st.barred[st.bar] = wallId, st.barredAt[st.bar] = now, st.tries = 0;
            dmg::Log("claws %08X: %08X won't give: round it", (unsigned)g::Id(a), (unsigned)wallId);
            return;
        }
        ++N.forced;
        st.lastSwing = st.aimAt = now;
        std::copy(at, at + 3, st.aim);
        st.roof = roof;
        if (!roof)
            st.heading = std::atan2(at[0] - p[0], at[1] - p[1]);
        const std::string grp = Group(st.group++, IsPerson(a));
        const int gid = GroupId(grp);
        st.power = gid >= 92 && gid <= 101;  // AttackPower .. AttackCustom5Power (as H7 reads a power attack)
        const bool ok = TryAttack(a, gid);
        N.refused += !ok;
        if (!ok)
            st.lastSwing = now - S.swingS * 1000.0 + 300.0;
        dmg::Log("claws %08X: %08X%s in the way %.0f units off (its target %.0f): %s (%d) %s", (unsigned)g::Id(a), (unsigned)wallId,
                 roof ? " (roof)" : way.low ? " (low)" : "", b, d, grp.c_str(), gid, ok ? "started" : "refused");
        return;
    }
    if (swinging && now - st.lastSwing < 900.0)
        return;  // let the swing finish
    if (now - st.movedAt < 200.0 && st.drive > 0 && now - st.badAt[st.bad & 3] > 4000.0)
        st.stuck = 0;  // on its way again
    if (st.drive > 0 && now - st.movedAt > 900.0)
    {
        if (IsPerson(a))
        {
            const float gx = std::sin(st.heading0), gy = std::cos(st.heading0);
            bool room = false;
            const float up = Ledge(a, gx, gy, &room);
            if (dmg::L.logHits)
            {
                std::string t;
                for (float f : {12.f, 24.f, 36.f, 48.f, 60.f})
                {
                    const float x = p[0] + gx * f, y = p[1] + gy * f, from[3] = {x, y, p[2] + 84.f}, to[3] = {x, y, p[2] + 2.f};
                    void* c = nullptr;
                    const float k = g::Ray(from, to, 6, &c);
                    void* r = k < 1.f ? RefOfCollidable(c) : nullptr;
                    char b[60];
                    snprintf(b, sizeof b, " %.0f:%.0f(%X)", f, k < 1.f ? 84.f - 82.f * k : -1.f, r ? (unsigned)g::Id(r) : 0u);
                    t += b;
                }
                dmg::Log("claws %08X: ledge %.0f, room %d; tops%s", (unsigned)g::Id(a), up, room, t.c_str());
            }
            if (up > 0 && !room && now > st.liftUntil)
            {
                st.lift = up, st.liftUntil = now + 12000.0, st.movedAt = now;
                dmg::Log("claws %08X: a ledge %.0f units up, no room over it yet", (unsigned)g::Id(a), up);
                return;
            }
            if (up > 0 && room)
            {
                std::copy(p, p + 3, st.from);
                st.up = up + 3.f, st.way[0] = gx, st.way[1] = gy, st.climbAt = now, st.movedAt = now, st.stuck = 0, st.liftUntil = 0;
                ++N.climbs;
                dmg::Log("claws %08X: steps up %.0f units", (unsigned)g::Id(a), up);
                Drive(a, st, kStand);
                return;
            }
        }
        // something its rays don't meet (low, or beside it): not this way for 6 s; four ways in a row, the game's again
        ++N.stuck;
        st.lowUntil = now + 5000.0;
        st.bad = (st.bad + 1) & 3;
        st.badWay[st.bad] = st.heading0, st.badAt[st.bad] = now;
        st.movedAt = now;
        dmg::Log("claws %08X: stuck %.0f units from its target at %.0f %.0f %.0f, heading %.0f (facing %.0f); mover %s", (unsigned)g::Id(a), d, p[0],
                 p[1], p[2], st.heading0 * 57.29578f, *(float*)((char*)a + 0x2C) * 57.29578f, Said(a, st).c_str());
        // a swing the way it was going: what holds it may be low, or a loose piece
        const std::string grp = Group(st.group++, IsPerson(a));
        st.aim[0] = p[0] + 120.f * sc * std::sin(st.heading0), st.aim[1] = p[1] + 120.f * sc * std::cos(st.heading0), st.aim[2] = p[2] + 32.f * sc;
        st.power = false, st.roof = false;
        if (TryAttack(a, GroupId(grp)))
            st.lastSwing = st.aimAt = now, ++N.forced;
        if (++st.stuck >= 5)
        {
            st.stuck = 0;
            End(a, st, "stuck");
            st.since = now;
            return;
        }
    }
    auto bad = [&](float h) {
        for (int i = 0; i < 4; ++i)
            if (now - st.badAt[i] < 3000.0 && std::fabs(std::remainder(h - st.badWay[i], 6.2831853f)) < 0.35f)
                return true;
        return false;
    };
    float ahead = b < 0 ? d : b;
    const bool other = way.OtherFirst() && way.other < std::min(d, 170.f * sc);
    if (other || bad(st.heading))
    {
        // something else first (another trailer, a rock): round it, the side it once chose kept
        float room = 0, best = 0, most = 0, mostDeg = 0;
        for (float r : {260.f * sc, 130.f * sc})
        {
            room = r;
            for (float deg : {25.f, 50.f, 75.f, 100.f, 125.f, 150.f, 180.f})
            {
                for (float sgn : {st.detour >= 0 ? 1.f : -1.f, st.detour >= 0 ? -1.f : 1.f})
                {
                    const float h = st.heading + sgn * deg / 57.29578f;
                    if (bad(h))
                        continue;
                    const Way w = BodyWay(a, std::sin(h), std::cos(h), room, st, now);
                    if (w.Open(room - 5.f))
                    {
                        best = sgn * deg;
                        break;
                    }
                    if (w.other > most)
                        most = w.other, mostDeg = sgn * deg;
                }
                if (best != 0)
                    break;
            }
            if (best != 0)
                break;
        }
        if (best == 0 && most > 25.f)
            best = mostDeg, room = most;  // wedged (lab 21 Dec: 30 s against a rock, giving up and starting over): the most open way
        if (best == 0)
        {
            dmg::Log("claws %08X: %08X in the way %.0f units off, no way round", (unsigned)g::Id(a), (unsigned)way.what, way.other);
            End(a, st, "something else in the way");
            st.since = now;
            return;
        }
        if (st.detour == 0)
            dmg::Log("claws %08X: %08X in the way %.0f units off: round it, %.0f degrees", (unsigned)g::Id(a), (unsigned)way.what, way.other, best);
        st.detour = best > 0 ? 1 : -1;
        st.heading += best / 57.29578f;
        ahead = room;
    }
    else if (!way.OtherFirst())
        st.detour = 0;
    st.heading0 = st.heading;
    // Q35: the game keeps a person in a fight facing their target, whatever heading we set (lab 22 Dec: told 336 degrees, they
    // stood at 270 and walked into the wall): off that line they back out or sidestep, as people do in a fight
    int go = 1;
    if (IsPerson(a) && (forced || st.detour != 0))
        go = Sidestep(std::remainder(st.heading - *(float*)((char*)a + 0x2C), 6.2831853f));
    Drive(a, st, (ahead > 260.f && go == 1 ? kRun & ~0xF : kWalk & ~0xF) | go);
}

// Before a save: every one coming in is handed back, so no save holds a mover in manual mode. They start again after.
inline void HandBack()
{
    for (auto& kv : g_state)
        if (kv.second.hold)
        {
            void* a = g::Ref(kv.first);
            if (a && IsActorRef(a) && g::Cell(a))
                End(a, kv.second, "a save");
        }
}

inline void Frame()
{
    if (!S.on || !S.breakThrough)
        return;
    static double last = 0, lastTurn = 0;
    const double now = dmg::NowMs();
    // each frame: those coming in turn to where they are going (the heading setter the path handler uses, vtable +0x2C4)
    const float turn = (float)std::min(100.0, now - lastTurn) * 0.001f * 5.f;
    lastTurn = now;
    for (auto& kv : g_state)
    {
        State& st = kv.second;
        if (!st.hold || st.drive < 0)
            continue;
        void* a = g::Ref(kv.first);
        if (!a || !IsActorRef(a) || !g::Cell(a) || (g::Flags(a) & (0x20u | 0x800u)))
        {
            Hold(kv.first, false);  // gone (its mover with it)
            st = State();
            continue;
        }
        if (Climbing(st, now))
            ClimbStep(a, st, now);
        // While its path counts as failed the game reads the mover's preferred mode, not the one we set (0x009DDB70:
        // +0x70 ? 0x009DD130 : +0x3C), so no walk animation starts and nothing moves it: it stood at the camp for good
        // after "no way" (lab, 21 Dec)
        if (char* m = Mover(a))
        {
            st.failed += m[0x70] != 0;
            m[0x70] = 0;
        }
        const float yaw = *(float*)((char*)a + 0x2C);
        float df = std::remainder(st.heading - yaw, 6.2831853f);
        df = std::max(-turn, std::min(turn, df));
        if (std::fabs(df) > 0.002f)
            ((void(__thiscall*)(void*, float))(*(void***)a)[0x2C4 / 4])(a, yaw + df);
    }
    if (now - last < 150.0)
        return;
    last = now;
    ForEachHighActor([&](void* a) {
        if (Breaks(a))
            Decide(a, now);
        else if (IsPerson(a))
        {
            // put its hammer away (or lost it) on the way in: the game's again
            auto it = g_state.find(g::Id(a));
            if (it != g_state.end() && it->second.hold)
                End(a, it->second, "no weapon for it now");
        }
    });
}

}  // namespace claws
