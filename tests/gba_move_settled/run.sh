#!/bin/bash
# GBA games played before 0.9.5 and settled by the import move into folders; every doubt keeps them flat.
# Run: bash tests/gba_move_settled/run.sh (a private wrapper that mounts a case-insensitive tmpfs, as the 3DS card is, may run it too).
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
cases=(setup-video moved-ring old-import old-import-restamped old-import-missing old-import-damaged replacement-removed valid receipt-damaged family-file-changed family-file-added fork other-claim no-receipt same-code-other-cartridge no-space content-changed-same-time malformed-entry renamed-rom session-move session-no-memory session-final-failed moved-old-file-changed replacement-own-progress receipt-noncanonical session-late-request session-closing setup-retained-retry replacement-old-battery replacement-controls session-cancel replacement-owner-cut replacement-import-cut replacement-moved replacement-backup-title replacement-backup-sample replacement-id-bad replacement-id-tmp replacement-flat replacement-proof-error replacement-failure replacement-seal replacement-import-save replacement-cached replacement-slot session-committed)
python3 - "$root" "$tmp" <<'PY'
import pathlib,sys,re
s=(pathlib.Path(sys.argv[1])/'systems/gba/gba_cart.c').read_text()
logo=bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',re.search(r'nintendo_logo\[156\] = \{(.*?)\};',s,re.S)[1]))
h=bytearray(192);h[4:160]=logo
(pathlib.Path(sys.argv[2])/'header').write_bytes(h)
PY
build_case() {
cc "$@" -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -DSAVE_WRITER_TEST -Dbb_slot_replace=bbg_replace_file -Wno-misleading-indentation -I"$root/tests/gba_saves" -I"$root/core/deps/libretro-common/include" -g -pthread -DBB_NEW_GAME_FOLDERS=1 \
 -I"$root/app/services" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/overlays/save_slots/"{save_slots,gba_kind,import_metadata_nes}.c "$root/app/save_convert/"*.c \
 "$root/tests/gba_move_settled/check.c" "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" \
 "$root/app/services/bb_slot_store.c" "$root/app/services/bb_slot_launch.c" "$root/app/services/bb_postcard_scan.c" "$root/app/services/bb_progress_owner.c" "$root/app/services/bb_move.c" "$root/app/services/bb_move_seed.c" "$root/app/services/bb_move_tx.c" "$root/app/services/bb_resync_cache.c" "$root/app/services/bb_families.c" "$root/app/services/bb_gen.c" "$root/app/services/bb_gen_file.c" "$root/app/services/bb_gen_io.c" "$root/app/services/bbfs_posix.c" "$root/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,history,bb_profile,bb_controls,config_scope}.c \
 "$root/systems/gba/gba_folder_proof.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" \
 -Wl,--wrap=mkdir,--wrap=malloc,--wrap=free,--wrap=bbp_legacy_saves,--wrap=gba_legacy_foreign_proof,--wrap=bbfs_free_bytes,--wrap=bb_save_final_failed,--wrap=renameat2 -lminizip -lcrypto -lz
}
build_case -fsanitize=address,undefined -o "$tmp/check"
for c in "${cases[@]}"; do
	mkdir "$tmp/$c" "$tmp/$c/card"
	(cd "$tmp/$c/card" && ../../check "$c")
done
# the card requests of one game's plan (stat, open, list, read, write): trunk's answer (no receipt) against the settled proof
build_case -DCOUNT_SITES=1 -Wl,--wrap=fopen,--wrap=stat,--wrap=lstat,--wrap=opendir,--wrap=readdir,--wrap=fread,--wrap=fwrite,--wrap=rename,--wrap=open -o "$tmp/count"
for c in valid no-receipt; do
	mkdir "$tmp/count-$c" "$tmp/count-$c/card"
	(cd "$tmp/count-$c/card" && ../../count "$c" cost | grep PLAN-COST)
done
mkdir "$tmp/count-session" "$tmp/count-session/card"
(cd "$tmp/count-session/card" && ../../count session-move cost | grep SESSION-COST)
echo "gba-move-settled: ${#cases[@]} cases pass"
