#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude/breadbox -Iapp/ui -Iplatform/3ds -Isystems/ps1 -Icore/include -Icore/deps/libretro-common/include \
 -ffunction-sections -fdata-sections \
 tests/postcard_delete/check.c systems/ps1/statefile.c app/ui/{postcard_files,safefile,history}.c \
 -Wl,--gc-sections -Wl,--wrap=fopen,--wrap=fclose,--wrap=rename,--wrap=remove,--wrap=mkdir,--wrap=unlink,--wrap=malloc,--wrap=opendir,--wrap=readdir,--wrap=rmdir,--wrap=fsync -lz -o "$out/check"
(cd "$out" && ./check)
