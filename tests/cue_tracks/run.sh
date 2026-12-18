#!/bin/sh
# Host check of the disc reader with a many-file .cue under a small open-file limit (ASan/UBSan).
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wno-unused-function -Wno-unused-variable -fsanitize=address,undefined -fno-sanitize-recover=all -g \
	-I"$root/core/libpcsxcore" -I"$root/core/include" -I"$root/core" -I"$root/core/deps/libretro-common/include" \
	"$here/check.c" -lz -o "$tmp/check"
mkdir "$tmp/disc"
"$tmp/check" "$tmp/disc"
