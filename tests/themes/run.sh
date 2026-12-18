#!/usr/bin/env bash
# Theme pack engine, runtime asset budget, Round 15 chrome, and validator self-tests (ASan+UBSan).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/bb-themes.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# 1. Pure C99 strict compile check on theme_pack.c, theme_assets.c, r15_chrome.c, r15_screens.c, bb_slot_ui.c (zero 3DS SDK headers!)
cc -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I"$root/include/breadbox" -c "$root/app/ui/theme_pack.c" -o "$tmp/theme_pack_c99.o"
cc -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I"$root/include/breadbox" -c "$root/app/ui/theme_assets.c" -o "$tmp/theme_assets_c99.o"
cc -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I"$root/include/breadbox" -c "$root/app/ui/r15_chrome.c" -o "$tmp/r15_chrome_c99.o"
cc -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I"$root/include/breadbox" -c "$root/app/ui/r15_screens.c" -o "$tmp/r15_screens_c99.o"
cc -std=c99 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -I"$root/include/breadbox" -c "$root/app/ui/bb_slot_ui.c" -o "$tmp/bb_slot_ui_c99.o"

# 2. Full ASan + UBSan runtime test suite linking theme_pack, theme_assets, r15_chrome, theme, look_theme
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all -Wl,--wrap=fread \
	-I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" \
	-I"$root/core/deps/libretro-common/include" \
	"$root/tests/themes/theme_engine_test.c" \
	"$root/app/ui/theme_pack.c" \
	"$root/app/ui/theme_assets.c" \
	"$root/app/ui/r15_chrome.c" \
	"$root/app/ui/theme.c" \
	"$root/app/ui/look_theme.c" \
	-lm -o "$tmp/theme_engine_test"

mkdir -p "$tmp/work"
"$tmp/theme_engine_test" "$tmp/work" "$root"

# 2b. Unified bottom-screen layouts & Save Slots UI suite (ASan+UBSan), with and without per-game folders
for folders in 1 0; do
cc -std=gnu11 -g -Wall -Wextra -Werror -DBB_NEW_GAME_FOLDERS=$folders -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I"$root/include/breadbox" \
	"$root/tests/themes/r15_screens_test.c" \
	"$root/app/ui/theme_pack.c" \
	"$root/app/ui/theme_assets.c" \
	"$root/app/ui/r15_chrome.c" \
	"$root/app/ui/r15_screens.c" \
	"$root/app/ui/bb_slot_ui.c" \
	-lm -o "$tmp/r15_screens_test$folders"
"$tmp/r15_screens_test$folders"
done

# 3. Standalone Python validator self-tests
python3 "$root/tests/themes/validate_test.py"

# 4. Existing theme scenes & pinned values checks
python3 "$root/tests/themes/run.py"
python3 "$root/tests/themes/values.py"
python3 "$root/tests/themes/home_continue_keys.py"
