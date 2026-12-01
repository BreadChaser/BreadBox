#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -I"$root/include/breadbox" -I"$root/tests/app/host" \
 "$root/tests/page_turn/check.c" "$root/app/ui/page_turn_model.c" -lm -o "$out/check"
"$out/check"
