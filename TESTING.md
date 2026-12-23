# How NV Destruction was tested

NV Destruction was written by AI coding agents (Claude by Anthropic, and Devin) and directed by Momus Digital. Because
the code is AI-written, it was checked in four ways before release, and 2.0 was also reviewed by two separate AI
reviewers told to look for bugs. 2.1 changed how much hits do, so its checks centred on that. This page covers 2.1.0 and
2.0.0, with 1.0.0's results where they differ.

## 1. Against the game's own code

The plugin hooks a handful of places in FalloutNV.exe 1.4.0.525: where rounds hit, where explosions land, melee
swings, collision rays and cell loading. Each hook was planned from the decompiled game code. For each hooked
function the agents mapped every function it calls, and every path that reaches the same result without passing the
hook, so beams, pellets, explosions, melee and VATS each get handled. Game settings and records were read with the
values the game actually uses. Before a hook is written, the mod checks the bytes at that spot, so it won't overwrite
another plugin's patch.

## 2. Host tests (no game needed)

`tests/run.sh` runs 678 tests (435 in 2.0.0, 317 in 1.0.0) of the mesh cutter, the material rules, the damage record, panels and
boards, piece collapse and blast reach, on any C++17 compiler. The cutter was also run on damaged and random meshes.

## 3. The automated in-game suite

A test build of the plugin (`-DNVD_TESTBUS`) takes commands from a test harness, which isn't part of this
repository. The harness runs the real game and fires real weapons with the game's own `FireWeapon`, or sends hits
straight at a chosen spot. It throws grenades, swings melee, saves and loads, and spawns enemies. Every check reads
the result from the game's state: the mod's damage records, the Havok physics world, object positions and the rays
the game casts. None of them are judged from screenshots.

It covers rounds, rules, blasts, rocks and concrete, rays through holes, stress (long minigun fire), enemies shooting
through cover, collapse and falling pieces, area reset, save and load, melee, vehicles, crates, signs and posts. 2.0
added RVs and wrecks, shacks, door barricades, barrels and chain-link, deathclaws and people breaking in, and frame
times.

