#!/usr/bin/env bash
# The Controls view: the shared-profile backend on real profile files, the PlayStation backend over stand-ins, and
# the screen's layout and input flow. The backends live in the overlay and reach the app through a services table.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
flags=(-std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gb_host/stubs -include tests/control_view/hostctr.h -Icore/deps/libretro-common/include -Ioverlays/controls_diagram)
cc "${flags[@]}" tests/control_view/picker.c app/ui/components/r15_picker.c -o "$out/picker"
"$out/picker"
cd_core=(overlays/controls_diagram/cd_view.c)
cc "${flags[@]}" -DBB_BUTTON_CLOCK_TEST tests/control_view/retro.c "${cd_core[@]}" overlays/controls_diagram/cd_retro.c app/ui/bb_controls.c app/ui/bb_profile.c \
 app/ui/config_scope.c app/services/bb_paths.c app/ui/safefile.c -lz -o "$out/retro"
(cd "$out" && ./retro)
cc "${flags[@]}" -DBB_RETRO_SPEED -DBB_BUTTON_CLOCK_TEST tests/control_view/four_face.c "${cd_core[@]}" overlays/controls_diagram/cd_retro.c app/ui/bb_controls.c app/ui/bb_profile.c \
 app/ui/config_scope.c app/services/bb_paths.c app/ui/safefile.c -lz -o "$out/four_face"
(cd "$out" && ./four_face)
cc "${flags[@]}" -ffunction-sections -Dr15_rect_contains=host_contains -Dr15_list_hit=host_hit -Dr15_scrollbar_rect=host_scroll -c app/ui/r15_chrome.c -o "$out/chrome.o"
cc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections tests/control_view/ps1.c "$out/chrome.o" app/ui/components/r15_picker.c overlays/controls_diagram/cd_model.c overlays/controls_diagram/cd_layout.c "${cd_core[@]}" overlays/controls_diagram/cd_ps1.c -lm -o "$out/ps1"
"$out/ps1"
cc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -DUI_PLAY_HOST tests/control_view/flow.c "$out/chrome.o" app/ui/ui_play_controls.c app/ui/components/r15_picker.c overlays/controls_diagram/cd_model.c overlays/controls_diagram/cd_layout.c "${cd_core[@]}" -lm -o "$out/flow"
"$out/flow"
cc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections tests/control_view/marks.c app/ui/components/r15_picker.c overlays/controls_diagram/cd_layout.c -o "$out/marks"
"$out/marks"
