# Contributing to NV Destruction

Contributions are welcome: bug reports, fixes, compatibility patches, translations, new material rules.

## Reporting a bug

Open an issue with:
- what happened and what you expected, and where in the game (a cell name or a save helps);
- your mod list, or at least your xNVSE plugins;
- `Data\NVSE\Plugins\NVDestruction.log`. For a hit that did the wrong thing, set `bHits=1` in the INI, repeat it,
  and attach the log;
- a crash log if the game crashed (Yvile's Crash Logger or NVAC).

## Changing the code

- Build with `build.sh` (mingw-w64 i686: `apt install g++-mingw-w64-i686` or `brew install mingw-w64`).
- Run `tests/run.sh` before sending a change, and add a test for what you fixed when it can be tested without the
  game (cutting, rules, the damage record).
- Engine calls are by address for FalloutNV.exe 1.4.0.525. Name each new address in a comment with what it is, and
  check the bytes before you patch anything, as the existing hooks do.
- Keep changes small and say in the pull request how you checked them in game.

## AI-written contributions

This project was itself written by AI agents, so AI help is welcome. Say in the pull request that you used it, and
test the change yourself: in the game, not only in the host tests.

## Licence

By contributing you agree that your work is released under the MIT licence, like the rest of the project.
