#!/usr/bin/env bash
# A disc whose program lies in a folder: its serial, and the saves a player already has (check.c), in both layouts of
# the save folders. The same program must fail with the app's correction left out (the disc), with the corrected serial
# let through to the owner of the saves (the saves), and with the last disc's old ID kept when the next one's program
# lies in no folder (the next disc).
set -euo pipefail
ulimit -c 0
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/ps1-disc-serial.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cd "$repo"
echo '#define REV "test"' > "$tmp/revision.h"
flags=(-std=gnu11 -g -O0 -fsanitize=address,undefined -ffunction-sections -fdata-sections -pthread -D_GNU_SOURCE
	-DPSX3D_PS1_OVERCLOCK_PRESETS -DDRC_DISABLE -Icore/deps/libretro-common/include -Itests/app/host -Iapp/ui
	-Iinclude/breadbox -Iplatform/3ds -Isystems/ps1 -Itests/sd_paths -I"$tmp" -Icore/libpcsxcore -Icore/include)
strict=(-Wall -Wextra -Werror -Wno-sign-compare)
services=(app/services/{bb_paths,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c)
folder_code=(systems/ps1/{ps1_launch_route,ps1_folder_calls,ps1_progress_paths,ps1_move,ps1_move_inv}.c app/ui/{safefile,history,postcard_files}.c)

# the broken variants
owner='saveid_disc_id\[0\] ? saveid_disc_id : core_serial'
grep -q "$owner" systems/ps1/saveid.c
sed "s/$owner/core_serial/" systems/ps1/saveid.c > "$tmp/saveid_through.c"
sed "s#../../systems/ps1/saveid.c#$tmp/saveid_through.c#" tests/sd_paths/ps1_saveid_side.c > "$tmp/side_through.c"
forget='saveid_disc_id\[0\] = card_disc_id\[0\] = 0;'
grep -q "$forget" systems/ps1/ps1_disc_serial.c
sed "s/$forget/if (strchr(message, 92)) &/" systems/ps1/ps1_disc_serial.c > "$tmp/kept.c"
printf '%s\n' '#include <string.h>' 'int ps1_core_line(const char *m, const char *w, size_t n);' 'int ps1_core_line(const char *m, const char *w, size_t n) { return strncmp(m, w, n); }' > "$tmp/none.c"

jobs=()
finish() { local j; for j in "${jobs[@]}"; do wait "$j"; done; jobs=(); }
compile() {   # compile LAYOUT NAME SOURCE [FLAGS]: each source once per layout, six at a time
	local layout=$1 name=$2 source=$3; shift 3
	cc "${flags[@]}" -DBB_NEW_GAME_FOLDERS="${layout/core/0}" "$@" -c "$source" -o "$tmp/$layout/$name.o" &
	jobs+=($!)
	[ ${#jobs[@]} -lt 6 ] || finish
}
for layout in 0 1; do
	mkdir -p "$tmp/$layout/all"
	compile $layout serial systems/ps1/ps1_disc_serial.c "${strict[@]}"
	compile $layout serial-none "$tmp/none.c" "${strict[@]}"
	compile $layout serial-kept "$tmp/kept.c" "${strict[@]}"
	compile $layout saveid tests/sd_paths/ps1_saveid_side.c -w
	compile $layout saveid-through "$tmp/side_through.c" -w
	compile $layout all/check tests/ps1_disc_serial/check.c "${strict[@]}"
	compile $layout all/presets systems/ps1/presets.c "${strict[@]}"
	if [ $layout = 0 ]; then rest=(app/services/bb_paths.c app/ui/safefile.c); else rest=("${services[@]}" "${folder_code[@]}"); fi
	for source in "${rest[@]}"; do compile $layout "all/x-$(basename "$source" .c)" "$source" -w; done
done
mkdir "$tmp/core"   # the core does not know the layouts
for source in tests/ps1_disc_serial/rest.c core/libpcsxcore/misc.c core/libpcsxcore/database.c; do
	compile core "$(basename "$source" .c)" "$source" -w
done
finish
program() {   # program OUT LAYOUT SERIAL SAVEID
	cc "${flags[@]}" "$tmp"/core/*.o "$tmp/$2"/all/*.o "$tmp/$2/$3.o" "$tmp/$2/$4.o" -Wl,--gc-sections,--wrap=Apply_Hacks_Cdrom -lz -o "$tmp/$1"
}
run() { mkdir -p "$tmp/$1.card"; "$tmp/$1" "$repo/assets/romfs/presets" "$tmp/$1.card" > "$tmp/$1.txt" 2>&1; }
passes() { program "$1" "$2" serial saveid; run "$1" || { cat "$tmp/$1.txt"; exit 1; }; }
fails() {   # fails OUT LAYOUT SERIAL SAVEID TEXT
	program "$1" "$2" "$3" "$4"
	if run "$1"; then echo "ps1-disc-serial: $1 passes and must not"; exit 1; fi
	grep -q "$5" "$tmp/$1.txt" || { cat "$tmp/$1.txt"; exit 1; }
}
passes loose 0 & jobs+=($!)
passes folders 1 & jobs+=($!)
fails without 1 serial-none saveid 'ID TEKKEN3SL (the core.s rules saw TEKKEN3SL)' & jobs+=($!)
fails kept 0 serial-kept saveid "^SLUS_004.02;1: ID SLUS00402 .*saves by 'GAMESLUS0'" & jobs+=($!)
fails through0 0 serial saveid-through 'saves: two games, both in a folder, one size' & jobs+=($!)
fails through1 1 serial saveid-through 'saves: two games, both in a folder, one size' & jobs+=($!)
finish
cat "$tmp/loose.txt" "$tmp/folders.txt"
