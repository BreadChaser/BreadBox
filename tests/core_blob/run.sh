#!/usr/bin/env bash
# The loadable core's header checks and reader (include/breadbox/core_blob.h), under the sanitizers; then the build
# tool's identity, import rules and generated wrappers (check.py).
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/core-blob.XXXXXX")
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -Iinclude/breadbox tests/core_blob/check.c -o "$out/check"
"$out/check"
python3 tests/core_blob/check.py "$out"

# Give the device sources a generated-header location without a 3DS toolchain.
mkdir -p "$out/systems/gb" "$out/build/systems/gb"
printf '#define BB_GB_LOADABLE_BYTES (512u * 1024u)\n' > "$out/build/systems/gb/loadable.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -Iinclude/breadbox -Isystems/gb -Itests/retro_host/ctr -I"$out/systems/gb" \
 tests/core_blob/gb_loader.c systems/gb/gb_blob.c -Wl,--wrap=open -o "$out/gb_loader"
"$out/gb_loader"
