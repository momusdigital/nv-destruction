// A copy of NV Projectiles' interface (NV Projectiles' core/api.h): keep the two the same.
// NV Projectiles: its interface for other xNVSE plugins (NV Ballistics, NV Destruction). Copy this one file into a
// plugin that uses it; it needs no other file of this mod. 32-bit C ABI, plain structs, each starting with its size so
// either side can grow it (read a field only if `size` covers it).
//
// Getting it (either way gives the same table):
//   - GetProcAddress(GetModuleHandleA("NVProjectiles.dll"), "NVProjectiles_Api"): returns const nvp::Api*;
//   - or the xNVSE message kMsgApi from sender "NVProjectiles" (data: const nvp::Api*), sent at PostLoad to every
//     plugin that registered a listener for "NVProjectiles" in its Load.
// Subscribe before DeferredInit (at PostLoad): that is when this mod decides whether it flies rounds (see Subscribe).
//
// Threads: callbacks run inside this mod's lock, on whichever thread moved the round (the game's projectile update,
// which xNVSE plugins have seen on the main thread and on Havok's). Keep them short; calling back into the Api from a
// callback is fine (the lock is the same thread's). Round snapshots are valid only during the call.
#pragma once
#include <cstdint>

namespace nvp {

const uint32_t kApiVersion = 1;
const uint32_t kMsgApi = 0x4E500001;  // "NP" 1

// A round in flight: one bullet or pellet the game moves as a MissileProjectile, from a record this mod handles
// (projectiles.tsv). A round another plugin started where an earlier one went on (through cover, out of a body) is
// the same shot: Carry links it, and it keeps the earlier one's distance and losses.
struct Round
{
    uint32_t size = sizeof(Round);
    uint32_t id = 0;         // this round's number (1, 2, ...; never reused in a session)
    uint32_t parent = 0;     // the round it goes on from (Carry), 0 for a round that left a weapon
    void* proj = nullptr;    // the projectile reference (valid while the game keeps it)
    void* record = nullptr;  // its BGSProjectile
    void* shooter = nullptr; // projectile +0xFC
    void* weapon = nullptr;  // projectile +0xF8 (the base TESObjectWEAP)
    void* ammo = nullptr;    // the shooter's loaded ammo when it was fired (null if none: creatures, scripts)
    float muzzle[3] = {};    // where the shot left the weapon (the first round's start)
    float pos[3] = {};       // where it is now
    float dir[3] = {};       // its heading at the last move that went anywhere (unit; 0 before its first)
    float metres = 0;        // flown since the muzzle (carried rounds included)
    float seconds = 0;       // game time flown (carried rounds included)
    float realSpeed = 0;     // m/s at the muzzle: its ammo's real speed (ammo.tsv), else its record's (projectiles.tsv)
    float speedShare = 1;    // share of the muzzle speed left now: drag at `metres` times what Carry took off
    float energyShare = 1;   // speedShare squared: share of the muzzle energy left
    float classLossM = 0;    // its drag group's class_loss_m (drag.tsv; 0 none): for NV Ballistics' armor class
    const char* drag = "";   // its drag group's name ("rifle", "pistol", ...; "" none)
};

// Callbacks. user is what was passed to Subscribe.
typedef void (*FireFn)(const Round* r, void* user);                                   // a round left a weapon (once; not for carried rounds)
typedef void (*MoveFn)(const Round* r, const float* from, const float* to, void* user); // after each move: the segment it flew
typedef void (*EndFn)(const Round* r, void* user);                                    // forgotten: gone 10 frames, or ended by range or age

const uint32_t kSubMovesNothing = 1;  // the subscriber doesn't move rounds itself (see Subscribe)

struct Api
{
    uint32_t size = sizeof(Api);
    uint32_t version = kApiVersion;
    // Callbacks for every round (any may be null). `who` names the subscriber for the log ("NVBallistics").
    // An NV Ballistics that still flies rounds itself (its builds before the switch) never subscribes with
    // kSubMovesNothing: if NVBallistics.dll is loaded and hasn't done so by DeferredInit, this mod leaves rounds to it
    // (no hooks, records untouched) so the two never both move one round. Returns false after DeferredInit.
    bool (*Subscribe)(const char* who, uint32_t flags, FireFn fire, MoveFn move, EndFn end, void* user);
    // The round a projectile is (false if it isn't one of ours, or this mod is off). out->size must be set.
    bool (*RoundOf)(void* proj, Round* out);
    // A projectile another plugin just made where `from` goes on (CreateProjectile beyond a cover): it becomes the same
    // shot, carrying `from`'s distance, time and losses, its speed times speedMult (1: unchanged; 0.7: lost half its
    // energy). Call right after making it, before its first move. False if `from` isn't a round of ours.
    bool (*Carry)(void* made, void* from, float speedMult);
    // The drag model, for aim solvers and estimates before a shot: the share of muzzle energy left after `metres`, and
    // the game speed (units/s) it leaves the gun at, for this ammo (or, ammo null or unknown, this projectile record).
    float (*EnergyShareAt)(void* ammo, void* record, float metres);
    float (*LaunchSpeed)(void* ammo, void* record);
    // The gravity every handled record gets ([Flight] fGravity; 1 = the game's), and whether this mod flies rounds.
    float (*Gravity)();
    bool (*Flying)();
};

static_assert(sizeof(void*) != 4 || sizeof(Round) == 96, "Round layout (32-bit game)");
static_assert(sizeof(void*) != 4 || sizeof(Api) == 36, "Api layout (32-bit game)");

}  // namespace nvp

#ifdef _WIN32
typedef const nvp::Api* (*NVProjectilesApiFn)();
#endif
