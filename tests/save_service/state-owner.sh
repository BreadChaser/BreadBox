#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/state_owner.c \
 app/services/bb_paths.c app/ui/{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c -lz -o "$out/state-owner"
mkdir "$out/state-owner-fixture"; "$out/state-owner" "$out/state-owner-fixture"
