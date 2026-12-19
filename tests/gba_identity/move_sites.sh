#!/bin/sh
# Card requests of Setup's save move on a 0.9.5 upgrade-shaped card, per call site (tests/gba_identity/move_sites.c).
# MOVE_SITES_BUDGET=N fails above N calls; MOVE_SITES_PATHS=1 prints every folder listed.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 - "$root" "$tmp" <<'PY'
import pathlib,sys,re
s=(pathlib.Path(sys.argv[1])/'systems/gba/gba_cart.c').read_text()
logo=bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',re.search(r'nintendo_logo\[156\] = \{(.*?)\};',s,re.S)[1]))
h=bytearray(192);h[4:160]=logo
(pathlib.Path(sys.argv[2])/'header').write_bytes(h)
PY
cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -O1 -g -fno-omit-frame-pointer -pthread \
 -DBB_NEW_GAME_FOLDERS=1 \
 -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/tests/gba_identity/move_sites.c" "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" \
 "$root/app/services/bb_postcard_scan.c" "$root/app/services/bb_slot_store.c" "$root/app/services/bb_progress_owner.c" "$root/app/services/bb_move.c" "$root/app/services/bb_move_seed.c" "$root/app/services/bb_move_tx.c" "$root/app/services/bb_resync_cache.c" "$root/app/services/bb_families.c" "$root/app/services/bb_gen.c" "$root/app/services/bb_gen_file.c" "$root/app/services/bb_gen_io.c" "$root/app/services/bbfs_posix.c" "$root/tests/sd_paths/history_stub.c" \
 "$root/systems/gba/gba_folder_proof.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" \
 -Wl,--wrap=open,--wrap=fopen,--wrap=stat,--wrap=lstat,--wrap=opendir,--wrap=readdir,--wrap=read,--wrap=fread,--wrap=write,--wrap=fwrite \
 -Wl,--wrap=close,--wrap=fclose,--wrap=rename,--wrap=renameat2,--wrap=mkdir,--wrap=unlink,--wrap=remove,--wrap=rmdir,--wrap=fsync,--wrap=closedir \
 -lminizip -lcrypto -lz -o "$tmp/move-sites"
(cd "$tmp" && ./move-sites)
