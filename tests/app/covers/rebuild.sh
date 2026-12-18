#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sanitizer="${COVERS_SANITIZER:-address,undefined}"; scope=""   # use-after-scope only with ASan (TSan refuses it)
case "$sanitizer" in *address*) scope=-fsanitize-address-use-after-scope;; esac
cc -std=gnu11 -Itests/app/host/skip -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Wall -Wextra -Wno-unused-function -Wno-unused-variable -g \
 -fsanitize="$sanitizer" $scope -pthread \
 tests/app/covers/rebuild.c app/services/bb_dns.c app/ui/covers_png.c app/ui/covers_pack.c \
 app/ui/boxart.c app/ui/bb_names.c app/ui/safefile.c \
 $(pkg-config --cflags --libs libpng libcurl) -lm -Wl,--wrap=curl_multi_poll -o "$tmp/check"
(cd "$tmp" && ./check)

# The same publication gate must drain GBA borrowers, too.
cc -std=gnu11 -Itests/app/host/skip -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Wall -Wextra -Wno-unused-function -Wno-unused-variable -g \
 -fsanitize="$sanitizer" $scope -pthread \
 tests/app/covers/rebuild.c app/services/bb_dns.c app/ui/covers_png.c app/ui/covers_pack.c \
 app/ui/boxart.c app/ui/bb_names.c systems/gba/gba_boxart.c app/ui/safefile.c \
 $(pkg-config --cflags --libs libpng libcurl minizip) -lm -Wl,--wrap=curl_multi_poll -o "$tmp/gba-check"
(cd "$tmp" && ./gba-check)
