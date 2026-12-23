# NV Destruction changelog

## 2.1.0

- **Set how tough things are.** The INI has a new `[Toughness]` section with one number per kind of object: RVs and wrecks,
  shacks, door barricades, wood, sheet metal, barrels, crates, chain-link, cars, concrete, rocks, and one for everything.
  1 is as before, 2 twice as tough, 0.5 half. The README lists them with examples.
- **Numbers in the INI can use a decimal comma** (0,5 as well as 0.5). A comma used to cut the number off.

Updating from 2.0.0: replace the old files. An old INI still works, with everything at 1; copy the `[Toughness]` section into
it to use the new settings.

## 2.0.0

- **RVs, trailers, buses and wrecks come apart panel by panel** along their rivet lines. Panels dent, take holes, fold
  and fall off, and the frame comes down in sections. Boxcars and scrapyard junk walls too.
- **Sheet-metal shacks, ramps and shelves** break sheet by sheet and board by board. What rested on them falls too.
- **Door barricades** break board by board, and rounds pass the gaps between the boards from the start.
- **Crates, barrels and chain-link fences** break: crates into slats, wooden barrels into staves. Metal barrels dent, take
  holes and get knocked over.
- **Deathclaws and people with sledgehammers, super sledges or power fists** break through cover to reach you.
- **Graffiti, posters and flat signs** fall with the panel they are on.
- **Torn metal has folded edges** on RVs, wrecks and shacks.
- **Up to 100 fallen pieces** stay in the world (was 40).
- **Much smaller frame drops** when a lot breaks at once.

Fixed:

- Fence parts you cut loose no longer jump into the air or hang there.
- Withered mesquite trees no longer break like rock. Trees never break.
- Guns from other mods, and some of the game's unique guns, now hit cover by their own strength instead of as a 9mm.
  Explosives from other mods now damage cover.
- Aiming, enemy sight and VATS no longer pass through someone standing in a gap.
- With `bPieces=0`, broken cover no longer leaves invisible walls.
- Running out of memory in a big mod list drops that one hit instead of closing the game.
- Fallen pieces no longer hurt you as you brush past them.
- Loading a save makes everything breakable whole again.

Updating from 1.0.0: replace the old files. An old INI still works; the new one lists the new options.

## 1.0.0 (first public release)

Breakable open-air cover for Fallout: New Vegas, by caliber and round type. Needs only xNVSE.

- **Holes where the round hits**, sized by the round: rifle rounds go through wood and sheet metal and keep flying;
  pistol rounds stop in wood but wear it down; buckshot stops but chews a spot open up close.
- **Walls give way** where they've taken enough: keep shooting one spot of a fence and it opens there, with ragged,
  splintered edges. Squares next to a hole are weakened, so holes grow faster once they've started.
- **Hard cover breaks only to strong rounds**: concrete takes small chips from rifles and chunks from the .45-70, .50,
  Gauss and explosive rounds; rocks placed in the world (up to about 20 m) lose chunks the same way. A rock or barrier
  never loses its core, so it stays cover.
- **Explosions blow openings** by pressure and by the game's own blast radius: a frag grenade within about 4 m blows
  a plank barricade apart; a missile wrecks walls further out.
- **Heavy melee breaks cover**: sledgehammers, power fists, super sledges and ballistic fists, by the weapon's own
  damage. Knives, one-handed blades and fists never.
- **Pieces fall**: shoot through the base of a fence, or shoot most of a row away anywhere up it, and the part above tips
  over and stays on the ground (40 per area). Bits with nothing holding them drop instead of hanging in the air.
  Blasts and bullets shove them. A light view shake when a piece comes down near you.
- **You see and shoot through the holes**, and so do enemies (aiming, AI sight, VATS). Enemies break your cover by the
  same rules.
- **Cars and trucks** have sheet-metal sides and floors: rifle rounds punch through them, pistol rounds leave bullet
  holes in the body, Gauss rounds, .50 rounds and explosives tear chunks out. Shoot or blow a hole big enough and you
  can walk or jump through it. Wooden carts break as wood.
- **Crates, signs and fence corners**: closed crates fall apart into their boards once shot up or blown (crates with
  a lid that opens stay whole); stop and speed signs, angled signs, picket fence corners, road blocks and targets take
  holes on their flat faces; posts and beams break like boards (shoot a post through near its base and the top
  falls); solid wood such as cable spools splinters and takes chunks from .50 and Gauss rounds. Trees never break.
- **Every bullet hole stays**: a big object is drawn in pieces, so holes are never merged away however much you shoot.
- **Explosions break wood out to a third of the game's own blast radius** (a 40 mm grenade about 3.5 m), with
  weakened wood around that; only objects a blast can reach are read, so the first blast in a spot doesn't stall.
- Damage stays while you're in the area and when you come back within three days (the game's own cell reset); loading
  a save makes everything whole again.
- Works with the game's bullet decals on (they used to stop holes from appearing after the first hit in pre-release
  builds), with mesh replacers (tested: MAC-TEN, Sandstone Desert, Physically Based Vehicles) and with New Vegas Reloaded. New Vegas RTX works with its default settings.
