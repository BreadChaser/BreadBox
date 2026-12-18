# Room assets: rebuilding them from source

The room binaries are reproducible from the checked-in sources and recorded inputs.

| Shipped file | Made from |
|---|---|
| `room.bbr` | `tools/room/lamplight/` (Blender 5.2.3 headless: geometry, textures, the Cycles per-vertex bake of every room style, the clip check) |
| `props.bbr` | `source/props/` (`build.py`; NumPy) |
| `hands.bbh` | `source/hands-bake.json` (the sampled clips) + `source/hands/` (the hand's mesh, rig and its one texture), packed by `source/pack-hands.py` |
| `case-motion.bbh` | `hands.bbh` with the hand mesh stripped; prop and camera tracks are retained |
| `CREDITS.md` | written by hand: `source/CREDITS.md` |

The app build itself needs none of this (it packs the checked-in binaries).

## The Lamplight room (`tools/room/lamplight/`)

The Lamplight room: PS1-style low-poly models, small hand-drawn textures at 32 texels per
metre, light baked into a lightmap. The light is Cycles global
illumination baked per lightmap texel (`lightmap.py`; small and curved props per vertex), calm textures, the final pass's dither at
half strength and decor in every other empty cubby.

- `scene.py` the models (metres, z up), with the parts the app needs: the bookcase built from the library's `case`
  contract (8 rows x 3 bays), the poster and corkboard frames, the TV picture, the share card, the glows.
- `tex.py` every texture from shapes and palette ramps (at most 16 colours and 64x64 each, asserted), one set per room
  style; `bbr3.py` packs them into one 256x128 RGBA5551 atlas per set (nearest filtered, no wrap: polygons are cut
  on their texture's repeat lines) and writes BBR v4 (`source/SPEC.md`).
- `lights.json` every room style (Day, Night) as data: its Cycles light rig (`gi`: sun, moon, bulbs, area lights,
  exposure, light range 2 or 4, contact-shadow pass, sample counts; a light's `only` / `except` part list links it to
  those parts: the window's sun and sky have warmer, weaker copies for the wallpaper), tints, glows, and its texture set (wood, floor,
  wallpaper and rug palettes, the window's gradient and view); `post`: the dither strength and the share of empty
  cubbies with decor (the room file's `post` anchor). Changing a style's look is editing this file and rebuilding: no
  code change. `gi.py` bakes it with Cycles into the style's colour stream and its probe set (the light on runtime
  meshes: shelf games, wall pictures, hands); `rig.py` holds the tints, emission and the unlit parts' colours.
- `lights.json` "fixes": four small corrections, each switchable alone (`build.py --fixes a,b` or `none` builds a
  comparison room; the shipped room applies the listed ones): `fixture` leaves the picture light's boxes off the
  bookcase; `wall` filters the bake's sampling noise on the walls and ceiling (a style's `gi.fix.denoise`:
  radius and light range per part, narrow enough to keep the sun's shafts);
  `window` rolls the light off on the window's frame and the desk (`gi.fix.knee`) and sets the window bloom's
  strength (`gi.fix.window_glow`); `frame` keeps the window's frame and glazing bars from going black against
  the view (`gi.fix.lift`: the named parts never darker than `floor`). Nothing else of the light changes. Host
  test: `tests/room/fixes.py`.
- `lights.json` "room": the room's own parameters (`build.py --set name=json` overrides one for a comparison build):
  `ceiling` its height in metres (3.0: no resting or gliding view reaches the walls' top; at 2.6 Home's first rows
  showed the ceiling's contact shadow on the wall as a dark band, and a strip of the ceiling); `wall_hold` the height
  above which a wall never gets darker than it is there in the same column (a style's `gi.wall_hold` may be lower);
  `plant` the potted plant's place on the floor (x, y); `beams` the sun's beams through the window (`beams.py`):
  `{"preset": NAME}` picks one of `beam_presets` (none, wash, faint, subtle, medium, strong; `wash` is one wide
  sheet over the whole window instead of one per pane), and a key given beside it overrides
  the preset's; `null` = none. The named parameters: `strength` (peak brightness one sheet adds, share of white),
  `softness` (share of a pane's width over which the edges feather), `reach` (how far towards where the light
  lands a beam is still visible), `motes` and `mote_strength` (dust), `window_glow` (the window's bloom). The
  colour is the style's glow `beam` (absent: none, as at Night). The beams follow the first style's SUN light's
  `aim`. The app draws the part `beams` added after the room and lets the `motes` drift (room_scene.c);
  `preview.py` draws the beams too. `seats`: `round` poufs or `square` cushions by the TV. `bookcase`: the
  bookcase's wood x this in display light, the cubbies' backs with it (the room file's `post` anchor [2]; the
  games keep their light). `edge_aa` `{width, alpha}`: a soft fringe along the bookcase's long front edges (the
  part `fringe`, blended by the app on Home only; absent: none).
- `topedge.py` the top-edge check, a failing gate of the build: no dark band and no ceiling along the top 12 % of the
  picture, from every camera position (Home and its leans from both eyes, the places, the bookcase views, the
  glides, the Quit turn) in every style; the build then darkens the walls' top and requires the check to fail
  (`TOP-EDGE-SELFTEST caught`). Its per-view report stays in the build's folder; four numbers of it go into
  `lightmap.json` (`tests/room/topedge.py` checks the recorded limits, results and hash against the shipped room).
- `depth.py` the depth check, a failing gate of the build: the top screen's depth buffer has 16 bits (about 10 mm a
  step at Home's distance), so no two surfaces that face the same way and overlap may lie closer than two depth
  units from any camera stop, or one unit halfway along a glide. It looks at every depth-tested triangle of the
  file and at the layers the app draws on its anchors (the cubbies' backs; the wall poster's picture and the
  corkboard's shadows, cards and pins, whose distances off their backing are the numbers after the plane in the
  `poster` and `board` anchors: the app reads them from there). What another part covers is cut out of a face
  (`scene.ring_face`) or kept for the bake only (`Part.hidden`: the bookcase's own back board).
  `tests/room/depth.c` is the same check in C, with the app's own meshes and camera, on the shipped room and on
  three broken ones. It samples the middle of each projected overlap, at camera stops and halfway between Home
  and each stop. Moving box batches, the lamp and hands sit outside this static sweep.
- `lightmap.py` the light as a texture (512 x 256 RGB8 a style, linear filtered in the app; SPEC.md "Light"). Flat
  faces of at least 0.02 m2 are *charted*: a chart is the face's rectangle in its plane at the part's density
  (`DENSITY`: 32 texels a metre on the back wall, wainscot and rug, 24 on the side walls and the floor, 16 on
  furniture, 6 on the ceiling), texel centres on the rectangle's edges, a dilated 1-texel gutter, sorted and
  shelf-packed: the same geometry gives the same layout. The bake samples every texel a view can see (one key
  each, on a bake-only mesh of tiny triangles), so tone, falloff, gains, the fixes and `wall_hold` work on
  texels; texels behind furniture or outside a face take their nearest seen neighbour's light. Curved and small
  props stay vertex-lit on the map's white block. The mesh has no cells or cuts for light any more (polygons are
  only cut on their texture's repeat lines). Host test: `tests/room/lightmap.py` (seams, banding, one light path, and that
  the shipped room was baked from the present sources and checked by the present gates: `lightmap.json` carries a
  digest of the bake's inputs and of topedge.py, depth.py, clip.py and preview.py).
- `clip.py` the clip check, a failing gate: no two props intersect or come within 5 mm, except the resting contacts
  it lists (what holds, what rests), and a resting prop sinks at most 20 mm into its support (the rug is 12 mm).
  `build.sh` also runs two self-tests that must fail: `--clip-selftest` (a lamp placed inside the bookcase) and
  `--sink-selftest` (the desk 5 cm into the floor). The build also fails when a cushion leaves the Home view.
- `build.py` removes an earlier run's outputs first, writes `room.bbr` through a temporary file and writes `OK` (the
  room file's SHA-256) last; `build.sh` runs Blender with `--python-exit-code 1`, keeps its status and ships the room
  only with that marker (Blender otherwise exits 0 on a Python error). Host test: `tests/room/build-sh.sh`.
- `preview.py room.bbr out.png [--style night] [--pose settings]` draws the file as the app does (without the runtime
  parts), through the final RGB565 dither: review art changes before a device build.

## Rebuild and check

```
export BLENDER=/path/to/blender-5.2.3-linux-x64/blender   # 5.2.3 only, build.sh refuses other versions
tools/room/build.sh                  # the room: about 10 min (Cycles, 2 styles x 2048 samples a vertex)
tools/room/build.sh --hands          # also the hands and props (seconds)
python3 tools/room/check.py          # SHA-256 of every rebuilt shipped file against the rebuilt one (--all: every file)
```

`build.sh` writes to `tools/room/build/` (git-ignored) and never touches the source or the romfs. `check.py` exits
non-zero if a rebuilt file differs from the shipped one, or a shipped file from its line in `tools/room/ASSETS.sha256`.

Reproducible outputs: the Blender build is pinned (and checked), the scene starts from `--factory-startup`, the room
build has no randomness beyond fixed seeds (Cycles seed 1), and the packers are plain Python with fixed field order.
Two builds give the same SHA-256 only with the same sample counts: the `samples` / `ao_samples` of each style in
`lights.json` (Day and Night: 2048 / 256). `build.sh` drops every `GI_*` variable of the caller; `--quick` takes
`GI_SAMPLES` and `GI_AO_SAMPLES` for a fast look and ships nothing. `--threads N` (1 or 2) is Blender's and Cycles'
thread count; `--ref` renders each style's bake scene from Home (plain Cycles, no textures) and writes no room file.

## Changing an asset

1. Edit the source (`lamplight/*.py`, `lamplight/lights.json`, `source/props/*.py`, `source/hands/`, `source/hands-bake.json`, ...).
2. `tools/room/build.sh` (`--hands` for the hands), then copy the files you changed from `tools/room/build/romfs/room/`
   into `assets/romfs/room/`.
3. `python3 tools/room/check.py --update` rewrites `ASSETS.sha256` from the shipped files, then
   `python3 tools/room/check.py` must report `all match`.
4. Commit source, binaries and `ASSETS.sha256` together.

## Not regenerated here

- `source/hands-bake.json` stores the sampled hand clips used by the build. It is not regenerated by `build.sh`; the
  original mock simulation is not a standalone pipeline in this repository. Packing the recorded clips is reproducible.
- `source/hands/` is recorded data (from the retired legacy room builder, whose hand model is
  `source/hand-ref/`); `pack-hands.py --textures ...` checked it repacks the shipped hands byte for byte first.
- Spine and held-box textures are generated at runtime from each game cover; there is no fixed romfs texture binary.
- The hand model is CC BY 4.0 (`source/hand-ref/`); see `CREDITS`.

The checked-in `source/poster/painting-source.png` is the full-resolution art reference. Run
`python3 tools/room/source/poster/paint.py OUTDIR` with NumPy and Pillow to generate the reference, the 24×32
painting and the nearest-neighbor 192×256 `room_poster.png`. Copy the 192×256 PNG to `assets/gfx/` and rebuild
to convert it with `room_poster.t3s`. The script prints the RGB555 palette and rows for the Room atlas.
