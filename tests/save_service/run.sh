#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
# Compile the actual PlayStation timer, quit, safety and Start over paths
# alongside the shared cartridge service. Core serialization is deterministic.
python3 - "$out" <<'PY'
from pathlib import Path
import sys
s=Path("systems/ps1/emu.c").read_text()
parts=[("static void sta_retire(const char *bak, void *ctx);","static int state_slot;"),
       ("typedef struct { char path[PATH_LEN], prefix[PATH_LEN], group[PATH_LEN];","#define NO_SLOT"),
       ("PSX3D_COLD_FN(sta_retire)","// ---------------------------------------------------------------- Undo"),
       ("PSX3D_COLD_FN(continue_declined)","\n}\n")]
out=[]
for i,(a,b) in enumerate(parts):
    start=s.index(a)
    if i==2: end=s.index("\n}",s.index("PSX3D_COLD_FN(safety_copy)",start))+2
    else: end=s.index(b,start)+(2 if i==3 else 0)
    out.append(s[start:end])
loader=Path("systems/ps1/savestates.c").read_text()
hook=loader.index(" if (!expected && slot < 0 && !ps1_restore_ready",loader.index("bool states_load_expected("))
out.append('#include "restore_selection.h"\n'+"static bool before_load(const char *path,int slot,const void *expected) {\n unsigned skip=0;\n"+
           loader[hook:loader.index("#endif",hook)]+" return true;\n}")
Path(sys.argv[1],"point_ps1.inc").write_text("\n".join(out))
PY
profile=()
[[ ${BB_HOST_PROFILE:-folders_on} == loose ]] || profile=(-DBB_NEW_GAME_FOLDERS=1)
cc "${profile[@]}" -std=gnu11 -g -fsanitize=address,undefined -Itests/app/host -Iinclude/breadbox -Iapp/ui -Iplatform/3ds \
 -Icore/deps/libretro-common/include -include tests/app/save/host.h -c systems/ps1/cards.c -o "$out/cards.o"
cc "${profile[@]}" '-DBBP_ROOT="."' -DBB_BACKUP_RESTORE_TEST -Itests/app/host -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-format-truncation \
 -Wl,--wrap=fopen,--wrap=fwrite,--wrap=fclose,--wrap=rename,--wrap=remove,--wrap=mkdir \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -I"$out" \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves -Isystems/ps1 tests/save_service/point_parity.c "$out/cards.o" \
 app/services/bb_postcard_scan.c app/ui/backup_restore.c overlays/restore/restore.c systems/ps1/ps1_backup_restore.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/point-parity"
mkdir "$out/parity"
"$out/point-parity" "$out/parity"
for fault in normal fault; do
extra=(); [[ $fault != fault ]] || extra=(-DSAFEFILE_TEST -Wno-unused-function)
cc "${extra[@]}" -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -DSLOT_SCAN_TEST -Wl,--wrap=readdir,--wrap=stat \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/check.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/check"
mkdir "$out/$fault"
"$out/check" "$out/$fault"
done
# Reference implementation built with private symbols.
# Keep the released decision available to source archives and shallow clones.
release=tests/gba_state_bios/release-095
cc -std=gnu11 -g -fsanitize=address,undefined -Iinclude/breadbox '-DGBA_CORE(n)=n' \
 -Dgba_state_bios_stamp=release_stamp -Dgba_state_bios_check=release_check \
 -Dgba_state_bios_switch=release_switch -Dgba_state_bios_session=release_session \
 -Dgba_state_bios_folder=release_folder -Dgba_state_bios_continue_text=release_continue_text \
 -Dgba_state_bios_brief=release_brief -c "$release/gba_state_bios.c" -o "$out/gba-bios-release.o"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=fopen,--wrap=malloc '-DGBA_CORE(n)=n' \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves -Isystems/gba tests/gba_state_bios/service.c \
 "$out/gba-bios-release.o" systems/gba/gba_state_bios.c app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c \
 app/services/bb_paths.c app/ui/postcard_files.c \
 app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/gba-bios"
