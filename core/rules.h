// NV Destruction: the rules (DESIGN.md 2-4). Plain C++, host-tested by tests/test_rules.cpp.
//
// Units: the game's, 70 to the metre (a 10 cm grid square is 7 units). Energies in joules, pressures in kPa.
#pragma once
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace nvd {

constexpr float kUnitsPerM = 70.f;
constexpr float kCell = 7.f;               // one grid square, 10 cm (DESIGN.md 2)
constexpr float kThroughKept = 0.67f;      // a round through keeps 0.67 of its energy (ballistics through_cover_damage_left)
// nv-visuals patch 4 (17 Dec, the creator's call after a minigun session): bullet holes at least about 4 cm across
// (1.4 units; it was 0.75, about 2 cm, which the creator couldn't see at 2-5 m under path tracing rendered at 720p).
constexpr float kMinHoleRadius = 1.4f;     // units: about 2 cm, so a hole can be seen at all

enum class Shape { Panel, Lump };

struct Material
{
    const char* name;
    int holeClass;     // a round of this class or more goes through (99: none do)
    float cellJ;       // a grid square opens past this energy
    float kPa;         // a blast opens squares (or bites a lump) above this pressure
    int biteGate;      // lumps: bites from this class (99: explosives only)
    float biteMinJ;    // lumps: the smallest bite needs this energy
    bool panelOk, lumpOk;
    int chipGate = 99;      // lumps: below the bite gate, rounds of this class or more take a small chip (99: none)
    float chipMinJ = 1e30f; // ... from this energy
    bool roundHoles = false; // lumps: that chip is a bullet hole the round's own size (HoleRadius), not a dent (cars, M4)
};

constexpr float kFrameKPa = 350.f;  // a chain-link fence's steel posts and rails: as sheet metal

// Materials (DESIGN.md 2 and 4). Thin wood 2,250 J: four 5.56 rounds open a square (4 x 590 J),
// two .308 (2 x 1,130 J), five 9mm stopped (4 x 550 J don't); rock: the smallest bite 15,000 J.
// Panels' blast thresholds retuned 17 Dec (the creator, after the before/after video: "thats a perfect retune of the
// explosives"): thin wood 35 -> 280, sheet metal 70 -> 350, sandbag 150 -> 750, cinder block 200 -> 1,000 kPa. A frag
// 1 m from a plank wall now opens a hole about 1 m across, not the wall; charges unchanged (explosions.tsv).
inline const std::vector<Material>& Materials()
{
    static const std::vector<Material> m = {
        {"thin wood", 2, 2250.f, 280.f, 99, 1e30f, true, false},
        {"heavy wood", 6, 8000.f, 100.f, 99, 1e30f, true, false},
        {"sheet metal", 3, 3000.f, 350.f, 99, 1e30f, true, false},
        // Q36 (the creator, 22 Dec: "or fences, making it so that those can be destructible"): a chain-link fence's mesh; its
        // posts and rails are Record::frame (kFrameKPa). A frag 1 m away opens it about 2 m across. Rounds pass it by
        {"chain-link", 99, 1e30f, 120.f, 99, 1e30f, true, false},
        {"sandbag", 99, 6000.f, 750.f, 99, 1e30f, true, false},
        {"cinder block", 99, 9000.f, 1000.f, 99, 1e30f, true, false},
        // patch (the creator, 14 Dec: "a Gauss rifle for sure, or explosive 50 cal should take chunks out of a car"):
        // class 6 rounds from 10,000 J bite a car (Gauss, AP .50); explosive rounds blast it as before
        // M4 (the creator, 19 Dec, audit/MATERIALS.md): small arms put bullet holes in car bodies, the round's own size
        // (class 1 up, from 100 J: everything but a BB gun); Gauss and .50 AP still bite, explosives blast
        {"car", 3, 4000.f, 120.f, 6, 10000.f, true, true, 1, 100.f, true},
        // NV Ballistics' patch (the creator, 14 Dec: "the Ranger Sequoia should take chunks out of concrete barriers"):
        // chunks by energy from class 3 (.45-70 4,600 J, .50, gauss), chips from class 2 down to 300 J (pistols, 5mm, 5.56)
        {"concrete", 99, 12000.f, 400.f, 3, 4000.f, true, true, 2, 300.f},
        // patch (the creator, 14 Dec): the Sequoia's .45-70 (class 3, 4,600 J), the .50 and AP rounds bite rock, the
        // Sequoia's about the size the .50's used to be; Gauss and explosive rounds much bigger (record.h)
        {"rock", 99, 15000.f, 700.f, 3, 4000.f, false, true},
        {"glass", 0, 50.f, 5.f, 99, 1e30f, true, false},
        // D21 (the creator, 19 Dec, audit/MATERIALS.md M1 (a)): wood that is a lump (a plank pile, a wall chunk, a deck
        // block) chips like concrete: pistols splinter a dent from 300 J, rifles bigger ones (ChipRadius grows with the
        // energy), bites only from class 5 at 8,000 J (the .50: about 37 cm across; Gauss bigger); blasts bite it from
        // thin wood's 280 kPa. Posts and beams are panels along their length instead (game_damage.h WoodLump)
        {"solid wood", 99, 8000.f, 280.f, 5, 8000.f, false, true, 1, 300.f},
    };
    return m;
}

inline const Material* MaterialByName(const std::string& n)
{
    for (const Material& m : Materials())
        if (n == m.name)
            return &m;
    return nullptr;
}

// The game's surface material (Hit +0x20, the Havok material list) to ours, by shape. Null: not breakable.
// Numbers: the ballistics mod's materials.tsv (FalloutNV.exe material strings).
inline const Material* MaterialFor(int havok, Shape s)
{
    const char* n = nullptr;
    switch (havok)
    {
    case 9: n = s == Shape::Panel ? "thin wood" : "solid wood"; break;   // WOOD (D21: lumps chip and bite)
    case 12: n = s == Shape::Panel ? "heavy wood" : "solid wood"; break; // HEAVY WOOD
    case 16: case 17: case 23: n = "sheet metal"; break;                 // HOLLOW METAL, SHEET METAL, BARREL
    case 20: case 22: n = "car"; break;                                  // VEHICLE BODY, VEHICLE PART HOLLOW
    case 3: n = "glass"; break;                                          // GLASS
    case 1: case 18: case 2: n = s == Shape::Panel ? "sandbag" : nullptr; break;  // CLOTH, SAND, DIRT walls: sandbags
    case 19: n = "concrete"; break;                                      // BROKEN CONCRETE
    case 0: case 10: n = s == Shape::Panel ? "cinder block" : "rock"; break;      // STONE, HEAVY STONE
    default: return nullptr;                                             // metal, organic, skin, water...
    }
    if (!n)
        return nullptr;  // dirt, sand or cloth on a lump: nothing (a std::string from a null name threw, uncaught: the
                         // 16 Dec crash, a stray round into a canyon rubble pile, whose surface is dirt; found 17 Dec)
    const Material* m = MaterialByName(n);
    if (!m)
        return nullptr;
    if ((s == Shape::Panel && !m->panelOk) || (s == Shape::Lump && !m->lumpOk))
        return nullptr;
    return m;
}

// D21: wood that grows (Joshua trees and yuccas are statics with WOOD collision, about 7,600 placed), never breaks.
// Path in lower case.
inline bool PlantModel(const std::string& lowerPath)
{
    if (lowerPath.rfind("landscape\\", 0) == 0 || lowerPath.find("\\plants\\") != std::string::npos ||
        lowerPath.find("\\trees\\") != std::string::npos)
        return true;
    for (const char* w : {"tree", "plant", "yucca", "joshua", "cactus", "shrub", "bush", "stump", "mesquite"})
        if (lowerPath.find(w) != std::string::npos)
            return true;
    return false;
}

// What grows, by where the game keeps it, whatever its collision is made of: some trees' is stone.
inline bool Grows(const std::string& lowerPath)
{
    for (const char* w : {"landscape\\trees\\", "landscape\\plants\\", "\\trees\\", "\\plants\\", "creosotebush", "bonetrees", "xanderroot", "camplog"})
        if (lowerPath.find(w) != std::string::npos)
            return true;
    return lowerPath.rfind("trees\\", 0) == 0 || lowerPath.rfind("plants\\", 0) == 0;
}

// D21: a wood lump this long for its width is a post or a beam (a fence post 10 x 10 x 117 units), broken as a panel
// along its length, so a post shot through near its base falls (the panels' support, D11 and D18). Extents sorted
// small to big, in units.
constexpr float kPostRatio = 3.f, kPostAcross = 30.f;  // longest at least 3 times the middle; the middle at most 43 cm
inline bool PostShape(float small, float mid, float big) { return small > 0 && mid <= kPostAcross && big >= kPostRatio * mid; }

// New Vegas gives concrete the STONE material, like rocks: jersey barriers, cinder blocks (audit/CONCRETE.md: 164 of the
// concrete-like models are STONE, BROKEN CONCRETE is the rubble piles'). A stone lump is rock only when its model is
// one: a path with rock, boulder or cliff in it, or under landscape. Path in lower case, as the game stores it.
inline bool RockModel(const std::string& lowerPath)
{
    return lowerPath.rfind("landscape\\", 0) == 0 || lowerPath.find("rock") != std::string::npos ||
           lowerPath.find("boulder") != std::string::npos || lowerPath.find("cliff") != std::string::npos;
}
constexpr int kStone = 0, kHeavyStone = 10, kBrokenConcrete = 19;
inline int SortStone(int havok, Shape s, const std::string& lowerPath)
{
    if ((havok == kStone || havok == kHeavyStone) && s == Shape::Lump && !RockModel(lowerPath))
        return kBrokenConcrete;
    return havok;
}

struct Round
{
    float energy = 0;     // joules at the muzzle (one pellet for shot)
    int cls = 0;          // the ballistics mod's class 0-6
    float diameterMm = 9;
    int pellets = 1;
    bool heat = false;    // lasers and plasma: holes, no splinters
};

// A gun the tables don't know (another mod's, or one of the game's own uniques): its round judged by the game's records:
// the projectile's kind and speed, the weapon's skill, attack animation, damage a shot and pellets. Against the 150 guns
// the tables do know: 117 land in their class, 137 within one of it, 137 within twice their energy. What isn't shot (spit,
// flames, thrown weapons, grenades and rockets: their blast does the work) stays a light pistol round, as before.
inline Round JudgeRound(int kind, bool explodes, float speed, bool energyWeapon, int anim, float damage, int pellets)
{
    Round r;
    auto as = [&](int cls, float joules, float mm) { r.cls = cls, r.energy = joules, r.diameterMm = mm; };
    if (anim >= 10 || kind == 2 || kind == 8 || (kind == 1 && speed < 5500) || (explodes && speed < 30000))
        as(1, 500, 9);
    else if (kind == 4 || kind == 16)  // a beam
        as(3, 1500, 6), r.heat = true;
    else if (energyWeapon && speed >= 50000)  // gauss
        as(6, 40000, 12);
    else if (energyWeapon)  // plasma
        as(3, 3000, 15), r.heat = true;
    else if (pellets > 2)
        as(0, 280, 8), r.pellets = pellets;
    else if (anim == 3 || anim == 4 || speed < 30000)  // pistols, submachine guns
        damage < 20 ? as(1, 548, 9) : damage < 25 ? as(1, 845, 10) : damage < 36 ? as(2, 1000, 10) : damage < 56 ? as(3, 1580, 11) : as(3, 5160, 12);
    else if (speed >= 52000)
        damage < 90 ? as(4, 3432, 8) : as(5, 16634, 13);
    else if (anim == 8 || damage < 14)
        as(4, 640, 5);
    else
        damage < 38 ? as(3, 1767, 6) : damage < 56 ? as(3, 1580, 11) : damage < 90 ? as(3, 5160, 12) : as(5, 16634, 13);
    return r;
}

// An explosion the tables don't know (another mod's), as kg of TNT by its record's damage and radius: on the game's own
// high explosives 0.4 to 1.2 times the tables' (frags, 25 and 40 mm, C4), missiles and mini nukes less (0.1 to 0.5).
inline float JudgeBlast(float damage, float radius)
{
    if (!(damage > 0) || !(radius > 0))
        return 0.f;
    const float r = std::max(1.f, radius / 900.f);
    return std::min(10.f, 0.25f * std::pow(damage / 125.f, 1.5f) * r * r);
}

// Hole radius for a round through: 1.5 times its width (DESIGN.md 3, rule 3), at least about 1 cm across.
inline float HoleRadius(const Round& r) { return std::fmax(kMinHoleRadius, 1.5f * r.diameterMm / 10.f / 100.f * kUnitsPerM * 0.5f); }

// ---------------------------------------------------------------------------------------------------------------
// Blast pressure: the fit the ballistics mod uses for people (DESIGN.md 4), on the scaled distance Z = R / W^(1/3)
// (R metres, W kg TNT). Frag grenade 0.25 kg: 594 kPa at 0.8 m, 356 at 1 m, 73 at 2 m, 32 at 3 m.

inline float Pressure(float kg, float metres)
{
    static const float Z[] = {1.27f, 1.587f, 3.175f, 4.762f};
    static const float P[] = {594.f, 356.f, 73.f, 32.f};
    if (kg <= 0)
        return 0;
    float z = std::fmax(0.05f, metres) / std::cbrt(kg);
    int i = 0;
    if (z <= Z[0])
        i = 0;
    else if (z >= Z[3])
        i = 2;
    else
        while (i < 2 && z > Z[i + 1])
            ++i;
    float slope = std::log(P[i + 1] / P[i]) / std::log(Z[i + 1] / Z[i]);
    return P[i] * std::pow(z / Z[i], slope);
}

// The distance within which a charge opens a material (for the design table and tests).
inline float OpensWithin(float kg, float kPa)
{
    float lo = 0.01f, hi = 200.f;
    for (int it = 0; it < 60; ++it)
    {
        float m = 0.5f * (lo + hi);
        (Pressure(kg, m) > kPa ? lo : hi) = m;
    }
    return lo;
}

// Lumps: a bite's radius in units from the energy over the material's smallest bite (volume grows with energy).
// The smallest bite is 10 units across its middle (about 14 cm), so a gauss round's 40,000 J on rock (2.7 times the
// smallest) takes one about 14 units in radius: 40 cm across (DESIGN.md 3, rule 6).
constexpr float kBiteR0 = 10.f;
// Chips (concrete, class 3-4: the creator, 13 Dec): a shallow ragged dent, its sphere 2.6 units in radius at the
// material's chip energy, centred 0.3 radii outside the face, so it is about 8 cm across and 3.5 cm deep (5.56: 3.0
// units, .308: 3.7). At most kMaxChips per object. A round into an earlier chip grows it (kChipGrown); into a bite, only
// the game's mark.
constexpr float kChipR0 = 2.6f, kChipRMax = 4.f;
constexpr float kChipGrown = 5.5f;  // rounds into the same dent widen and deepen it, up to this (about 15 cm across)
constexpr int kMaxChips = 64;
// patch: the gate (minJ) is the material's, the size keeps its old scale (kChipR0 at 1,200 J)
constexpr float kChipRefJ = 1200.f;
inline float ChipRadius(float energy, float minJ) { return energy < minJ ? 0.f : std::fmin(kChipRMax, kChipR0 * std::cbrt(energy / kChipRefJ)); }
inline float BiteRadius(float energy, float minJ) { return energy < minJ ? 0.f : kBiteR0 * std::cbrt(energy / minJ); }

// ---------------------------------------------------------------------------------------------------------------
// Q2 (the creator, 17 Dec): heavy melee breaks cover, on a scale set by the weapon's own damage (its record's base
// damage, so the order always follows the game). Two scales, as the game has two skills and the creator's rows pair a
// melee weapon with an unarmed one of different damage: melee weapons from the sledgehammer (24) to the super sledge
// (70), unarmed from the power fist (40) to the ballistic fist (80). At the first: a patch about 30 cm across in a plank
// wall, a gap about 15 cm in sheet metal, small chips in concrete and rock; at the second: 50 cm, 30 cm, bigger chips.
// Below the first nothing (knives, fists); between them in proportion; past the second on the same line, up to 1.75
// steps (the thermic lance, 100: about 63 cm). A power attack: 1.5 times the size. Never a bite.
struct Swing
{
    float woodCm = 0, metalCm = 0;  // the opening's diameter in a plank wall and in sheet metal
    float chipR = 0;                // a chip's radius in concrete and rock (units)
    float t = -1;                   // where it lands on its scale (0 the first row, 1 the second; below 0: nothing)
};
constexpr float kSwingMeleeLo = 24, kSwingMeleeHi = 70, kSwingUnarmedLo = 40, kSwingUnarmedHi = 80, kSwingMaxT = 1.75f;
constexpr float kSwingPower = 1.5f;
// weaponType: the game's (0 hand to hand, 1 one-handed melee, 2 two-handed melee; guns: nothing). blade: the record's
// impact data set is a blade's (knife or sword impacts). Q6 (the creator, 17 Dec): "One-handed blades never break cover,
// whatever their damage: knives, machetes, katana, cleavers": one-handed and a blade, nothing (two-handed blades stay
// on the damage rule).
inline Swing MeleeSwing(int weaponType, float damage, bool power, bool blade = false)
{
    Swing s;
    if (weaponType < 0 || weaponType > 2 || (weaponType == 1 && blade))
        return s;
    const float lo = weaponType == 0 ? kSwingUnarmedLo : kSwingMeleeLo, hi = weaponType == 0 ? kSwingUnarmedHi : kSwingMeleeHi;
    if (damage < lo)
        return s;
    s.t = std::fmin(kSwingMaxT, (damage - lo) / (hi - lo));
    const float m = power ? kSwingPower : 1.f;
    s.woodCm = (30.f + 20.f * s.t) * m;
    s.metalCm = (15.f + 15.f * s.t) * m;
    s.chipR = std::fmin(kChipGrown, (2.8f + 2.2f * s.t) * m);
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Q1 (the creator, 17 Dec: "lets try a view shake of our own to see what that looks like"): a falling piece shakes the
// view through the game's own camera shake (0x008D1960), sized by its weight. The game's shake takes one number, its
// strength (1 at most), and fades it out by distance itself: full out to max(2000 x strength, 300) units, then down to
// nothing over 2500 x strength more (fCameraShakeDistFadeStart, fCameraShakeDistMin, fCameraShakeDistFadeDelta). Ours:
// 0.2 for the 137 kg barricade top, growing with the cube root of the weight, at most 0.6; nothing under 25 kg. So the
// barricade top shakes the view lightly out to about 6 m and not at all past about 13 m; a 2 t wall section out to
// about 31 m. It lasts 0.5 s for the barricade top, longer for heavier pieces (the game's own explosions: 1.25 s).
struct Shake
{
    float strength = 0;  // what the game's shake is given (before its distance fade)
    float felt = 0;      // after the fade, at the distance asked
    float seconds = 0;
};
constexpr float kShakeRefKg = 137.f, kShakeRef = 0.2f, kShakeMax = 0.6f, kShakeMinKg = 25.f;
inline Shake CollapseShake(float kg, float distUnits)
{
    Shake s;
    if (kg < kShakeMinKg)
        return s;
    s.strength = std::fmin(kShakeMax, kShakeRef * std::cbrt(kg / kShakeRefKg));
    s.seconds = std::fmin(1.25f, 0.5f * s.strength / kShakeRef);
    const float start = std::fmax(2000.f * s.strength, 300.f), delta = 2500.f * s.strength;
    if (distUnits <= start)
        s.felt = s.strength;
    else if (distUnits < start + delta)
        s.felt = s.strength * (1.f - (distUnits - start) / delta);
    return s;
}

}  // namespace nvd
