#!/bin/bash
# The Room game card (app/ui/shelf_card.c): tabs and their touch targets, bars on the rules, facts, layout.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -DBB_MENU_SCRIPT -fsanitize=address,undefined -fno-sanitize-recover=all \
 -I"$root/tests/app/host" -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" \
 -I"$root/core/deps/libretro-common/include" "$root/tests/shelf_card/check.c" -lm -o "$out/check"
"$out/check"
