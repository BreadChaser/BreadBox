# Cheat data

How the bundled `.bbc` cheat lists are licensed, rebuilt and audited.

[Developer docs](dev/README.md) · [Back to the README](../README.md)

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

## Newer lists from a data pack

When a data pack (`docs/data-pack.md`) is installed on the card, the app reads the pack's list of a system in place of the
one that ships. A missing or damaged installed section gives way to the previous copy, then to the shipped list.
A game that is absent from a valid list has no entries from that list. With no pack installed the app reads the
shipped lists directly. An enabled PlayStation code from a downloaded list is saved with its exact text, so it stays
on and can be turned off even when the next pack drops it. The player's own cheat files take priority.

## Rebuild the files

```bash
git clone https://github.com/libretro/libretro-database
git -C libretro-database checkout f89f09cbe13f9f7863ecf20d0ebf2c5ce53be029
python3 -I tools/cheats/pack.py libretro-database/ assets/romfs/cheats/
```

The script reads the `cht/` and `metadat/no-intro/` folders of that checkout and prints how many games and entries each file holds.
With `--lint` (before the other arguments) it also reports naming problems found in the source — a control byte,
a name and code listed twice, a name that documents a typed value with `?`, and a one-letter placeholder name —
without changing what ships. `tools/cheats/name-fixes.tsv` lists the names changed (or entries left out) after the cheat was run in an emulator and its effect did not match its name; `tools/cheats/rename.py` applies the cleanup and that list to packed files without the checkout. The same checkout gives the same bytes. `tests/cheatdb/run.sh` checks the packer on a small fixture and that the files
in `assets/romfs/cheats/` open with the reader the app uses.

## Checking the lists on a host core

`tools/cheats/audit/cheat_audit.py` runs every bundled PlayStation cheat of a game on a host libretro core (the same x86 core build the
frontend tests use, no emulator window): once switched on before the game starts and once from a saved state in the middle of the game,
each run in its own forked process. It records whether a fixed-value code lands in RAM and stays (against a control run without
cheats), whether the game crashes, hangs or freezes its picture, and counts by the class of the name (lives, health, time, money,
items). `summarize.py` turns the results into counts and `name-fixes.tsv` lines. `audit_job.sh` runs the audit in a temporary job directory
(the disc images are read there and deleted with the job). A code that fails is left out of the list or its name says it only works
before the game starts; the rest ships as it is.

### NES catalogue

The NES packer takes a reviewed image catalogue via `--nes-only DATABASE OUT --nes-headers CATALOGUE.json`.
Each JSON row contains the exact No-Intro game `name`, a relative `image` path to an iNES or NES 2.0 dump,
the 16-byte `header` as hex, `timing` (`auto`, `ntsc` or `pal`), and `payload_sha256` for PRG+CHR.
Audit the source and any timing or header aliases before recording a row. The packer checks the actual header,
timing and payload SHA-256, and matches the payload to the DAT's `.unh` CRC-32 and SHA-1.
Entries without a verified match or with conflicting layouts are omitted. Cartridge images stay outside the pack.

An NES BBCH v3 key contains 16 big-endian bytes: payload CRC-32, PRG byte count, CHR byte count, mapper
(16 bits), submapper and a 0/1 trainer flag. The player's `.cht` name continues to use the payload CRC-32.
Handwritten codes follow a corrected header. A switch added from a bundled list records its layout in the file
and activates only with the matching key.
