# BreadBox Themes

BreadBox themes are drop-in folders on your SD card. You do not need any compiler or build tool to install, edit, or share a theme.

## Installing & Removing a Theme

1. Copy a theme folder into `sdmc:/3ds/BreadBox/Themes/<theme-id>/`.
2. Open **Settings → Customize → Theme** on your 3DS and pick the theme.
3. To remove a theme, delete its folder from the SD card. If it was active, BreadBox cleanly falls back to **Room (Day)** on the next boot.

Built-in themes (**Room (Day)**, **Room (Night)**, **PSX3D**, and **Simple**) always appear first, followed by up to 32 discovered SD themes sorted alphabetically by display name.

All 4 built-in themes are defined as real `theme.ini` manifests inside `assets/romfs/themes/{room-day,room-night,psx3d,simple}/theme.ini` using the exact same INI format as SD themes. Copy any of them to `sdmc:/3ds/BreadBox/Themes/<your-id>/` as a complete starting template.

## Quick Start: A 10-Line Theme

Create `sdmc:/3ds/BreadBox/Themes/gb-pocket/theme.ini`:

```ini
[theme]
name = Game Boy Pocket
author = Alex
version = 1.0
base = simple
top_mode = solid

[colors]
surface = #CADC9F
surface_alt = #B8CC8D
ink = #0F380F
ink_muted = #306230
accent = #306230
select_fill = #8BAC0F
select_text = #0F380F
btn_border = #0F380F
```

Every unspecified color, layout token, icon, console sketch, and sound is inherited automatically from `base`.

## Folder Layout

```text
sdmc:/3ds/BreadBox/Themes/
  <theme-id>/                  # lowercase a-z, 0-9, '-', '_', max 32 chars
    theme.ini                  # required manifest (UTF-8, max 16 KiB)
    preview.png                # optional 160x120 preview shown in the Theme picker
    assets/                    # all optional; missing files inherit from base
      bottom_bg.png            # 320x240 backdrop (or <= 128x128 when bottom_bg_mode=tile)
      top_bg.png               # 400x240 top-screen backdrop (used when top_mode=backdrop)
      border.png               # optional frame border tile (<= 128x256)
      rail_bg.png              # optional 70x240 sidebar background
      btn_frame.png            # optional 56x48 normal sidebar button frame
      btn_frame_active.png     # optional 56x48 active sidebar button frame
      font.bcfnt               # optional custom body font (single-sheet CFNT, <= 640 KiB)
      room.bbr                 # optional custom 3D room (BBR1 v4, <= 4 MiB, when top_mode=room)
      poster.png               # optional 3D room wall poster override (<= 128x128, <= 64 KiB)
      props.bbr                # optional custom 3D room props (BBR1, <= 4 MiB)
      icons/                   # optional 24x24 or 32x32 PNG icon overrides (max 32)
        open.png               # open, play, back, resume, pause, notes, ff, rewind,
        ...                    # fav, sort, share, scan, quit, settings, options, save,
                               # load, cheats, slots, import, copy, rename, trash,
                               # pencil, eraser, undo, change, reset, system, home,
                               # continue, info
      sketches/                # optional 240x190 tintable RGBA console sketches
        new3ds.png             # selected automatically from the console model
        old3ds.png
        old2ds.png
    sounds/                    # optional 16-bit mono PCM WAVs (<= 128 KiB, <= 22050 Hz)
      move.wav
      confirm.wav
      back.wav
      page.wav
      launch.wav
```

Reserved folder IDs that cannot be used by SD themes: `day`, `night`, `room-day`, `room-night`, `psx3d`, `simple`.

## Asset Limits & Memory Budget

BreadBox enforces these asset limits on Old 3DS and New 3DS; invalid or missing assets use the documented fallbacks:

| Asset | Max Dimensions | Max File Size | Linear RAM Cap | Resident In-Game? |
|---|---:|---:|---:|---|
| `bottom_bg.png` | `320x240` (`128x128` tiled) | `256 KiB` | `256 KiB` | Yes |
| `top_bg.png` | `400x240` | `384 KiB` | `256 KiB` | No (freed on launch) |
| `border.png` + `rail_bg.png` + `btn_frame*.png` | `128x256` each | `128 KiB` each | `128 KiB` total | Yes |
| `icons/*.png` (max 32, packed atlas) | `32x32` each | `32 KiB` each | `64 KiB` | Yes |
| Active `sketches/<model>.png` | `240x190` | `192 KiB` | `128 KiB` | Yes (only 1 model loaded) |
| `sounds/*.wav` (16-bit mono, `8000..22050 Hz`) | — | `128 KiB` each | `256 KiB` total | No (freed on launch) |
| `preview.png` | `160x120` | `128 KiB` | Picker only | No |
| `assets/font.bcfnt` (single-sheet `CFNT`) | `1024x1024` A4 | `640 KiB` | `512 KiB` | No (freed on launch) |
| `assets/room.bbr` (`BBR1` v4) | — | `4 MiB` | Room only | No (freed on launch) |
| `assets/poster.png` | `128x128` | `64 KiB` | `32 KiB` | No (freed on launch) |
| **Total texture/sound budget** | — | — | **1.0 MiB menu / 576 KiB in-game** | — |

