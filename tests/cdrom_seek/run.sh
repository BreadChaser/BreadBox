#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
core="$here/../../core"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CC:-cc} -std=gnu11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$core/libpcsxcore" -I"$core/include" "$here/check.c" "$core/libpcsxcore/cdrom.c" -o "$tmp/check"
"$tmp/check"