mkdir "$out/gba-bios-sd"
"$out/gba-bios" "$out/gba-bios-sd"
# Start over retains all Continue copies even when their combined size exceeds the history budget.
retro_headers=(-Itests/retro_host/ctr -Isystems/common -Iinclude/breadbox -Icore/deps/libretro-common/include)
for module in retro_ctr retro_host; do
 cc -std=gnu11 -ffunction-sections -fdata-sections "${retro_headers[@]}" \
  -c "systems/common/$module.c" -o "$out/$module.o"
done
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DHIST_BUDGET=3 -fsanitize=address,undefined -pthread -Wl,--wrap=rename,--wrap=stat,--gc-sections \
 -Iapp/ui -Iplatform/3ds -Itests/gba_saves "${retro_headers[@]}" tests/save_service/continue_archive.c "$out/retro_ctr.o" "$out/retro_host.o" \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/continue-archive"
mkdir "$out/continue-archive-sd"
"$out/continue-archive" "$out/continue-archive-sd"
# The real platform save controller, later thread, play log and safe files.
# (and a first Play's folder steps: the game-folder build's file layer)
cc -std=gnu11 -g -Wall -Wextra -Werror -DBB_NEW_GAME_FOLDERS=1 -fsanitize=address,undefined -Iinclude/breadbox -Iapp/ui -Iplatform/3ds \
 -c app/services/bbfs_posix.c -o "$out/bbfs_posix.o"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -DSAVE_WRITER_TEST -DBB_SAVE_CLOSE_TEST \
 -fsanitize=address,undefined -pthread -Wl,--wrap=safe_begin,--wrap=realloc,--wrap=fopen,--wrap=rename,--wrap=fwrite,--wrap=fread,--wrap=readdir,--wrap=playlog_flush_now,--wrap=pthread_create \
 -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/gba_saves -Icore/deps/libretro-common/include \
 -include tests/gba_saves/host.h -include tests/save_service/platform_sdk.h tests/save_service/exit_playlog.c platform/3ds/bb_platform_saves.c platform/3ds/bb_settings_exit.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c app/ui/playlog.c tests/common/bottom_dim_stub.c app/ui/postcard_fill.c "$out/bbfs_posix.o" -lz -o "$out/exit"
mkdir "$out/exit-sd"
"$out/exit" "$out/exit-sd"
"$out/exit" "$out/exit-sd" dialog
"$out/exit" "$out/exit-sd" suspend
timeout 20s "$out/exit" "$out/exit-sd" slow
timeout 20s "$out/exit" "$out/exit-sd" stalled
timeout 30s "$out/exit" "$out/exit-sd" direct-close
timeout 20s "$out/exit" "$out/exit-sd" progress
timeout 20s "$out/exit" "$out/exit-sd" folder-progress
timeout 20s "$out/exit" "$out/exit-sd" exit-suspend
timeout 20s "$out/exit" "$out/exit-sd" exit-dialog-close
timeout 20s "$out/exit" "$out/exit-sd" full-queue-close
timeout 20s "$out/exit" "$out/exit-sd" ps1-close

cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=fread,--wrap=fwrite,--wrap=remove,--wrap=readdir \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/transfer_progress.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/transfer-progress"
mkdir "$out/transfer-progress-sd"
"$out/transfer-progress" "$out/transfer-progress-sd"

# A state over a newer save pins the live save in Backups first (postcard, Continue, rewind)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/battery_pin.c app/ui/battery_pin.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/battery-pin"
mkdir "$out/battery-pin-sd"
"$out/battery-pin" "$out/battery-pin-sd"
# The same cases plus the real rewind engine (worker thread), save service, writer and pin hooks in one process
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -pthread -c \
 -Itests/save_service -Itests/app/host -Itests/retro_host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Icore/deps/libretro-common/include \
 tests/save_service/rewind_engine.c -o "$out/rewind-engine.o"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-unused-function \
 -DSAVE_WRITER_TEST -DWRAP_SAFE_WRITE -Wl,--wrap=safe_write,--wrap=history_add_quiet -fsanitize=address,undefined -pthread \
 -Itests/save_service -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Itests/gba_saves tests/save_service/battery_pin_flow.c "$out/rewind-engine.o" app/ui/battery_pin.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -lm -o "$out/battery-pin-flow"