## `theme.ini` Reference

Comments begin with `#` or `;`. Keys are case-insensitive, and unknown keys are ignored for forward compatibility. Colors accept `#RGB`, `#RRGGBB`, or `#RRGGBBAA` (default alpha `FF`).

### `[theme]`

| Key | Values / Limits | Notes |
|---|---|---|
| `format` | `1` | Manifest version (defaults to `1`). |
| `name` | String (`<= 31` bytes) | Required display name in Settings. |
| `author` | String (`<= 31` bytes) | Optional creator name. |
| `version` | String (`<= 15` bytes) | Optional version string. |
| `description` | String (`<= 95` bytes) | Optional short description. |
| `base` | `room-day`, `room-night`, `psx3d`, `simple` | Built-in profile to inherit from (`day`/`night` aliases accepted). |
| `top_mode` | `room`, `psx3d_grid`, `backdrop`, `solid` | Controls the top-screen presentation engine. |
| `terms` | `notebook`, `classic` | Accepted and ignored: every look says "postcard". |
| `anim_scale` | `0.0` .. `1.0` | Menu animation speed (`0.0` = instant). |
| `display_font` | `true`, `false` | Use display title font vs clean sans. |
| `font` | `hand`, `clean`, `custom` | Body text font: built-in `Kalam Bold` (`hand`), system sans (`clean`), or custom `assets/font.bcfnt` (auto-detected whenever `assets/font.bcfnt` exists). |

### `[bottom]`

| Key | Values / Limits | Notes |
|---|---|---|
| `border_style` | `wood`, `solid`, `double`, `image`, `none` | Outer bottom-screen frame style. |
| `border_width` | `0` .. `8` px | Clamped automatically. |
| `paper_style` | `ruled`, `grid`, `dots`, `plain`, `image` | Bottom-screen surface style. |
| `bottom_bg_mode` | `stretch`, `tile` | How `assets/bottom_bg.png` is drawn. |
| `button_style` | `sketch`, `clean`, `pill`, `flat` | Sidebar rail button frame style. |
| `highlight_style` | `marker`, `bar`, `glow`, `outline` | Focused row highlight style. |
| `rail_side_default` | `left`, `right` | Default sidebar side (player Settings override this). |
| `rail_labels_default` | `true`, `false` | Show button labels by default (player Settings override this). |
| `row_height` | `20` .. `26` px | Clamped automatically to keep 7–8+ rows per list. |
| `rule_offset_y` | `30` .. `38` px | First horizontal rule Y coordinate (text baseline sits 1 px directly on each rule, measured from the active font). |

### `[colors]`

- **Surfaces & paper:** `surface`, `surface_alt`, `frame_outer`, `frame_inner`, `rule_line`, `margin_line`
- **Typography & accents:** `ink`, `ink_muted`, `heading`, `heading_meta`, `value`, `danger`, `accent`, `accent_2`, `accent_3`, `accent_4`
- **Selection & badges:** `select_fill`, `select_bar`, `select_text`, `badge_bg`, `badge_text`
- **Sidebar & buttons:** `rail_bg`, `rail_divider`, `btn_fill`, `btn_fill_active`, `btn_border`, `btn_ink`, `btn_badge_bg`, `btn_badge_ink`
- **In-game touch pads & stick:** `pad_fill`, `pad_fill_active`, `pad_border`, `pad_ink`, `stick_ring`, `stick_knob`
- **Cards, saves & overlays:** `slot_active`, `slot_empty`, `photo_frame`, `tape_color`, `cork_bg`, `veil`
- **Top-screen overrides:** `top_bg`, `top_sky_top`, `top_sky_bot`, `top_grid`, `room_light`, `room_shade`

## Custom Fonts (`assets/font.bcfnt`)

Room themes default to `font = hand` (the bundled SIL-OFL **Kalam Bold** font at `assets/romfs/font/hand.bcfnt`), while `PSX3D` and `Simple` default to `font = clean` (the 3DS system font).

To ship a custom font with your theme, compile a single-sheet `.bcfnt` (`<= 640 KiB`, `CFNT` header) with devkitPro's `mkbcfnt` and place it at `<theme-dir>/assets/font.bcfnt`:

```sh
/opt/devkitpro/tools/bin/mkbcfnt -s 24 -w whitelist.txt -o assets/font.bcfnt MyFont-Bold.ttf
```

Keep your whitelist compact (ASCII `0x0020..0x007E`, Latin-1 `0x00A0..0x00FF`, and UI punctuation `0x2013`, `0x2014`, `0x2018..0x201D`, `0x2022`, `0x2026`, `0x2190..0x2193`) so the font packs into a single sheet (`~525 KiB`). If `assets/font.bcfnt` is missing, oversized, or corrupt, BreadBox falls back cleanly to `hand.bcfnt` (for `font = hand` / `custom`) or the system font.

## Fonts and Icons Without a Theme (`Fonts/` and `Icons/`)

