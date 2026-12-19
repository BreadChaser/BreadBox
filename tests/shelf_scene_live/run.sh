#!/bin/sh
# Every shelf-scene and kept-shelf entry point in every scene state, shipping and test-hook builds, under ASan/UBSan.
# SRC=<dir with app/ui> runs the same check on other sources (an older revision's, to see it fail).
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
src=${SRC:-$root}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
status=0
for build in shipping fixtures; do
	defs=; [ $build = fixtures ] && defs=-DBB_UI_FIXTURES
	flags="-std=gnu11 -g -O1 -D__3DS__ -DSPINE_CAPS_FILE=\"$root/assets/romfs/font/spine_caps.cov\" $defs -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer \
		-I$here/host -I$src/app/ui -I$root/include/breadbox -I$root/platform/3ds"
	cc $flags -Wall -Wextra -Werror -c "$here/check.c" -o "$tmp/check.o"
	cc $flags -w -c "$here/stubs.c" -o "$tmp/stubs.o"
	for f in shelf_scene shelf_scene_spines shelf_scene_draw shelf_scene_title spine_caps spine_kept; do cc $flags -w -c "$src/app/ui/$f.c" -o "$tmp/$f.o"; done
	for f in room_bbr shelf_frame box_fallback; do cc $flags -w -c "$root/app/ui/$f.c" -o "$tmp/$f.o"; done
	cc $flags "$tmp"/*.o -lm -o "$tmp/check-$build"
	rm -f "$tmp"/*.o
	echo "$build build:"
	ASAN_OPTIONS=detect_leaks=0 "$tmp/check-$build" "$root/assets/romfs/room/room.bbr" || status=1
done
exit $status
