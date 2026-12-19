#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -D__3DS__ \
 -I"$root/tests/ps1_gamecfg" -I"$root/include/breadbox" \
 -c "$root/systems/ps1/gamecfg.c" -o "$work/gamecfg.o"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Wl,--wrap=fopen \
 -I"$root/include/breadbox" "$root/tests/ps1_gamecfg/check.c" "$work/gamecfg.o" "$root/app/services/bb_paths.c" "$root/systems/ps1/gamecfg_hold.c" \
 "$root/app/ui/config_scope.c" "$root/app/ui/safefile.c" -o "$work/check"
(cd "$work" && ./check)
