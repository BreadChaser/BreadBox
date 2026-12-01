#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Itests/app/host/skip -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Wall -Wextra -Wno-unused-function -Wno-unused-variable -g \
 -fsanitize="${COVERS_SANITIZER:-address,undefined}" -pthread \
 tests/app/covers/lanes.c app/ui/covers_png.c app/ui/covers_pack.c \
 app/ui/boxart.c app/ui/safefile.c \
 $(pkg-config --cflags --libs libpng libcurl) -lm -DCOVER_LANE_IDLE_MS=30 -Wl,--wrap=curl_multi_poll,--wrap=covers_mark_decode,--wrap=boxart_misses_save,--wrap=opendir,--wrap=fopen,--wrap=remove -o "$tmp/check"
(cd "$tmp" && timeout 60 ./check)
