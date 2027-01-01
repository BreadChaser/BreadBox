# Data packs

How over-the-air data packs bundle cheat lists, per-game settings and cover presets.

[Developer docs](dev/README.md) · [Back to the README](../README.md)

A data pack is a folder of data files and one `manifest.json`. It carries lists that can change without a new app
release: the cheat lists for each system and the per-game settings. An app that finds no pack, or a pack it cannot use,
keeps working with the lists that came with it.

## Folder

```
manifest.json
cheats-ps1.bbc  cheats-gba.bbc  cheats-gb.bbc  cheats-nes.bbc (optional)
game-settings.pack
cover-presets.bbcp (optional)
```

The manifest names every other file. A file the manifest does not name, or a named file that is missing, makes the pack
invalid. Publish the license and credits alongside this folder.

## manifest.json

One line of plain ASCII, at most 4096 bytes, no escape sequences:

```json
{"format":1,"pack":7,"date":"2026-12-12","app_min":0,"builtin":false,"sections":[
 {"name":"cheats-ps1","format":3,"size":1857083,"sha256":"<64 hex digits>","file":"cheats-ps1.bbc"},
 {"name":"game-settings","format":1,"size":35917,"sha256":"<64 hex digits>","file":"game-settings.pack",
  "version":16,"schema":1,"defaults":2}]}
```

| key | meaning |
|---|---|
| `format` | manifest format, 1 |
| `pack` | whole number from 1 to 999999; only ever goes up |
| `date` | day the pack was made, `YYYY-MM-DD` |
| `app_min` | oldest app title version that may use the pack (0: any) |
| `builtin` | `true`: every app goes back to the lists it shipped with; such a pack has no sections |
| `sections` | at most 8 |

A section has `name`, `format`, `size` (bytes), `sha256` (lower case hex of the file) and `file` (lower case letters,
digits, `.`, `_` and `-`; no folder or `..`). The format-1 app reader uses sections whose name and format it knows and ignores the rest,
so a newer pack never breaks an older app. Size caps: 4 MiB for a cheat list, 512 KiB for `game-settings`, 1 MiB for
any other section, 8 MiB for the whole pack.

### Sections

- `cheats-ps1`, `cheats-gba`, `cheats-gb`, format 3: the `.bbc` cheat lists, exactly as `tools/cheats/pack.py` writes them
  (see `docs/cheat-data.md`). They are checked in one pass: header, every record, every block's checksum and text.
- `cheats-nes`, format 3, optional: the same BBCH file with 16-byte cartridge keys and a 1 MiB cap.
  The checker verifies mapper and ROM-bank bounds, submapper and trainer fields, and the NES code syntax.
- `game-settings`, format 1: the per-game setting files, as one archive (`PSX3D-PRESETS 1`, then
  `<name> <size>` and the bytes for `VERSION` and each `*.ini` file, then `END`). `version` is the number in `VERSION`,
  `schema` the setting vocabulary the files are written in, `defaults` the app defaults they were tuned against. An app
  whose schema or defaults differ from these takes no game settings from the pack.
- `cover-presets`, format 1, optional: the offline box-art presets, one 32-byte little-endian record per game sorted
  by the FNV-1a 64 of the cover key, in a `BBCP` file (`tools/presets/cover_presets.py` writes and checks them). Its
  16-byte header (`BBCP`, format, record count, reserved) is followed by a CRC-32 of the header and every record, then
  the records. Each record carries the front aspect crop, the spine-logo ink bounds and the spine
  background/foreground/edge colours, so the 3DS skips those per-cover passes. It has the generic 1 MiB cap. A 0.9.6
  app does not know the section name and ignores it, as for every other unknown section.

## Build and check

```bash
python3 -I tools/datapack/build.py --out OUT --pack 7 --date 2026-12-12      # from assets/romfs/cheats and presets
python3 -I tools/datapack/build.py --out OUT --pack 8 --date 2026-12-13 --builtin   # the off switch
python3 -I tools/datapack/build.py --out OUT --pack 9 --date 2026-12-20 --cover-presets cover-presets.bbcp
python3 -I tools/datapack/validate.py OUT [--newer-than 7]
```

`build.py` writes the section files, then the manifest last, then runs the checker on what it wrote. The same inputs
and numbers give the same bytes. `validate.py` checks the manifest text, every file's size and SHA-256, and each
known section's format, including validation with the same C preset parser as the app. The producer requires a host C
compiler (`HOSTCC`, or `cc`). It rejects unknown manifest keys and unsupported formats of known sections to catch
publication mistakes. The app uses canonical local names and uses the supplied file name only for download. `tests/datapack/run.sh`
covers a good pack and each kind of damage.

## Automatic checks

The cover worker checks once a day while the library is idle. The manifest comes from the BreadBox
`data` branch under `pack/manifest.json`. Assets for pack 7 live in `pack/7/`. Assign a new
number for every publication and keep the numbered folders immutable. The app uses verified HTTPS
to GitHub's raw branch endpoint and checks each section's exact size and SHA-256. It copies a
matching local section when the file still verifies.

The cover worker checks for space for the new files and unpacked settings while reserving
4 MiB for player files. It stages the pack under `sdmc:/3ds/BreadBox/Cache/Data/new` and prepares
the settings index with the normal preset parser. The idle Library validates cheat lists in
short slices, then moves `current` to `previous` and `new` to `current`. Startup restores the
previous copy if the first move finished before power was lost. The worker or the next startup
prunes the older backup. A bad section rejects the candidate pack and leaves the installed pack
in use. A `builtin` pack switches back to the shipped data. A game already running keeps its
settings and cheats.