**2.0.0: about 480 checks, 470 passed and 11 failed.** Eight of the failures are small issues known before the release.
The other three (a bus's front panel, a fixed barrel tipping over, people with sledges getting into a trailer in time)
come and go from run to run, on earlier builds too. No crashes or memory faults were logged. The released DLL then
passed its own shorter runs, 9 of 9 with the usual plugins and 9 of 9 with xNVSE alone.

**2.1.0:** 501 checks, 489 passed and 12 failed. Eight are small issues known from 2.0.0. Two
come and go on 2.0.0 too. Two were faults in the new checks for `[Toughness]`; with those corrected, they pass. With everything at 1, 183,000 random hits gave
exactly the same result as 2.0.0's code. At 0.1 and at 100 the game ran without crashes or memory faults. The player
build passed its own run, 5 of 5, at the default settings and with everything twice as tough. It wasn't run again with xNVSE
alone: 2.1.0 adds no hooks and no dependencies.

**1.0.0:** 107 of 107 checks.

Known and still open in 2.0.0 and 2.1.0: some fences stay up after being cut at the foot, some intact cars have paper-thin edges,
a fallen prop can shift a little when you leave the area and come back, and people with sledges can take a minute or
more to break into a trailer.

## 4. Play-testing

Momus Digital played 2.0's features while they were being built, in the regular game and in a heavily modded,
path-traced one. The fixes from the final review and the last fix for how things look after a load came after that, and
were checked by the automated suite only. 2.0 wasn't played in VR; 1.0 was. 2.1's settings were
tried by hand in a short session in the regular game, with RVs at the highest number. Bugs found in play (holes that didn't
show under path tracing, a crash after loading, walls you could walk through after a load, frame stalls under minigun fire)
were traced in the game code, fixed and added to the suite.

## Hardware

| Setup | CPU | GPU | RAM | System |
|---|---|---|---|---|
| Automated suite and regular play (2.0) | AMD Ryzen AI Max+ 395 | Radeon 8060S (integrated) | 128 GB | Ubuntu 26.04, Wine 10 and Proton |
| Automated suite and VR (1.0) | AMD Ryzen 7 9850X3D | AMD Radeon RX 7800 XT | 32 GB | Ubuntu 24.04, Wine 9 and Proton |
| Path-traced play | Intel Core Ultra 9 285K | NVIDIA GeForce RTX 5090 (32 GB) | 64 GB | Ubuntu 24.04, Proton |
| VR headset | | | | Meta Quest 3 with FNVVR Reborn (pre-release) |

Windows itself wasn't tested. The game ran under Wine and Proton, which run the same Windows build of the game and
the plugin.

## Mods tested with

**Automated suite:** xNVSE 6.4.9, JIP LN 57.30, JohnnyGuitar, kNVSE, lStewieAl's Tweaks and NVAC; for 1.0.0 also separate runs
with MAC-TEN, Sandstone Desert, Physically Based Vehicles and New Vegas Reloaded 4.0 beta 4.

**Path-traced play:** about 170 mods (210 archives, 63 plugins), all at once: the
[Viva New Vegas](https://vivanewvegas.moddinglinked.com/) base, a full texture and mesh remaster and New Vegas RTX.

- **Engine and fixes:** [xNVSE](https://github.com/xNVSE/NVSE), [FNV 4GB Patcher 1.5](https://www.nexusmods.com/newvegas/mods/62552), [NVTF 10.61](https://www.nexusmods.com/newvegas/mods/66537), [New Vegas Heap Replacer 4.3](https://www.nexusmods.com/newvegas/mods/69779), [FNV Mod Limit Fix v7](https://www.nexusmods.com/newvegas/mods/68714), [JIP LN 57.30](https://www.nexusmods.com/newvegas/mods/58277), [JohnnyGuitar 5.28](https://www.nexusmods.com/newvegas/mods/66927), [ShowOff 1.84](https://www.nexusmods.com/newvegas/mods/72541), [lStewieAl's Tweaks 10.05 + VNV INI](https://www.nexusmods.com/newvegas/mods/66347), [kNVSE v47](https://www.nexusmods.com/newvegas/mods/71336), [Yvile's Crash Logger 5.17a](https://www.nexusmods.com/newvegas/mods/82540), [YUP 14.1](https://www.nexusmods.com/newvegas/mods/51664), [NVMIM 1.14](https://www.nexusmods.com/newvegas/mods/74295), [SMIM v29](https://www.nexusmods.com/newvegas/mods/82042), [MAC-TEN 16](https://www.nexusmods.com/newvegas/mods/83815), [ITEM 3.0](https://www.nexusmods.com/newvegas/mods/85622)
- **Base fixes the packs build on:** [Unofficial Patch NVSE Plus](https://www.nexusmods.com/newvegas/mods/71239), [Supplementary Fixes and Tweaks](https://www.nexusmods.com/newvegas/mods/98514), [lStewieAl's Engine Optimizations](https://www.nexusmods.com/newvegas/mods/80993), [Combat Lag Fix (NVSE)](https://www.nexusmods.com/newvegas/mods/71973), [PipBoyOn Node Fixes](https://www.nexusmods.com/newvegas/mods/81775), [Iron Sights Aligned](https://www.nexusmods.com/newvegas/mods/81933)
- **Terrain, rocks, roads:** [Landscape Textures Overhaul - with parallax and TTW support](https://www.nexusmods.com/newvegas/mods/98678), [Interior Textures Overhaul](https://www.nexusmods.com/newvegas/mods/99405), [Sandstone Desert](https://www.nexusmods.com/newvegas/mods/88796), [Sandy Roads](https://www.nexusmods.com/newvegas/mods/87662), [Decent Rock Rubble](https://www.nexusmods.com/newvegas/mods/94161), [Decent Rubble Piles](https://www.nexusmods.com/newvegas/mods/88125), [Decent Wasteland Debris](https://www.nexusmods.com/newvegas/mods/98671), [Decent Muck Pools](https://www.nexusmods.com/newvegas/mods/88457), [Remastered Quarries](https://www.nexusmods.com/newvegas/mods/76632)
- **Architecture, clutter, furniture, vehicles:** [Physically Based Texturing - A Modern Texture Pack](https://www.nexusmods.com/newvegas/mods/94227), [Physically Based Collection](https://www.nexusmods.com/newvegas/mods/77524), [Physically Based Collection 2](https://www.nexusmods.com/newvegas/mods/85122), [Micro Clutter](https://www.nexusmods.com/newvegas/mods/74267), [Physically Based Wood Crates](https://www.nexusmods.com/newvegas/mods/76089), [Physically Based Chems](https://www.nexusmods.com/newvegas/mods/78798), [Physically Based Kitchenware](https://www.nexusmods.com/newvegas/mods/79541), [Physically Based Parkware](https://www.nexusmods.com/newvegas/mods/79684), [Physically Based Beverages](https://www.nexusmods.com/newvegas/mods/80546), [Physically Based Terminals](https://www.nexusmods.com/newvegas/mods/84386), [Physically Based Mail](https://www.nexusmods.com/newvegas/mods/89869), [Physically Based Vehicles](https://www.nexusmods.com/newvegas/mods/87590), [Suburban Furniture HD Collection](https://www.nexusmods.com/newvegas/mods/92166), [Chairs HD Collection](https://www.nexusmods.com/newvegas/mods/93204), [Bathroom Essentials HD Collection](https://www.nexusmods.com/newvegas/mods/95647), [Wasteland Beds HD Collection](https://www.nexusmods.com/newvegas/mods/94876), [Hospital Clutter HD Collection](https://www.nexusmods.com/newvegas/mods/98609), [Vault Doors HD Collection](https://www.nexusmods.com/newvegas/mods/97836), [Vault Interior Doors HD Collection](https://www.nexusmods.com/newvegas/mods/100154), [Begin Again - Dead Money Furniture Mesh Replacers](https://www.nexusmods.com/newvegas/mods/89174), [Sierra Madre Reskinned](https://www.nexusmods.com/newvegas/mods/79682), [Industrial Pipes Remade](https://www.nexusmods.com/newvegas/mods/87080), [Sewer Lid Remade](https://www.nexusmods.com/newvegas/mods/101017), [MGs Neat Clutter Retextures](https://www.nexusmods.com/newvegas/mods/42551), [New Vegas Graffiti Redone - AIO](https://www.nexusmods.com/newvegas/mods/90654)
- **Signs, posters, small props, menus:** [Billboards HD Remade](https://www.nexusmods.com/newvegas/mods/83464), [Posters HD Remade](https://www.nexusmods.com/newvegas/mods/83463), [Street Signs HD Overhaul](https://www.nexusmods.com/newvegas/mods/82760), [HD Signs Overhaul - Part 2](https://www.nexusmods.com/newvegas/mods/82770), [HD Signs Overhaul - Part 3](https://www.nexusmods.com/newvegas/mods/82778), [Strip and Freeside Signs HD Overhaul](https://www.nexusmods.com/newvegas/mods/82999), [Various Signs HD](https://www.nexusmods.com/newvegas/mods/84292), [Casino Posters and Signs HD](https://www.nexusmods.com/newvegas/mods/84302), [HQ Freeside Shop Signs](https://www.nexusmods.com/newvegas/mods/82542), [Fabulous New Vegas](https://www.nexusmods.com/newvegas/mods/83470), [Goodsprings Sign](https://www.nexusmods.com/newvegas/mods/82678), [Red Rock Canyon Sign HD retexture](https://www.nexusmods.com/newvegas/mods/82829), [Cottonwood Cove Sign](https://www.nexusmods.com/newvegas/mods/82694), [NCR Sharecropper Farms Sign retexture](https://www.nexusmods.com/newvegas/mods/82771), [Hoover Dam Signs HD](https://www.nexusmods.com/newvegas/mods/84069), [Signs HD - Honest Hearts](https://www.nexusmods.com/newvegas/mods/82969), [Sunset Sarsaparilla HD](https://www.nexusmods.com/newvegas/mods/84314), [Flags HD](https://www.nexusmods.com/newvegas/mods/85595), [Casino Rugs HD](https://www.nexusmods.com/newvegas/mods/84325), [Clocks HD](https://www.nexusmods.com/newvegas/mods/82904), [Random Stuff HD](https://www.nexusmods.com/newvegas/mods/83095), [Food HD](https://www.nexusmods.com/newvegas/mods/83082), [Fire Extinguisher HD](https://www.nexusmods.com/newvegas/mods/82960), [Bulletin Board HD](https://www.nexusmods.com/newvegas/mods/84152), [Pre-War Money HD](https://www.nexusmods.com/newvegas/mods/86231), [Unique Books](https://www.nexusmods.com/newvegas/mods/84048), [Unique Journals](https://www.nexusmods.com/newvegas/mods/84158), [HQ Ash Piles](https://www.nexusmods.com/newvegas/mods/82566), [HQ Goo Piles](https://www.nexusmods.com/newvegas/mods/82567), [World Map HD](https://www.nexusmods.com/newvegas/mods/82979), [Truly HD Main Menu and Loadscreens (incl. TTW)](https://www.nexusmods.com/newvegas/mods/82972), [Ending and Intro Slides HD](https://www.nexusmods.com/newvegas/mods/82988)
- **Characters, clothing, armour:** [Simple Character Expansions](https://www.nexusmods.com/newvegas/mods/87763), [Clothes HD - Workers](https://www.nexusmods.com/newvegas/mods/84411), [Clothes HD - Wasteland](https://www.nexusmods.com/newvegas/mods/84418), [Clothes HD - Prewar](https://www.nexusmods.com/newvegas/mods/84460), [Clothes HD - Doctors](https://www.nexusmods.com/newvegas/mods/84497), [Clothes HD - Kings](https://www.nexusmods.com/newvegas/mods/84429), [Clothes HD - Gamblers](https://www.nexusmods.com/newvegas/mods/84445), [Clothes HD - Unique](https://www.nexusmods.com/newvegas/mods/85646), [Clothes HD - Brotherhood](https://www.nexusmods.com/newvegas/mods/85789), [Clothes HD - Kids](https://www.nexusmods.com/newvegas/mods/85394), [Clothes HD - Powder Gangers](https://www.nexusmods.com/newvegas/mods/84483), [Clothes HD - Great Khans](https://www.nexusmods.com/newvegas/mods/84476), [Lily Outfit HD](https://www.nexusmods.com/newvegas/mods/82046), [All DLC Clothing Retex 4K-2K](https://www.nexusmods.com/newvegas/mods/74415), [PM's HD Legion Overhaul](https://www.nexusmods.com/newvegas/mods/67595), [PM's HD Troopers](https://www.nexusmods.com/newvegas/mods/96613), [PM's HD Ranger Outfits](https://www.nexusmods.com/newvegas/mods/67866), [Physically Based Rangers](https://www.nexusmods.com/newvegas/mods/70319), [Assorted Leather Armor Retexture](https://www.nexusmods.com/newvegas/mods/77745), [Power Armor Visual Enhancement (PAVE)](https://www.nexusmods.com/newvegas/mods/74786), [Physically Based Graham](https://www.nexusmods.com/newvegas/mods/88834)
- **Creatures and robots:** [Creatures HD](https://www.nexusmods.com/newvegas/mods/82849), [DEATHCLAW](https://www.nexusmods.com/newvegas/mods/92203), [GECKO](https://www.nexusmods.com/newvegas/mods/92262), [RADSCORPION](https://www.nexusmods.com/newvegas/mods/92181), [Robots HD](https://www.nexusmods.com/newvegas/mods/82892), [Super Mutants HD - 4k Retextures](https://www.nexusmods.com/newvegas/mods/64214), [Decaying Ferals](https://www.nexusmods.com/newvegas/mods/83726), [Glowing Cazadors and Retexture](https://www.nexusmods.com/newvegas/mods/78123), [Earthblighted Tunnelers](https://www.nexusmods.com/newvegas/mods/84319), [Eyes of Torment - Ghost People Retexture](https://www.nexusmods.com/newvegas/mods/83768), [Dinky the Deluxe Dinosaur - Definitive Dinky Retexture](https://www.nexusmods.com/newvegas/mods/80064), [Fractal Crystals](https://www.nexusmods.com/newvegas/mods/80555)
- **Weapons, Pip-Boy, effects, animation feel:** [Weapon Mesh Improvement Mod](https://www.nexusmods.com/newvegas/mods/65052), [Weapon Retexture Project - WRP](https://www.nexusmods.com/newvegas/mods/38285), [aWRP - Another Weapon Retexture Project](https://www.nexusmods.com/newvegas/mods/82558), [VWR - Vanilla Weapons Redone - Explosives](https://www.nexusmods.com/newvegas/mods/70205), [VWR - Vanilla Weapons Redone - Melee](https://www.nexusmods.com/newvegas/mods/95725), [Physically Based Plasma Rifles](https://www.nexusmods.com/newvegas/mods/83883), [Physically Based Blaster](https://www.nexusmods.com/newvegas/mods/86111), [PM's HD Ammo Boxes](https://www.nexusmods.com/newvegas/mods/64007), [Pip-Boy 3000 - High Poly Remake](https://www.nexusmods.com/newvegas/mods/99548), [Enhanced Blood Textures for NV v2_22c](https://www.nexusmods.com/newvegas/mods/34917), [HD Smoky Fire and Explosions](https://www.nexusmods.com/newvegas/mods/54619), [Anniversary Anim Pack](https://www.nexusmods.com/newvegas/mods/70158), [NV Compatibility Skeleton](https://www.nexusmods.com/newvegas/mods/68776), [B42 Weapon Inertia](https://www.nexusmods.com/newvegas/mods/64335), [Smooth True Iron Sights Camera](https://www.nexusmods.com/newvegas/mods/69074), [Hit - Locomotion](https://www.nexusmods.com/newvegas/mods/76097)
- **Flora:** [Wasteland Flora and Terrain Overhaul](https://www.nexusmods.com/newvegas/mods/39856), [More LOD for Wasteland Flora Overhaul](https://www.nexusmods.com/newvegas/mods/84597), [Grass Remesh](https://www.nexusmods.com/newvegas/mods/85926), [Decent Yucca Trees](https://www.nexusmods.com/newvegas/mods/94766), [Decent Cacti](https://www.nexusmods.com/newvegas/mods/97356), [New Vegas Palm Trees Enhanced](https://www.nexusmods.com/newvegas/mods/83261), [Mojave Flora Project (WIP)](https://www.nexusmods.com/newvegas/mods/84698), [White Horsenettle HD](https://www.nexusmods.com/newvegas/mods/84078), [Broc Flower HD](https://www.nexusmods.com/newvegas/mods/84088), [Xander Root HD](https://www.nexusmods.com/newvegas/mods/84150)
- **Lights (every one becomes a path-traced light):** [Lumen - Ambient Lighting](https://www.nexusmods.com/newvegas/mods/81060), [Lumen - Ambient Lighting - Extended](https://www.nexusmods.com/newvegas/mods/94646), [Lumen - Ambient Lighting - Skinned Meshes](https://www.nexusmods.com/newvegas/mods/92826), [Lumen Extended - Improvements](https://www.nexusmods.com/newvegas/mods/98429), [Afterglow -- Neon illumination](https://www.nexusmods.com/newvegas/mods/83736), [Lucky 38 Lights Redone](https://www.nexusmods.com/newvegas/mods/73273), [Strip Lights Region Fix](https://www.nexusmods.com/newvegas/mods/73596), [Strip Palm Trees](https://www.nexusmods.com/newvegas/mods/79712), [Old World Blues - Path Lighting](https://www.nexusmods.com/newvegas/mods/43485), [Illuminated Villa](https://www.nexusmods.com/newvegas/mods/92919), [Ranger Helmet Lumen Lights](https://www.nexusmods.com/newvegas/mods/81755)
- **Distant land:** [Physically Based LOD](https://www.nexusmods.com/newvegas/mods/93393), [Decent LOD Kit](https://www.nexusmods.com/newvegas/mods/88979), [Distant Rock LOD Kit](https://www.nexusmods.com/newvegas/mods/94601), [Road LOD Kit](https://www.nexusmods.com/newvegas/mods/87584), [LOD Vertex Color Fixes](https://www.nexusmods.com/newvegas/mods/87661), [LOD additions and improvements](https://www.nexusmods.com/newvegas/mods/61206), [More LODs Additions and fixes](https://www.nexusmods.com/newvegas/mods/81751)
- **Experimental, installed last and only if the rest is stable:** [New Vegas Skinned Mesh Physics](https://www.nexusmods.com/newvegas/mods/100482), [Vanilla Outfits for Skinned Mesh Physics](https://www.nexusmods.com/newvegas/mods/100489), [New Vegas - Enhanced Camera](https://www.nexusmods.com/newvegas/mods/55334), [New Vegas - Enhanced Camera - Detached head hotfix](https://www.nexusmods.com/newvegas/mods/86690), [Smooth Terrain (NVSE)](https://www.nexusmods.com/newvegas/mods/98862)
- **Renderer:** [New Vegas RTX 1.3.0](https://www.nexusmods.com/newvegas/mods/100093) (path tracing)
