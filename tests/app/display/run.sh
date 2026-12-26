#!/usr/bin/env bash
# display_fit (systems/ps1/display.c) on the host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
# The real scanout must reach the tested adapter, without wrapping other images.
grep -Fq "video.o: CFLAGS += -DC2D_DrawImage=ps1_draw_scanout" "$here/../../../build/3ds/Makefile"
out=$(mktemp -d "${TMPDIR:-/tmp}/psx3d-display.XXXXXX")
trap 'rm -rf "$out"' EXIT
cc -std=c99 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -g \
	-I"$here/../../../app/ui" -I"$here/../../../include/breadbox" -I"$here/../../../platform/3ds" "$here/check.c" "$here/../../../systems/ps1/display.c" -lm -o "$out/check"
"$out/check"
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g \
	-I"$here" -I"$here/../../../include/breadbox" "$here/scanout.c" "$here/../../../systems/ps1/ps1_scanout.c" -lm -o "$out/scanout"
"$out/scanout"
