#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
python3 "$root/tests/settings_b/registered.py"
export PSX3D_TITLE_FONT="$root/tests/app/host/Michroma-Regular.ttf"
export PSX3D_BODY_FONT="$root/tests/fonts/DejaVuSans.ttf"
tmp=$(mktemp -d)
mkdir -p "$tmp/romfs:/text" && cp "$root/assets/romfs/text/en.txt" "$tmp/romfs:/text/"   # the description table, where the app reads it
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/settings_b/scope_files.sh" "$tmp"
python3 "$root/tests/settings_b/share-top.py" > "$tmp/share-top.inc"
cc -DSHARE_TOP_TEST=\"$tmp/share-top.inc\" -std=gnu11 -w -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/ps1" -I"$root/core/deps/libretro-common/include" \
 -DPSX3D_TEST_PRESETS="\"$root/assets/romfs/presets\"" $(pkg-config --cflags freetype2) \
 "$root/tests/settings_b/model.c" "$root/platform/3ds/audio_boost.c" "$root/app/ui/bb_text.c" "$root/app/ui/desc_note.c" "$root/app/services/app_version.c" "$root/systems/ps1/clip.c" "$root/app/ui/safefile.c" "$root/app/services/bb_paths.c" "$root/tools/input-replay/mock-core.c" \
 $(pkg-config --libs freetype2) -lz -lm -o "$tmp/check"
(cd "$tmp" && ./check) | tee "$tmp/model-results"
cc -std=gnu11 -w -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/ps1" -I"$root/core/deps/libretro-common/include" \
 -DPSX3D_TEST_PRESETS="\"$root/tests/settings/fixtures/presets\"" -DPSX3D_DEFAULTS="\"$root/assets/romfs/presets/defaults.ini\"" $(pkg-config --cflags freetype2) \
 "$root/app/services/bb_paths.c" "$root/app/services/bb_bios.c" "$root/systems/ps1/ps1_bios_files.c" "$root/systems/gba/gba_bios_files.c" "$root/systems/ps1/ps1_bios.c" -I"$root/core/include" "$root/tests/settings_b/ps1.c" "$root/app/ui/bb_text.c" "$root/app/ui/desc_note.c" "$root/systems/ps1/clip.c" "$root/app/ui/safefile.c" "$root/tools/input-replay/mock-core.c" \
 -DBB_RETRO_SPEED -I"$root/overlays/controls_diagram" -I"$root/systems/common" "$root/tests/settings_b/controls_game.c" \
 "$root/app/ui/components/r15_picker.c" "$root/overlays/controls_diagram/"{cd_model,cd_view,cd_layout,cd_ps1,cd_retro}.c "$root/systems/common/retro_host.c" \
 "$root/app/ui/bb_controls.c" "$root/app/ui/bb_profile.c" -include "$root/tests/control_view/hostctr.h" \
 $(pkg-config --libs freetype2) -Wl,--wrap=safe_begin -lz -lm -o "$tmp/check"
mkdir "$tmp/controls" "$tmp/ps1-card"
(cd "$tmp/ps1-card" && SCOPE_FILES=1 ../check)
for system in ps1 gba gb nes; do
 for phase in read-default assign read-remap reset read-default; do
  (cd "$tmp/controls" && CONTROLS_SYSTEM=$system CONTROLS_PHASE=$phase ../check)
 done
done
(cd "$tmp/controls" && CONTROLS_HOTKEYS=1 ../check)
(cd "$tmp" && ./check)
cc -std=gnu11 -w -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections -DAPP_BREADBOX \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" -I"$root/core/deps/libretro-common/include" \
 "$root/app/ui/bb_text.c" "$root/app/ui/desc_note.c" "$root/app/ui/config_scope.c" "$root/app/services/bb_paths.c" "$root/app/services/bb_bios.c" "$root/systems/ps1/ps1_bios_files.c" "$root/systems/gba/gba_bios_files.c" "$root/systems/gba/gba_bios_choice.c" "$root/tests/settings_b/gba.c" "$root/systems/gba/gba_settings.c" "$root/systems/gba/gba_color.c" "$root/systems/gba/gba_settings_ui.c" "$root/systems/gba/gba_touch.c" "$root/app/ui/ui_play_controls.c" -DUI_PLAY_HOST \
 "$root/systems/common/control_schemas.c" "$root/app/ui/bb_controls.c" "$root/app/ui/bb_profile.c" "$root/app/ui/bb_cheats.c" "$root/app/ui/bb_cheatdb.c" "$root/app/ui/safefile.c" -Wl,--wrap=fopen,--wrap=rename -lz -lm -o "$tmp/check"
mkdir "$tmp/gba-card"
ln -s "$tmp/romfs:" "$tmp/gba-card/romfs:"
(cd "$tmp/gba-card" && SCOPE_FILES=1 ../check)
(cd "$tmp" && ./check) > "$tmp/gba-results"
cat "$tmp/gba-results"
cc -std=gnu11 -w -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/ps1" -I"$root/core/deps/libretro-common/include" \
 -DPSX3D_TEST_PRESETS="\"$root/tests/settings/fixtures/presets\"" -DPSX3D_DEFAULTS="\"$root/assets/romfs/presets/defaults.ini\"" $(pkg-config --cflags freetype2) \
 "$root/app/services/bb_paths.c" "$root/app/services/bb_bios.c" "$root/systems/ps1/ps1_bios_files.c" "$root/systems/gba/gba_bios_files.c" "$root/systems/ps1/ps1_bios.c" -I"$root/core/include" "$root/tests/settings_b/candidate-ledger.c" "$root/app/ui/bb_text.c" "$root/app/ui/desc_note.c" "$root/systems/ps1/clip.c" "$root/app/ui/safefile.c" "$root/tools/input-replay/mock-core.c" \
 $(pkg-config --libs freetype2) -lz -lm -o "$tmp/ledger"
(cd "$tmp" && timeout 120 ./ledger) > "$tmp/ps1-rows.tsv"
python3 "$root/tests/settings_b/fit.py" "$tmp/model-results"
python3 "$root/tests/settings_b/inventory.py" "$root/tests/settings_b/v1-r2-ps1-rows.tsv" "$tmp/ps1-rows.tsv" "$tmp/gba-results" "$tmp/model-results"
python3 "$root/tests/settings_b/ledger.py"

# Save Slots settings page.
cc -std=gnu11 -w -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" \
 -I"$root/core/deps/libretro-common/include" -DBB_NEW_GAME_FOLDERS=1 "$root/tests/settings_b/slots.c" "$root/app/services/bb_slot_look.c" -o "$tmp/slots"
"$tmp/slots"
