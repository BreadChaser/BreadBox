#!/usr/bin/env bash
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out=$(mktemp -d "${TMPDIR:-/tmp}/snes-cheat-dispatch.XXXXXX")
cc -std=gnu11 -Wall -Wextra -Werror -DBB_PROGRESS_PATHS_PROBE=1 \
  -I"$root/tests/retro_host/ctr" -I"$root/include/breadbox" \
  "$root/tests/snes_cheat_dispatch/check.c" "$root/systems/snes/snes_cheat_pause.c" \
  -o "$out/check"
"$out/check"
