#!/usr/bin/env bash
# Host test of the page drawings (doodle_model.c) on the real crash-safe file code (safefile.c).
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 -DSAFEFILE_TEST \
 -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" \
 "$root/tests/doodle/check.c" "$root/app/ui/doodle_model.c" "$root/app/ui/safefile.c" -lm -o "$out/check"
TMPDIR="$out" "$out/check"
cflags=(-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1)
cc "${cflags[@]}" -I"$root/include/breadbox" -c "$root/app/ui/doodle_model.c" -o "$out/doodle_model.o"
cc "${cflags[@]}" -I"$root/include/breadbox" -c "$root/app/ui/safefile.c" -o "$out/safefile.o"
cc "${cflags[@]}" -I"$root/include/breadbox" -pthread -c "$root/app/services/bb_paths.c" -o "$out/bb_paths.o"
cp "$root/app/ui/doodle.c" "$out/doodle.c"
cc "${cflags[@]}" -Wno-pointer-to-int-cast -pthread -D__3DS__ \
 -I"$root/tests/page_turn/fault" -I"$root/include/breadbox" -I"$root/app/ui" \
 -Wl,--wrap=opendir,--wrap=fopen \
 "$out/doodle.c" "$root/tests/doodle/async_shelf.c" \
 "$out"/{doodle_model,safefile,bb_paths}.o -lm -o "$out/async_shelf"
TMPDIR="$out" "$out/async_shelf"
