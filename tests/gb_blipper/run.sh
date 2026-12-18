#!/usr/bin/env bash
# The Game Boy resampler's joint stereo push against the per-channel scan, under the sanitizers.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/gb-blipper.XXXXXX")
core=systems/gb/core/libgambatte/libretro
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -I"$core" tests/gb_blipper/check.c "$core/blipper.c" -o "$out/check"
"$out/check"
