#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bin=$(mktemp "${TMPDIR:-/tmp}/gba-indexed.XXXXXX")
trap 'rm -f "$bin"' EXIT
flags=(-DINLINE=inline -DFRONTEND_SUPPORTS_RGB565 -O1 -g -fsanitize=address,undefined -Wno-unused-parameter -Wno-narrowing -I gba-core -I gba-core/libretro/libretro-common/include)
# production: a frame with a brightness effect falls back to the direct renderer (the GPU palette tables fade the old way)
c++ "${flags[@]}" tests/gba_indexed/check.cc -o "$bin"
"$bin"
# the compositor itself, without that fallback: it must equal the direct renderer on every window, sprite and effect case
c++ "${flags[@]}" -DGIX_NO_BRIGHTNESS_FALLBACK tests/gba_indexed/check.cc -o "$bin"
GIX_NO_BRIGHTNESS_FALLBACK_BUILD=1 "$bin"
