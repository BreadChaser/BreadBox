#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags=(-std=gnu11 -g -O1 -Wall -Wno-unused-function -Wno-unused-variable
 -Wno-sign-compare -ffunction-sections -fdata-sections
 -fsanitize=address,undefined -fno-sanitize-recover=all
 -DHAVE_CHD -DUSE_ASYNC_CDROM -DDRC_DISABLE -Icore/include -Icore/libpcsxcore
 -Icore/deps/libchdr/include -Icore/deps/libretro-common/include)
cc "${flags[@]}" -DCHD_TEST_STUB tests/chd_read/check.c -Wl,--gc-sections -lz -o "$tmp/check"
"$tmp/check"
python3 tests/chd_read/fixtures.py "$tmp" "${flags[@]}"
