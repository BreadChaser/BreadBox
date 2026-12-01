#!/usr/bin/env bash
# Game Boy cartridge identity under the sanitizers.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/gb-cart.XXXXXX")
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all \
 -Isystems/gb -Isystems/common -Iinclude/breadbox -Icore/deps/libretro-common/include \
 tests/gb_cart/check.c systems/gb/gb_mem.c -lz -o "$out/check"
"$out/check" "$out"
