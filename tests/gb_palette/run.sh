#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out=${TMPDIR:-/tmp}/gb-palette-build
mkdir -p "$out"
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Wno-misleading-indentation \
 -I"$root/systems/gb" -I"$root/systems/common" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/core/deps/libretro-common/include" \
 "$root/tests/gb_palette/check.c" "$root/systems/gb/gb_retro.c" "$root/systems/gb/gb_cart.c" "$root/systems/common/gb_mem.c" "$root/systems/common/retro_host.c" -lz -lm -o "$out/check"
"$out/check"
