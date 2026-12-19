#!/usr/bin/env bash
# Game Boy cartridge identity under the sanitizers.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/gb-cart.XXXXXX")
for layout in loose folders; do
 flags=()
 if [[ $layout == folders ]]; then flags=(-DBB_NEW_GAME_FOLDERS=1); fi
 cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all \
  "${flags[@]}" -Isystems/gb -Isystems/common -Iinclude/breadbox -Icore/deps/libretro-common/include \
  tests/gb_cart/check.c systems/common/gb_mem.c -lz -o "$out/check"
 mkdir "$out/$layout"
 "$out/check" "$out/$layout"
done
