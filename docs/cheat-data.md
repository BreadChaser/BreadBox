# Cheat data

The cheat lists (`assets/romfs/cheats/ps1.bbc`, `gba.bbc`, `gb.bbc`) are data files that the app reads at run
time. They are not linked into the program.

## License

The lists come from the [libretro-database](https://github.com/libretro/libretro-database), commit
`f89f09cbe13f9f7863ecf20d0ebf2c5ce53be029` (2026-11-22), by the libretro contributors. That work is licensed
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/); the license text is
`assets/romfs/cheats/LICENSE.txt`.

- The three `.bbc` files are an adaptation of that database and stay under **CC BY-SA 4.0**. They are **not** under the
  GPL that covers the program (`LICENSE`). Anyone may reuse them on their own under CC BY-SA 4.0, with the credit above.
- Changes made: codes the emulator cores cannot run are left out (Game Boy Advance: formats gpSP cannot run; Game Boy:
  GameShark types other than RAM writes), codes that still need a typed value are left out, a code listed twice for one
  game is kept once with its longer description, and the text is repacked into one indexed file per system.
- Game Boy Advance and Game Boy lists are matched to a game by the CRC-32 of the whole ROM file against the retail dump
  list in the same database, so a ROM hack or modified file gets no list.

## Rebuild the files

```bash
git clone https://github.com/libretro/libretro-database
git -C libretro-database checkout f89f09cbe13f9f7863ecf20d0ebf2c5ce53be029
python3 -I tools/cheats/pack.py libretro-database/ assets/romfs/cheats/
```

The script reads the `cht/` and `metadat/no-intro/` folders of that checkout and prints how many games and entries each file holds.
`tools/cheats/name-fixes.tsv` lists the names changed (or entries left out) after the cheat was run in an emulator and its effect did not match its name; `tools/cheats/rename.py` applies the cleanup and that list to packed files without the checkout. The same checkout gives the same bytes. `tests/cheatdb/run.sh` checks the packer on a small fixture and that the files
in `assets/romfs/cheats/` open with the reader the app uses.

## Checking the lists on a host core

`tools/cheats/audit/cheat_audit.py` runs every bundled PlayStation cheat of a game on a host libretro core (the same x86 core build the
frontend tests use, no emulator window): once switched on before the game starts and once from a saved state in the middle of the game,
each run in its own forked process. It records whether a fixed-value code lands in RAM and stays (against a control run without
cheats), whether the game crashes, hangs or freezes its picture, and counts by the class of the name (lives, health, time, money,
items). `summarize.py` turns the results into counts and `name-fixes.tsv` lines. `audit_job.sh` is the job for a compute-swarm node
(the disc images are read there and deleted with the job). A code that fails is left out of the list or its name says it only works
before the game starts; the rest ships as it is.
