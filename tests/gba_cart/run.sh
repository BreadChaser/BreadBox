#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
  $(pkg-config --cflags minizip) "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" "$root/systems/gba/gba_spine_publisher.c" \
  "$root/tests/gba_cart/check.c" $(pkg-config --libs minizip) -lcrypto -lz \
  -Wl,--wrap=crc32,--wrap=fread,--wrap=setvbuf,--wrap=ftruncate,--wrap=malloc,--wrap=unzReadCurrentFile,--wrap=fwrite,--wrap=fclose,--wrap=stat,--wrap=fstat,--wrap=fill_fopen64_filefunc -o "$tmp/check"
(cd "$tmp" && ./check)
