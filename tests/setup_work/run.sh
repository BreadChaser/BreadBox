#!/usr/bin/env sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -DBB_SETUP_TEST -I"$root/include/breadbox" \
    "$root/app/ui/bb_setup.c" "$root/tests/setup_work/check.c" -o "$tmp/check"
"$tmp/check"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -DBB_SETUP_TEST -DBB_NEW_GAME_FOLDERS=1 -I"$root/include/breadbox" \
    "$root/app/ui/bb_setup.c" "$root/tests/setup_work/check.c" -o "$tmp/check-folders"
"$tmp/check-folders"

"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -DBB_NEW_GAME_FOLDERS=1 \
    -I"$root/tests/app/host" -I"$root/include/breadbox" "$root/tests/setup_work/save_warning.c" -o "$tmp/save_warning"
"$tmp/save_warning"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$root/app/ui" \
    "$root/tests/setup_work/startup.c" -o "$tmp/startup"
"$tmp/startup"

printf '#include <3ds.h>\n#define SYSCLOCK_ARM11 1000\nu64 svcGetSystemTick(void);\nvoid room_scene_library_follow(bool);\nbool gspHasGpuRight(void);\n' > "$tmp/gsp.h"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -DBB_SETUP_TEST -include "$tmp/gsp.h" \
    -I"$root/tests/app/host" -I"$root/include/breadbox" -I"$root/app/ui" \
    "$root/app/ui/bb_setup.c" "$root/app/ui/home_setup.c" "$root/tests/setup_work/home_setup.c" -o "$tmp/home_setup"
"$tmp/home_setup"

"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -I"$root/platform/3ds" -I"$root/app/ui" \
    "$root/tests/setup_work/startup_present.c" -o "$tmp/startup_present"
"$tmp/startup_present"
# Setup's save move job with a library-row system (PlayStation): early, late, never final (one process per case).
for case in early late restart never full-begin full-finish; do
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -DBB_NEW_GAME_FOLDERS=1 -I"$root/include/breadbox" -I"$root/app/services" \
    -I"$root/systems/ps1" "$root/app/services/setup_save_move.c" "$root/tests/setup_work/save_move_library.c" \
    -Wl,--wrap=time -o "$tmp/save_move_library"
SETUP_CASE=$case "$tmp/save_move_library"
done