# The comparison image of a state's battery is read and written by battery_pin.c alone: of the save service's objects only
# bb_save.o and battery_pin.o mention its accessors, and battery_pin.o is their only strong definition.
mkdir "$out/pin-objs"
for src in app/ui/battery_pin.c app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c \
 app/ui/postcard_files.c app/services/bb_paths.c; do
 cc -std=gnu11 -c -DSAVE_WRITER_TEST -pthread -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Itests/gba_saves "$src" \
  -o "$out/pin-objs/$(basename "${src%.c}").o"
done
for sym in battery_pin_image_copy battery_pin_image_adopt battery_pin_state_file; do
 users=$(cd "$out/pin-objs" && nm -A *.o | awk -v s="$sym" '$NF==s {split($1,a,":"); print a[1]}' | sort -u | tr '\n' ' ')
 strong=$(cd "$out/pin-objs" && nm -A --defined-only *.o | awk -v s="$sym" '$(NF-1)=="T" && $NF==s {split($1,a,":"); print a[1]}' | tr '\n' ' ')
 if [ "$users" != "battery_pin.o bb_save.o " ] || [ "$strong" != "battery_pin.o " ]; then
  echo "FAIL: the state image accessor $sym is mentioned by [$users] and defined by [$strong]" >&2
  exit 1
 fi
done
mkdir "$out/battery-pin-flow-sd"
timeout 120 "$out/battery-pin-flow" "$out/battery-pin-flow-sd"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/ownership.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/ownership"
for mode in sync partial continue uncaptured end-continue quit-order quit-rtc; do
 mkdir "$out/$mode"
 "$out/ownership" "$out/$mode" "$mode"
done
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DSAFEFILE_TEST -fsanitize=address,undefined -pthread \
 -Wl,--wrap=fopen,--wrap=malloc,--wrap=calloc \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/faults.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/faults"
mkdir "$out/faults-sd"
"$out/faults" "$out/faults-sd"
# The pause and shelf startup use the real save service and history.
python3 tests/look_equivalence/extract.py app/ui/bb_card_postcards.c bb_card_postcards_reading bb_card_postcards_start > "$out/card-start.inc"
sed -i '1i static bool reading_initial;' "$out/card-start.inc"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DBB_CARD_POSTCARD_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=fwrite \
 -I"$out" -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/continue.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/continue-point"
mkdir "$out/continue-point-sd"
"$out/continue-point" "$out/continue-point-sd"
# A picture that cannot be taken: state kept, older picture kept, one notice
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DBB_PICTURE_LOSS_KEEP -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/picture.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/picture"
mkdir "$out/picture-sd"
"$out/picture" "$out/picture-sd"
cc -std=gnu11 -Wall -Wextra -Werror -Iapp/ui -Iinclude/breadbox tests/save_service/pause_warning.c -o "$out/pause-warning"
"$out/pause-warning"
# The pause's battery flush drawn through: a busy writer, failure, HOME and closing (bb_save_pause_flush_*)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=fopen \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/pause_flush.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/pause-flush"
mkdir "$out/pause-flush-sd"
timeout 60s "$out/pause-flush" "$out/pause-flush-sd"
# The one writer of Continue points (allocation failure, overlap, late failure, Start over errors)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DSAVE_LINEAR_TEST -DSAVE_JOIN_PROBE -fsanitize=address,undefined -pthread -Wl,--wrap=malloc,--wrap=calloc,--wrap=fopen,--wrap=stat,--wrap=rename \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/continue_writer.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/continue-writer"
mkdir "$out/continue-writer-sd"
"$out/continue-writer" "$out/continue-writer-sd"
# A heap too fragmented for one state: postcard save/load and Continue load fall back to linear memory
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DSAVE_LINEAR_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=malloc,--wrap=fseek \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/state_memory.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/state-memory"
mkdir "$out/state-memory-sd"
"$out/state-memory" "$out/state-memory-sd"
# The final files' metadata lock sleeps when busy (one core, strict priorities: Old 3DS)
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread -Wl,--wrap=nanosleep \
 -Iapp/ui -Iinclude/breadbox tests/save_service/final_lock.c app/ui/bb_final.c -o "$out/final-lock"
