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
mkdir -p "$out/systems/gb" "$out/build/systems/gb" "$out/build/systems/nes"
for system in gb nes; do
 PYTHONPATH=tools/build python3 -c 'import sys; from coremk import loadable_header; print(loadable_header(sys.argv[1]), end="")' \
  "$system" > "$out/build/systems/$system/loadable.h"
done
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -no-pie -DBB_MULTIPLE_LOADABLE_CORES -DBB_SHARED_CORE_BLOB_READ -Iinclude/breadbox -Isystems/gb -Isystems/nes \
 -Itests/retro_host/ctr -I"$out/systems/gb" tests/core_blob/gb_loader.c systems/gb/gb_blob.c systems/nes/nes_blob.c \
 systems/common/core_blob_reader.c \
 -Wl,--wrap=open -o "$out/gb_loader"
(cd "$out" && ./gb_loader)

python3 tools/build/retro-bindings.py nes qnes_ "$out/nes_bindings.c" --session-memory --memory-provider=gb --loadable
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -no-pie -Iinclude/breadbox -Isystems/common -Icore/deps/libretro-common/include \
 tests/core_blob/nes_session.c "$out/nes_bindings.c" systems/common/gb_mem.c -pthread -o "$out/nes_session"
"$out/nes_session"
