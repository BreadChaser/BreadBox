#!/usr/bin/env bash
# One classification of an owner's state: the low-level readers (app/services/bb_owner_readers.h) are referenced
# only by the owner-state module (bb_progress_owner.o). Every other object asks it. Checked on the linked symbols of
# the host objects (nm), never by reading sources.
#
#   check.sh                      host objects of the folder-build sources that compile on the host (host-tests)
#   check.sh --objects DIR [NM]   every object of a real folder build (make EXTRA_DEFS=-DBB_NEW_GAME_FOLDERS=1:
#                                 build/3ds/build-breadbox), read with NM (default arm-none-eabi-nm, else nm)
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=${TMPDIR:-/tmp}/owner-state.$$
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT
objdir=""
nm_tool=nm
if [[ ${1:-} == --objects ]]; then
	objdir=${2:?an object folder}
	nm_tool=${3:-$(command -v arm-none-eabi-nm || command -v "${DEVKITARM:-/opt/devkitpro/devkitARM}/bin/arm-none-eabi-nm" || echo nm)}
fi
restricted='bbg_peek bbg_committed_next bbg_recover_find bbg_tx_name bbg_vacant_state bbm_pending_files bbm_legacy_deferred bbm_receipt_state bbp_find_game_folder bbm_count_receipt bbm_receipt_first_move_only postcard_has_pending_toss postcard_recover_toss_folder'
allowed='bb_progress_owner.o'
srcs=("$repo/app/services/"{bb_paths,bb_slot_store,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c
	"$repo/app/ui/"{safefile,postcard_files}.c
	"$repo/systems/gba/"{gba_saveid,gba_folder_proof,gba_legacy,gba_save_scan,gba_cart}.c
	"$repo/systems/nes/nes_progress.c")
if [[ -z $objdir ]]; then
	for f in "${srcs[@]}"; do
		cc -std=gnu11 -c -w -DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/app/services" \
			-I"$repo/platform/3ds" -I"$repo/systems/gba" -I"$repo/systems/nes" -I"$repo/core/deps/libretro-common/include" \
			"$f" -o "$tmp/$(basename "${f%.c}").o"
	done
	objdir=$tmp
else
	# a real folder build: bb_progress_owner.o must be among its objects, or this is not one
	[[ -f $objdir/bb_progress_owner.o ]] || { echo "owner-state: $objdir has no bb_progress_owner.o (not a folder build)"; exit 1; }
fi
bad=0
count=0
for o in "$objdir"/*.o; do
	name=$(basename "$o")
	count=$((count + 1))
	[[ " $allowed " == *" $name "* ]] && continue
	undef=$("$nm_tool" -u "$o" | awk '{print $NF}')
	for sym in $restricted; do
		if grep -qx "$sym" <<<"$undef"; then
			echo "owner-state: $name refers to $sym (ask the owner-state module instead)"; bad=1
		fi
	done
done
[[ $bad == 0 ]] || exit 1
echo "owner-state: $(echo $restricted | wc -w) low-level readers referenced only by $allowed across $count objects PASS"