"$out/final-lock"
python3 tests/save_service/continue_question.py
# A damaged battery/clock with no good copy: ask, put a backup back or start empty, keep .bad
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/gba_saves tests/save_service/damaged.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/damaged"
mkdir "$out/damaged-sd"
"$out/damaged" "$out/damaged-sd"
# ... with a power cut at every step of Restore and a full SD card
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -DSAFEFILE_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/gba_saves tests/save_service/damaged.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/damaged-cuts"
mkdir "$out/damaged-cuts-sd"
"$out/damaged-cuts" "$out/damaged-cuts-sd"
# merge/v1-fixes: the damage question and the Continue question in one start (Back/Restore, sleep/Close, pause, Start over)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/combined.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/combined"
mkdir "$out/combined-sd"
"$out/combined" "$out/combined-sd"
# "Use it" for a smaller save, the process killed at every file step, four real sizes
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Wl,--wrap=fopen,--wrap=fwrite,--wrap=fclose,--wrap=rename,--wrap=remove \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/gba_saves tests/save_service/foreign_cuts.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/foreign-cuts"
mkdir "$out/foreign-cuts-sd"
"$out/foreign-cuts" "$out/foreign-cuts-sd"
# SD read errors on the battery/backup/sole tmp/clock are never "no save"
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=stat,--wrap=fopen,--wrap=fread,--wrap=fclose,--wrap=rename \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/read_errors.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/read-errors"
mkdir "$out/read-errors-sd"
"$out/read-errors" "$out/read-errors-sd"
# A cancelled queued read is still popped by the later thread: its record must outlive the pop (the page turn's back art)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/later_lifetime.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/later-lifetime"
"$out/later-lifetime" kept
if "$out/later-lifetime" freed >/dev/null 2>&1; then echo "later_lifetime: a freed record must be caught by AddressSanitizer" >&2; exit 1; fi
# After a game the hands go ahead of the bookkeeping writes (picture, play log, board), never ahead of a save
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/later_first.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/later-first"
(cd "$out" && ./later-first)
# PlayStation quit with a pending save and no shared battery end job.
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -DBB_NEW_GAME_FOLDERS=1 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iapp/services -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/session_drain.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/bb_final.c app/services/bb_progress_owner.c app/services/bb_move_seed.c app/services/bb_paths.c app/ui/safefile.c app/ui/history.c app/ui/save_writer.c app/ui/battery_seal.c app/ui/postcard_files.c -lz -o "$out/session-drain"
(cd "$out" && ./session-drain)
# A first Play's folder job on the save worker: waited tasks, the session beginning behind it, the end waiting for it
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -DBB_NEW_GAME_FOLDERS=1 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iapp/services -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/first_folder_queue.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/bb_final.c app/services/bb_progress_owner.c app/services/bb_move_seed.c app/services/bb_paths.c app/ui/safefile.c app/ui/history.c app/ui/save_writer.c app/ui/battery_seal.c app/ui/postcard_files.c -lz -o "$out/first-folder-queue"
(cd "$out" && ./first-folder-queue)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/first_folder_quit.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/first-folder-quit"
mkdir "$out/first-folder-quit-sd"
"$out/first-folder-quit" "$out/first-folder-quit-sd"
# Home's Continue boundary on the real queue: PlayStation auto-save and retry count like every other write
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/continue_epoch.c \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/safefile.c app/ui/history.c -lz -o "$out/continue-epoch"
(cd "$out" && ./continue-epoch)
# Shared start/postcard cuts B+C: keep_live postcard archive without preflight/double stats, absent scope without double stat
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DSAVE_WRITER_TEST -fsanitize=address,undefined -pthread -Wl,--wrap=stat,--wrap=fopen \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/gba_saves tests/save_service/gba_start_fast.c \
 app/services/bb_paths.c app/ui/postcard_files.c app/ui/safefile.c app/ui/history.c app/ui/config_scope.c -lz -o "$out/gba-start-fast"
mkdir "$out/gba-start-fast-sd"
"$out/gba-start-fast" "$out/gba-start-fast-sd"
