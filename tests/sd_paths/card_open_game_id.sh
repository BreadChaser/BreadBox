#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/card-open-game-id.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread -fsanitize=address,undefined -g \
	-I"$repo/include/breadbox" -I"$repo/systems/nes" -I"$repo/systems/ps1" -I"$repo/app/services" -I"$repo/app/ui" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/card_open_game_id.c" \
	"$repo/systems/nes/nes_progress.c" \
	"$repo/systems/ps1/"{ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv}.c \
	"$repo/app/services/"{bb_paths,bb_slot_store,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history}.c \
	-Wl,--wrap=fopen,--wrap=fread,--wrap=ferror -lz -o "$tmp/card_open_game_id"
mkdir -p "$tmp/run"
(cd "$tmp/run" && "$tmp/card_open_game_id" "$@")
