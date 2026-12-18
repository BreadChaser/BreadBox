#!/bin/bash
# The PlayStation system reset (config_reset_defaults) must not touch app-owned values or the shared speed hotkeys.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 "$root/tools/build/changelog.py" "$root/CHANGELOG.md" "$root/apps/breadbox/version.h" "$tmp/whatsnew_text.h"
cc -D_GNU_SOURCE -I"$tmp" -pthread -Wl,--wrap=fopen,--wrap=ui_confirm_notice,--wrap=ui_confirm_destructive,--wrap=rename,--wrap=remove -std=gnu11 -w -fsanitize=address,undefined -g \
  -I"$root/tests/app/host" -I"$root/core/deps/libretro-common/include" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" \
  -DPSX3D_TEST_PRESETS="\"$root/assets/romfs/presets\"" $(pkg-config --cflags freetype2) \
  "$root/tests/config_reset/check.c" "$root/app/ui/config_recovery.c" "$root/app/ui/whatsnew.c" "$root/app/ui/whatsnew_seen.c" "$root/app/services/app_version.c" "$root/app/ui/whatsnew_model.c" \
  -include "$root/tests/save_service/platform_sdk.h" "$root/systems/ps1/clip.c" "$root/app/services/bb_paths.c" "$root/app/ui/safefile.c" "$root/app/ui/desc_note.c" "$root/tools/input-replay/mock-core.c" \
  $(pkg-config --libs freetype2) -lz -lm -o "$tmp/check"
(cd "$tmp" && ./check)
