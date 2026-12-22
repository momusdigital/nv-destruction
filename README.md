# NV Destruction 2.0.0

Breakable open-air cover for Fallout: New Vegas. Rounds punch holes where they hit, walls come apart under fire,
grenades blow gaps you can see and shoot through. What breaks, and how much, depends on the caliber and the round.

A standalone xNVSE plugin: no ESP, no new models, no new textures. Holes are cut into the game's own meshes while you
play, in each object's own texture.

> **AI-made.** The code, tests and documentation were written by AI coding agents (Claude by Anthropic, and Devin),
> directed and play-tested by Momus Digital. The work was checked against the decompiled game code, an automated
> in-game test suite and hands-on play: see [TESTING.md](TESTING.md).

## New in 2.0

- **RVs, trailers, buses and wrecks come apart panel by panel** along their rivet lines. Panels dent where they're
  struck, fold, and fall off; the frame comes down in sections. Boxcars and scrapyard junk walls too.
- **Sheet-metal shacks** (Violet's camp and others like it) break sheet by sheet and board by board. Knock out what
  holds something up and it falls; take enough of a shack and the rest comes down.
- **Door barricades break board by board**, with gaps you can shoot through from the start.
- **Barrels, crates, shelves, ramps and chain-link fences.** Crates come apart into slats and wooden barrels into
  staves; metal barrels dent, take holes and get knocked over; blasts and sledges tear chain-link.
- **Deathclaws break in.** A claw hits like a super sledge, and a deathclaw that can't reach you tears through what's
  in the way. People with sledgehammers, super sledges or power fists do the same.
- **Broken metal has thickness:** torn edges on RVs, wrecks and shacks are folded instead of paper thin.
- **Fixed:** fence parts jumping into the air, dead mesquite breaking like rock, and guns from other mods counting as a
  9mm. The full list is in [CHANGELOG.md](CHANGELOG.md).
- **Containers, beds, doors and trees never break.** What rests on something that goes falls with it.

## What it does

- **Holes sized by the round.** A 5.56 goes through a plank wall and keeps flying. A 9mm stops in the wood, but a few
  into one spot open it. Buckshot chews a spot open up close.
- **Walls give way.** Keep shooting one spot and a ragged, splintered gap opens. Wood around a hole is weakened, so
  holes grow faster once started.
- **Hard cover breaks only to strong rounds.** Concrete barriers and rocks take chips from rifles and chunks from the
  .45-70, .50, Gauss and explosives, but always keep their core.
- **Explosions open walls.** A frag grenade within about 4 m blows a plank barricade apart. Sandbags and cinder block
  need the charge against them.
- **Heavy melee breaks cover.** Sledgehammers, power fists, super sledges and ballistic fists, by the weapon's own
  damage. Blades and fists don't.
- **Pieces fall.** Shoot through the base of a barricade or a post and the top falls. Blasts and rounds shove fallen
  pieces.
- **Everyone sees through the holes.** Your aim, enemy sight and VATS all use them, and enemies break your cover by
  the same rules.
- **Vehicles** have sheet-metal sides and floors: rifle rounds go through, pistol rounds leave holes, a hole big
  enough lets you climb through.
- **Crates, signs, fence corners, posts and beams** break the way they're built. Solid wood splinters. Trees never
  break.
- **Damage lasts** while you're in the area and for three in-game days after. Loading a save makes everything
  breakable whole again.

## Requirements and install

- Fallout: New Vegas 1.4.0.525 (Steam, GOG or Epic) and [xNVSE](https://github.com/xNVSE/NVSE/releases) 6 or later.
  Nothing else.
- Download: [Nexus Mods](https://www.nexusmods.com/newvegas/mods/101160) or the [GitHub release](https://github.com/momusdigital/nv-destruction/releases/latest).
- Install the zip with Mod Organizer 2 or Vortex, or copy its `NVSE` folder into `Data`.
- To check it's running: `Data\NVSE\Plugins\NVDestruction.log` says `NV Destruction 2.0.0`.
- Safe to uninstall at any time: it adds nothing of its own to your saves. Loose items (tins, tools) that drop when
  their shelf or trailer goes stay where they fell, like anything knocked over in the game.

## Options

Everything is in `Data\NVSE\Plugins\NVDestruction.ini` (1 on, 0 off). Each setting is explained there. The main ones:

| Option | Default | What it does |
|---|---|---|
| `bEnabled` | 1 | the whole mod |
| `bRoundsGoOn` | 1 | rounds that go through a wall keep flying |
| `bRaysThroughHoles` | 1 | aiming, enemy sight and VATS see through holes |
| `bPieces` | 1 | cut-off parts fall as objects (100 at most at a time) |
| `bMelee` | 1 | heavy melee breaks cover |
| `bVehicles`, `bVehicleSheets`, `bVehicleOpenings` | 1 | vehicles lose chunks, take holes in their sides, open where you fit |
| `bCrates`, `bSheetShells`, `bPosts`, `bWoodLumps` | 1 | crates, signs and fence corners, posts and beams, solid wood |
| `[RVs] bPanels` | 1 | RVs, buses and wrecks break panel by panel |
| `[Shacks] bShacks` | 1 | sheet-metal shacks, ramps and shelves break piece by piece |
| `[Planks] bPlanks` | 1 | door barricades break by their boards |
| `[Small] bSmall` | 1 | crates, barrels and chain-link fences |
| `[Creatures] bClaws`, `bBreakThrough`, `bPeople` | 1 | deathclaws and people with sledges break through cover |
| `fWoodBlastRadius` | 0.33 | thin wood breaks within this share of a blast's radius |
| `bRims`, `bRagged` | 1 | inside walls of holes, splintered edges |
| `bCollapseShake` | 1 | a light view shake when a heavy piece lands near you |
| `bHits` | 0 | a detailed log for bug reports |

## Compatibility

- **Standalone:** needs only xNVSE. Works alongside JIP LN, JohnnyGuitar, ShowOff, kNVSE, lStewieAl's Tweaks, NVTF,
  the Heap Replacer and NVAC.
- **Visual overhauls:** changes no textures. Cuts carry the object's own texture, normal and parallax maps, so
  texture and mesh replacers carry over into the holes. ENB and ReShade don't touch geometry.
- **New Vegas RTX:** works with its default settings. Some holes can show a moment late under path tracing.
- **Plugins that patch the same spots:** the mod checks each spot first. If another plugin got there first, that one
  feature stays off and the log says so.
- **Tale of Two Wastelands:** not tested.
- The full list of mods it was tested with is in [TESTING.md](TESTING.md).

## Known limits

- **Open-air cover only:** the walls of buildings you can enter, doors, the ground and cliffs never break.
- **Most enemies don't walk through new openings.** They see and shoot through them. Deathclaws and people with
  sledges do come through.
- **Distant objects don't show damage** (the game draws separate far-away models).
- A bullet mark can float over a hole cut after it until the game fades it.

## Contributing

Bug reports, patches, translations and compatibility fixes are welcome: see [CONTRIBUTING.md](CONTRIBUTING.md). AI
help in contributions is fine; say so in the pull request.

## Credits and licence

- Momus Digital: design, direction and play-testing.
- AI coding agents (Claude, Devin): code, tests and documentation.
- The xNVSE team, for xNVSE. Bethesda Softworks and Obsidian Entertainment, for Fallout: New Vegas.

MIT licence. Source: https://github.com/momusdigital/nv-destruction. Please don't reupload the DLL elsewhere: link to
the Nexus page or the GitHub release.

## Building from source

- `build.sh`: the plugin DLL with the mingw-w64 i686 cross-compiler (no xNVSE SDK needed: the few engine calls it makes
  are by address, for FalloutNV.exe 1.4.0.525). Install it into `Data\NVSE\Plugins\` with `NVDestruction.ini` and
  `data\` as the folder `NVDestruction\`.
- `tests/run.sh`: host tests of the cutter, the rules and the damage record (any C++17 compiler, no game needed).
- Code built with `-DNVD_TESTBUS` adds lab commands for automated in-game tests; it needs a test harness that is not
  part of this repository.
