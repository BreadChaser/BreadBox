#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
printf '# a table with the lines a hand edit can leave\nk.general=General text.\nk.empty=\n\nk.value.fast_on=The fast one.\nk.value.fast_on.cost_new=minor\nk.value.fast_on.cost_text=Slightly slower.\n=no key\n' > "$tmp/en.txt"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -DBB_TEXT_FILE="\"$tmp/en.txt\"" \
 -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" "$root/tests/bb_text/check.c" "$root/app/ui/bb_text.c" -o "$tmp/check"
"$tmp/check"
