#!/usr/bin/env bash
# A first Play's save folder is made behind the loading card on NES and Game Boy, as on GBA (first_start.c).
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp_base=${TMPDIR:-}
if [[ -z $tmp_base || $tmp_base == /tmp || $tmp_base == /tmp/* ]]; then
	tmp_base="${XDG_CACHE_HOME:-$HOME/.cache}/bb-first-start"
	mkdir -p "$tmp_base"
fi
work=$(mktemp -d "$tmp_base/run.XXXXXX")
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/gb_inc/systems/gb" "$work/gb_inc/build/systems/gb"
cat > "$work/gb_inc/build/systems/gb/loadable.h" <<'HDR'
#define BB_GB_LOADABLE_KIB 512u
#define BB_GB_LOADABLE_CLAIM_KIB 512u
#define BB_GB_SESSION_STATE_BYTES 16384u
#define BB_GB_LOADABLE_BYTES 503808u
HDR

src=(
	tests/first_start/first_start.c tests/route_sweep/gb_bridge.c tests/route_sweep/tree_util.c app/services/bb_first_folder.c systems/gba/gba_save_scan.c
	systems/gb/gb_cart.c systems/nes/nes_progress.c
	app/services/bb_paths.c app/services/bb_postcard_scan.c app/services/bb_slot_store.c app/services/bb_progress_owner.c
	app/services/bb_slot_launch.c app/services/bb_slot_record.c app/services/bb_move.c app/services/bb_move_seed.c
	app/services/bb_move_tx.c app/services/bb_resync_cache.c app/services/bb_families.c app/services/bb_gen.c
	app/services/bb_gen_file.c app/services/bb_gen_io.c app/services/bbfs_posix.c
	app/ui/safefile.c app/ui/history.c app/ui/postcard_files.c
)
cflags=(
	-std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-format-truncation -pthread
	-ffunction-sections -fdata-sections -DBB_NEW_GAME_FOLDERS=1 -DBB_RETRO_SPEED -DBB_LAUNCH_PUBLISH_TEST -DBB_CART_ZIP_TEST
	-I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/tests/retro_host/ctr" -I"$repo/tests/common" -I"$repo/platform/3ds"
	-I"$repo/systems/common" -I"$repo/systems/nes" -I"$repo/systems/gba" -I"$repo/systems/gb"
	-I"$repo/core/deps/libretro-common/include" -I"$work/gb_inc/systems/gb" -I"$work/gb_inc" -I"$repo/tests/route_sweep"
)
wraps=-Wl,--wrap=mkdir,--wrap=rename,--wrap=renameat2,--wrap=open,--wrap=fopen,--wrap=stat,--wrap=opendir
# Twice: plain, and under ThreadSanitizer (the menu thread, the worker and a saving thread share the folder's record).
for san in "" "-fsanitize=thread -Wno-error=tsan -Wno-tsan"; do
	objs=()
	for f in "${src[@]}"; do
		o="$work/$(tr / _ <<<"$f")${san:+.tsan}.o"
		cc "${cflags[@]}" $san -c "$repo/$f" -o "$o"
		objs+=("$o")
	done
	cc -pthread $san "${objs[@]}" "$wraps" -Wl,--gc-sections -lminizip -lz -o "$work/first_start${san:+-tsan}"
	(cd "$work" && TSAN_OPTIONS=halt_on_error=1 ./first_start${san:+-tsan})
done
