#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/ps1-move.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/ps1-move-card"
python3 "$repo/tests/look_equivalence/extract.py" "$repo/app/ui/bb_card_postcards.c" bb_card_postcards_match > "$tmp/picker-path.inc"
side_cc() {   # the real 0.9.5 save-name lookup (systems/ps1/saveid.c as it is), host headers, built apart
	cc -std=gnu11 -g -O1 -w -D_GNU_SOURCE -DBB_NEW_GAME_FOLDERS=1 -fsanitize=address,undefined "$@" \
		-I"$repo/tests/app/host" -I"$repo/core/deps/libretro-common/include" -I"$repo/app/ui" \
		-I"$repo/include/breadbox" -I"$repo/platform/3ds" -I"$repo/systems/ps1" \
		-c "$repo/tests/sd_paths/ps1_saveid_side.c"
}
side_cc -o "$tmp/saveid_side.o"
side_cc -DPS1_SAVEID_PREFIXED=1 -o "$tmp/saveid_side_prefixed.o"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread -fsanitize=address,undefined -g \
	-I"$repo/include/breadbox" -I"$repo/systems/ps1" -I"$tmp" \
	-DBB_NEW_GAME_FOLDERS=1 -DBB_DEV_RESYNC_LOG=1 \
	"$repo/tests/sd_paths/ps1_move.c" \
	"$repo/systems/ps1/"{ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv,ps1_slot_ports,gamecfg,gamecfg_hold}.c \
	"$tmp/saveid_side.o" \
	"$repo/app/services/"{bb_paths,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history,config_scope}.c \
	-Wl,--wrap=fwrite,--wrap=write,--wrap=rename,--wrap=renameat2,--wrap=mkdir,--wrap=link,--wrap=readdir -lz -o "$tmp/ps1_move"
(cd "$tmp/ps1-move-card" && ../ps1_move)

mkdir -p "$tmp/ps1-audit-card"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread -fsanitize=address,undefined -g \
	-I"$repo/include/breadbox" -I"$repo/systems/ps1" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/ps1_move_audit.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir \
	"$repo/systems/ps1/"{ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv}.c \
	"$tmp/saveid_side.o" \
	"$repo/app/services/"{bb_paths,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history}.c \
	-Wl,--wrap=fopen,--wrap=fclose,--wrap=fread,--wrap=stat,--wrap=opendir,--wrap=readdir -lz -o "$tmp/ps1_move_audit"
(cd "$tmp/ps1-audit-card" && ../ps1_move_audit)

mkdir -p "$tmp/ps1-launch-card"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread -fsanitize=address,undefined -g \
	-I"$repo/include/breadbox" -I"$repo/systems/ps1" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/ps1_launch_route.c" \
	"$repo/systems/ps1/"{ps1_launch_route,ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv}.c \
	"$tmp/saveid_side_prefixed.o" \
	"$repo/app/services/"{bb_paths,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history,postcard_files}.c \
	-Wl,--wrap=fwrite,--wrap=write,--wrap=rename,--wrap=renameat2,--wrap=mkdir,--wrap=link,--wrap=fopen -lz -o "$tmp/ps1_launch_route"
(cd "$tmp/ps1-launch-card" && ../ps1_launch_route)

mkdir -p "$tmp/ps1-setup-card" "$tmp/ps1-group-card"
python3 "$repo/tests/look_equivalence/extract.py" "$repo/systems/ps1/sys_ps1.c" card_earlier card_lookup > "$tmp/group.inc"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread -fsanitize=address,undefined -g \
	-I"$repo/include/breadbox" -I"$repo/systems/ps1" -I"$repo/app/services" -I"$tmp" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/ps1_move_setup.c" \
	"$repo/systems/ps1/"{ps1_launch_route,ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv}.c \
	"$tmp/saveid_side.o" \
	"$repo/app/services/"{bb_paths,bb_slot_store,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history}.c \
	-Wl,--wrap=stat,--wrap=mkdir,--wrap=opendir,--wrap=readdir,--wrap=fopen,--wrap=open,--wrap=fread,--wrap=fwrite,--wrap=fgetc,--wrap=fsync,--wrap=fflush,--wrap=fclose,--wrap=renameat2 -lz -o "$tmp/ps1_move_setup"
mkdir -p "$tmp/ps1-upgrade-card"
(cd "$tmp/ps1-upgrade-card" && ../ps1_move_setup upgrade)
(cd "$tmp/ps1-group-card" && ../ps1_move_setup group)
(cd "$tmp/ps1-setup-card" && ../ps1_move_setup)
bash "$repo/tests/sd_paths/card_open_game_id.sh"
python3 "$repo/tests/sd_paths/resync_svc_abi.py"
