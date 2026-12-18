#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/tests/gba_identity/check.c" "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" -Wl,--wrap=fstat,--wrap=fread,--wrap=fwrite,--wrap=fseek,--wrap=fclose,--wrap=time,--wrap=fopen,--wrap=open,--wrap=stat,--wrap=mkdir,--wrap=remove,--wrap=rename -lminizip -lcrypto -lz -o "$tmp/check"
python3 - "$root" "$tmp" <<'PY'
import pathlib,sys,re
s=(pathlib.Path(sys.argv[1])/'systems/gba/gba_cart.c').read_text()
logo=bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',re.search(r'nintendo_logo\[156\] = \{(.*?)\};',s,re.S)[1]))
h=bytearray(192);h[4:160]=logo
(pathlib.Path(sys.argv[2])/'header').write_bytes(h)
PY
(cd "$tmp" && ./check)
# Use the console dispatch in the real menu checker, with the host cartridge and file I/O.
sed '/^BB_MENU_CODE int gba_cart_menu_check(/,/^}/{
 /^BB_MENU_CODE int gba_cart_menu_check(/i\
#include "safefile.h"\n#define __3DS__ 1
 /^}/a\
#undef __3DS__
}' "$root/systems/gba/gba_cart.c" > "$tmp/gba_cart_worker.c"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -pthread \
 -DBB_NEW_GAME_FOLDERS=1 \
 -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/tests/gba_identity/check.c" "$tmp/gba_cart_worker.c" "$root/app/services/bb_paths.c" \
 "$root/app/services/bb_postcard_scan.c" "$root/app/services/bb_slot_store.c" "$root/app/services/bb_progress_owner.c" "$root/app/services/bb_move.c" "$root/app/services/bb_move_seed.c" "$root/app/services/bb_move_tx.c" "$root/app/services/bb_resync_cache.c" "$root/app/services/bb_families.c" "$root/app/services/bb_gen.c" "$root/app/services/bb_gen_file.c" "$root/app/services/bb_gen_io.c" "$root/app/services/bbfs_posix.c" "$root/tests/sd_paths/history_stub.c" \
 "$root/systems/gba/gba_folder_proof.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" \
 -Wl,--wrap=fstat,--wrap=fread,--wrap=fwrite,--wrap=fseek,--wrap=fclose,--wrap=time,--wrap=fopen,--wrap=open,--wrap=stat,--wrap=mkdir,--wrap=remove,--wrap=rename,--wrap=renameat2,--wrap=bbfs_free_bytes -lminizip -lcrypto -lz -o "$tmp/check-folders"
for test in flat-retry flat-alias; do
 mkdir "$tmp/$test"
 cp "$tmp/header" "$tmp/$test/"
 (cd "$tmp/$test" && ../check-folders "--$test")
done
mkdir "$tmp/experimental"
cp "$tmp/header" "$tmp/experimental/"
(cd "$tmp/experimental" && ../check-folders --new-folders)
mkdir "$tmp/plan380"
cp "$tmp/header" "$tmp/plan380/"
(cd "$tmp/plan380" && ../check-folders --plan-380)
mkdir "$tmp/revf4"
cp "$tmp/header" "$tmp/revf4/"
(cd "$tmp/revf4" && ../check-folders --revision-f4)
mkdir "$tmp/keeptree"
cp "$tmp/header" "$tmp/keeptree/"
(cd "$tmp/keeptree" && ../check-folders --keep-tree)
mkdir "$tmp/pathrec"
cp "$tmp/header" "$tmp/pathrec/"
(cd "$tmp/pathrec" && ../check-folders --path-records)
mkdir "$tmp/cased"
cp "$tmp/header" "$tmp/cased/"
(cd "$tmp/cased" && ../check-folders --case-d)
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -pthread \
 -DBB_NEW_GAME_FOLDERS=1 \
 -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/tests/gba_identity/move_bench.c" "$root/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" \
 "$root/app/services/bb_postcard_scan.c" "$root/app/services/bb_slot_store.c" "$root/app/services/bb_progress_owner.c" "$root/app/services/bb_move.c" "$root/app/services/bb_move_seed.c" "$root/app/services/bb_move_tx.c" "$root/app/services/bb_resync_cache.c" "$root/app/services/bb_families.c" "$root/app/services/bb_gen.c" "$root/app/services/bb_gen_file.c" "$root/app/services/bb_gen_io.c" "$root/app/services/bbfs_posix.c" "$root/tests/sd_paths/history_stub.c" \
 "$root/systems/gba/gba_folder_proof.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" \
 -Wl,--wrap=open,--wrap=open64,--wrap=fopen,--wrap=read,--wrap=fread,--wrap=stat,--wrap=opendir -lminizip -lcrypto -lz -o "$tmp/move-bench"
mkdir "$tmp/movebench"
cp "$tmp/header" "$tmp/movebench/"
(cd "$tmp/movebench" && ../move-bench)
sh "$root/tests/gba_identity/move_sites.sh"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -pthread \
 -DBB_NEW_GAME_FOLDERS=1 \
 -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
 "$root/tests/gba_identity/names.c" "$root/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" \
 "$root/app/services/bb_postcard_scan.c" "$root/app/services/bb_slot_store.c" "$root/app/services/bb_progress_owner.c" "$root/app/services/bb_move.c" "$root/app/services/bb_move_seed.c" "$root/app/services/bb_move_tx.c" "$root/app/services/bb_resync_cache.c" "$root/app/services/bb_families.c" "$root/app/services/bb_gen.c" "$root/app/services/bb_gen_file.c" "$root/app/services/bb_gen_io.c" "$root/app/services/bbfs_posix.c" "$root/tests/sd_paths/history_stub.c" \
 "$root/systems/gba/gba_folder_proof.c" "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/app/ui/safefile.c" \
 -lminizip -lcrypto -lz -o "$tmp/names"
mkdir "$tmp/names-card"
cp "$tmp/header" "$tmp/names-card/"
(cd "$tmp/names-card" && ../names)
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$root/core/deps/libretro-common/include" -I"$root/include/breadbox" -I"$root/systems/gba" \
 -include "$root/tests/gba_identity/launch_host.h" -I"$root/tests/app/host" \
 "$root/tests/gba_identity/cart_vfs.c" "$root/systems/gba/gba_cart.c" "$root/app/services/bb_paths.c" "$root/systems/gba/gba_cart_vfs.c" "$root/systems/gba/gba_cart_launch.c" -Wl,--wrap=fopen,--wrap=fclose,--wrap=fread,--wrap=fseek,--wrap=read,--wrap=malloc,--wrap=fstat,--wrap=time,--wrap=fwrite,--wrap=rename,--wrap=remove,--wrap=mkdir,--wrap=open,--wrap=stat -lcrypto -lminizip -lz -o "$tmp/cart-vfs"
# Start with an empty card cache. Earlier tests leave timestamped ZIP extracts.
(cd "$tmp" && mv sdmc:/3ds/BreadBox/Cache previous-cache && ./cart-vfs)

python3 "$root/tests/gba_identity/adapter-cache.py"
python3 "$root/tests/gba_identity/home_continue.py"