`Settings → Customize` mixes **Theme**, **Paper**, **Button style**, **Icons** and **Font** independently; a theme is just a preset. Each of **Icons** and **Font** cycles through *Theme* (follow the theme), the built-ins, then whatever you drop on the SD card. No `theme.ini` is needed.

**Built-in fonts** (`assets/romfs/font/`, SIL OFL 1.1, one 24 pt sheet each, ~525 KiB): **Handwritten** (`hand.bcfnt`, Kalam Bold), **Clean** (the 3DS system font, no file), **Classic** (`title.bcfnt`, Michroma, BreadBox's original display font, loaded as its own copy beside the title face), **Mono** (`mono.bcfnt`, JetBrains Mono SemiBold), **Pixel** (`pixel.bcfnt`, Pixelify Sans SemiBold) and **Rounded** (`rounded.bcfnt`, Nunito Bold). `tools/fonts/build-bcfnt.sh` rebuilds the last three with the whitelist in `tools/fonts/whitelist.txt`. Every font is scaled so its capital letters match the others (`ui_face_body_scale`), so they sit on the same ruled lines.

**Built-in icons:** **Hand-drawn** (the sketched icons in `assets/romfs/ui/icons/`) and **Clean** (vector icons, nothing loaded). Icons are chosen apart from Button style: Hand-drawn icons draw on Clean boxes, and Clean icons on Hand-drawn boxes.

**Your own fonts** go in `sdmc:/3ds/BreadBox/Fonts/<name>.bcfnt`, built as in *Custom Fonts* above. A file is listed when its name is 1–32 letters, digits, `_ - .` or inner spaces (no leading dot, no `..`), it is a valid single-sheet `.bcfnt` of at most 640 KiB, and it is not a link. The first 16 by name are listed. A font taken off the card since you chose it reads as *Theme*.

**Your own icon packs** go in `sdmc:/3ds/BreadBox/Icons/<pack>/<icon>.png` (same safe names; 24×24 or 32×32 PNGs of at most 32 KiB, named like a theme's `assets/icons/`: `open`, `play`, `back`, `resume`, `pause`, `notes`, `ff`, `rewind`, `fav`, `sort`, `share`, `scan`, `quit`, `settings`, `options`, `save`, `load`, `cheats`, `slots`, `import`, `copy`, `rename`, `trash`, `pencil`, `eraser`, `undo`, `change`, `reset`, `check`, `cross`, `continue`, `info`). A folder with at least one `.png` is a pack; the first 16 by name are listed. A pack counts toward the 1.0 MiB linear budget like a theme's icons (one 256×128 atlas). An icon the pack lacks is the built-in sketch when the buttons are Hand-drawn, else the clean vector icon.

Both folders are read at start-up (with `Themes/`). The choices are saved in `config.ini` as `ui_font=` (`hand`, `clean`, `classic`, `mono`, `pixel`, `rounded`, `sd:<name>`) and `icon_pack=` (`hand`, `clean`, `sd:<pack>`); *Theme* writes nothing, `X` on the row goes back to it, and the Customize reset clears both.

## Custom 3D Rooms (`assets/room.bbr`) & Wall Poster (`assets/poster.png`)

When `top_mode = room`, BreadBox checks the active theme folder for:

- `assets/room.bbr` — a custom BBR1 v4 room file (`<= 4 MiB`, starts with `BBR1`). See [tools/room/source/SPEC.md](../tools/room/source/SPEC.md) for the BBR1 v4 binary format, required parts (`static`, `a_card`), and required anchors (`pose.home`, `poster`, `board`). Switching themes in Settings reloads the room automatically if the effective `.bbr` path changed; if a custom `.bbr` fails to parse or lacks required room parts, BreadBox falls back cleanly to `romfs:/room/room.bbr`.
- `assets/poster.png` — an optional custom framed wall poster (`<= 128x128`, `<= 64 KiB` PNG) drawn in the room's poster frame, falling back cleanly to the built-in `room_poster.t3x`.
- `assets/props.bbr` — an optional custom BBR1 props file (`<= 4 MiB`).

## In-Game Bottom Screen Auto-Dim

`Settings → Customize → Auto-dim bottom` (enabled by default) dims the bottom touch screen in every game (PlayStation, Game Boy Advance, Game Boy, Game Boy Color, NES and SNES) after 15 seconds without a touch. A touch on an awake screen does what it does awake; the touch that lands on a dimmed screen only wakes it (no button, no Menu) and stays hidden from the game until the finger lifts. Every touch restarts the timer; a notice, a new game and a return from HOME, the lid or the pause card restart it too. While dimmed the bottom screen is redrawn only when something on it changes.

## Validating a Theme on Your Computer

Run the standalone validator script (requires only Python 3, no extra packages):

```sh
python3 tools/themes/validate-theme.py path/to/your-theme
```

It checks the folder ID, `theme.ini` schema, hex colors, PNG dimensions and sizes, `font.bcfnt` (`CFNT` magic + size cap), `room.bbr` / `props.bbr` (`BBR1` magic + size cap), `poster.png`, WAV headers, symlinks, and the 1.0 MiB linear RAM budget before you copy the folder onto your SD card. Pass `--allow-builtin` to validate a built-in manifest under `assets/romfs/themes/`.
