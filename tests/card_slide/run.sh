#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -I"$root/include/breadbox" -I"$root/tests/app/host" \
 "$root/tests/card_slide/check.c" "$root/app/ui/ui_card_slide.c" -lm -o "$out/check"
"$out/check"
