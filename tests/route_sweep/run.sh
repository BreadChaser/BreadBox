#!/usr/bin/env bash
# Route-level M1/M2 power-cut sweep over the real production routes on a POSIX temp directory.
# Usage:
#   bash tests/route_sweep/run.sh --quick
#   bash tests/route_sweep/run.sh --full [--scenario S1,S5] [--cut-from N] [--cut-to M] [--keep-going]
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)

# Keep temp trees off /tmp (tmpfs): honor TMPDIR when set to a non-/tmp path, else use cache on home disk.
tmp_base=${TMPDIR:-}
if [[ -z $tmp_base || $tmp_base == /tmp || $tmp_base == /tmp/* ]]; then
	tmp_base="${XDG_CACHE_HOME:-$HOME/.cache}/bb-route-sweep"
	mkdir -p "$tmp_base"
fi
work=$(mktemp -d "$tmp_base/run.XXXXXX")
trap 'rm -rf "$work"' EXIT
export TMPDIR="$work"

opt_flags=(-O2)
pass_args=()
for arg in "$@"; do
	if [[ $arg == --opt ]]; then
		opt_flags=(-O2)
		continue
	fi
	if [[ $arg == --asan ]]; then
		opt_flags=(-O1 -g -fsanitize=address,undefined)
		continue
	fi
	pass_args+=("$arg")
done

wraps=(
	-Wl,--wrap=open,--wrap=fopen,--wrap=mkdir,--wrap=rename,--wrap=renameat2
	-Wl,--wrap=unlink,--wrap=rmdir,--wrap=remove,--wrap=link
	-Wl,--wrap=write,--wrap=fwrite,--wrap=read,--wrap=fread,--wrap=ferror
	-Wl,--wrap=stat,--wrap=lstat,--wrap=opendir,--wrap=readdir,--wrap=closedir
	-Wl,--wrap=fsync,--wrap=close,--wrap=fclose,--wrap=time
)

src=(
	"$repo/tests/route_sweep/main.c"
	"$repo/tests/route_sweep/fs_cut.c"
	"$repo/tests/route_sweep/tree_util.c"
	"$repo/tests/route_sweep/invariants.c"
	"$repo/tests/route_sweep/ioerr_sweep.c"
	"$repo/tests/route_sweep/two_cut_sweep.c"
	"$repo/tests/route_sweep/scenarios_base.c"
	"$repo/tests/route_sweep/scenarios_nes.c"
	"$repo/tests/route_sweep/scenarios_gba.c"
	"$repo/tests/route_sweep/scenarios_damage.c"
	"$repo/tests/route_sweep/scenarios_extra.c"
	"$repo/tests/route_sweep/scenarios_edge.c"
	"$repo/tests/route_sweep/gb_bridge.c"
	"$repo/systems/gb/gb_cart.c"
	"$repo/systems/nes/nes_progress.c"
	"$repo/systems/gba/gba_cart.c"
	"$repo/systems/gba/gba_folder_proof.c"
	"$repo/systems/gba/gba_saveid.c"
	"$repo/systems/gba/gba_legacy.c"
	"$repo/systems/gba/gba_save_scan.c"
	"$repo/app/services/bb_paths.c"
	"$repo/app/services/bb_postcard_scan.c"
	"$repo/app/services/bb_slot_store.c"
	"$repo/app/services/bb_progress_owner.c"
	"$repo/app/services/bb_slot_launch.c"
	"$repo/app/services/bb_slot_record.c"
	"$repo/app/services/bb_move.c"
	"$repo/app/services/bb_move_seed.c"
	"$repo/app/services/bb_move_tx.c"
	"$repo/app/services/bb_resync_cache.c"
	"$repo/app/services/bb_families.c"
	"$repo/app/services/bb_gen.c"
	"$repo/app/services/bb_gen_file.c"
	"$repo/app/services/bb_gen_io.c"
	"$repo/app/services/bbfs_posix.c"
	"$repo/app/ui/safefile.c"
	"$repo/app/ui/history.c"
	"$repo/app/ui/postcard_files.c"
)

mkdir -p "$work/gb_inc/systems/gb" "$work/gb_inc/build/systems/gb"
cat > "$work/gb_inc/build/systems/gb/loadable.h" <<'HDR'
#define BB_GB_LOADABLE_KIB 512u
#define BB_GB_LOADABLE_CLAIM_KIB 512u
#define BB_GB_SESSION_STATE_BYTES 16384u
#define BB_GB_LOADABLE_BYTES 503808u
HDR

cflags=(
	-std=gnu11 "${opt_flags[@]}" -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-format-truncation -pthread
	-ffunction-sections -fdata-sections -DBB_NEW_GAME_FOLDERS=1 -DBB_RETRO_SPEED
	-I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/tests/retro_host/ctr" -I"$repo/tests/common" -I"$repo/platform/3ds"
	-I"$repo/systems/common" -I"$repo/systems/nes" -I"$repo/systems/gba" -I"$repo/systems/gb"
	-I"$repo/core/deps/libretro-common/include" -I"$work/gb_inc/systems/gb" -I"$repo/tests/route_sweep"
)

mkdir -p "$work/obj"
jobs=$(( $(nproc 2>/dev/null || echo 2) / 2 ))
(( jobs < 1 )) && jobs=1
objs=()
pids=()
i=0
for f in "${src[@]}"; do
	o="$work/obj/$i.o"
	objs+=("$o")
	cc "${cflags[@]}" -c "$f" -o "$o" &
	pids+=("$!")
	i=$((i + 1))
	if (( ${#pids[@]} >= jobs )); then
		wait "${pids[0]}"
		pids=("${pids[@]:1}")
	fi
done
for p in "${pids[@]}"; do
	wait "$p"
done

cc "${opt_flags[@]}" -pthread "${objs[@]}" "${wraps[@]}" -Wl,--gc-sections -lminizip -lz -o "$work/route_sweep"

ASAN_OPTIONS=detect_leaks=0 "$work/route_sweep" --slots-check
ASAN_OPTIONS=detect_leaks=0 "$work/route_sweep" "${pass_args[@]}"
