#!/bin/bash
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 "$root/tests/app/datapack/fixtures.py" "$root" "$tmp"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-pie -no-pie -g -DDATAPACK_TEST -DBB_CHEAT_EXTENDED_KEY=1 -DBB_UI_FIXTURES \
  -I"$root/tests/app/host" -I"$root/tests/app/dev" -I"$root/app/ui" -I"$root/include/breadbox" \
  -I"$root/platform/3ds" -I"$root/app/services" -I"$root/core/deps/libretro-common/include" \
  "$root/tests/app/datapack/check.c" "$root/app/services/datapack.c" \
  "$root/app/services/bb_storage.c" "$root/app/services/bb_paths.c" \
  "$root/app/services/datapack_files.c" "$root/app/services/datapack_manifest.c" \
  "$root/systems/ps1/presets.c" "$root/app/ui/safefile.c" "$root/app/ui/bb_cheatdb.c" \
  -Wl,--wrap=fopen -lcrypto -lz -o "$tmp/check"
nm "$tmp/check" > "$tmp/check.symbols"
if grep -Eq ' datapack_fixture_(enabled|fetch)$' "$tmp/check.symbols"; then
  echo 'Generic UI fixtures unexpectedly enable the data pack fixture' >&2
  exit 1
fi
cd "$tmp"
./check "$root/tests/datapack/manifest-vectors.txt"
