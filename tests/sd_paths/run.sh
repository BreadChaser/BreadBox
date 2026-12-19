#!/usr/bin/env bash
# Compare with the original trunk recording after applying the cache, log and developer moves.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=${TMPDIR:-/tmp}/sd-paths.$$
mkdir -p "$tmp"
cc -std=gnu11 -Wall -Wextra -Werror -g -pthread -DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" \
	-ffunction-sections -Wl,--gc-sections "$repo/tests/sd_paths/binding.c" "$repo/app/services/"{bb_paths,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c "$repo/app/ui/safefile.c" -lz -o "$tmp/binding"
(cd "$tmp" && ./binding)
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$repo/include/breadbox" -I"$repo/apps/breadbox" \
	"$repo/tests/sd_paths/check.c" "$repo/app/services/bb_paths.c" -o "$tmp/check"
"$tmp/check" > "$tmp/paths.txt"
python3 "$repo/tests/sd_paths/expected.py" "$repo/tests/sd_paths/trunk-paths.txt" > "$tmp/expected.txt"
diff -u "$tmp/expected.txt" "$tmp/paths.txt"
echo "sd-paths: $(wc -l < "$tmp/paths.txt") paths match the relocated layout"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$repo/include/breadbox" \
	"$repo/tests/sd_paths/boundaries.c" "$repo/app/services/bb_paths.c" -Wl,--wrap=mkdir -o "$tmp/boundaries"
"$tmp/boundaries"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g -pthread -I"$repo/include/breadbox" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/new_game_folders.c" "$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c "$repo/tests/sd_paths/history_stub.c" "$repo/app/ui/safefile.c" \
	-Wl,--wrap=mkdir,--wrap=readdir,--wrap=renameat2 -lz -o "$tmp/new_game_folders"
(cd "$tmp" && ./new_game_folders)
for mode in mixed legacy; do
	defines=()
	if [[ $mode == mixed ]]; then defines=(-DBB_NEW_GAME_FOLDERS=1); fi
	cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$repo/include/breadbox" \
		"${defines[@]}" "$repo/tests/sd_paths/mixed.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/app/services/bb_paths.c" \
		"$repo/app/ui/safefile.c" -lz -o "$tmp/$mode"
done
mkdir "$tmp/mixed-card"
(cd "$tmp/mixed-card" && ../mixed && ../legacy)
echo "SD paths: mixed PlayStation writes and downgrade reads use the original files"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
	-DSAVE_WRITER_TEST -pthread -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/platform/3ds" -I"$repo/tests/gba_saves" \
	"$repo/tests/sd_paths/history.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/app/services/bb_paths.c" \
	"$repo/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c -lz -o "$tmp/history"
mkdir "$tmp/history-card"
(cd "$tmp/history-card" && "$tmp/history") | sort > "$tmp/history-paths.txt"
awk -F '\t' '$1 ~ /\.backups-(dir|first)$/ {print}' "$repo/tests/sd_paths/trunk-paths.txt" | sort > "$tmp/trunk-history.txt"
diff -u "$tmp/trunk-history.txt" "$tmp/history-paths.txt"
echo "SD paths: real save and history callers match the trunk rings"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
	-DSAVE_WRITER_TEST -pthread -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/platform/3ds" -I"$repo/tests/gba_saves" \
	-DBB_PROGRESS_PATHS_PROBE=1 -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/history.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/app/services/"{bb_paths,bb_postcard_scan}.c \
	"$repo/app/ui/"{bb_profile,bb_controls,bb_cheats,bb_cheatdb,config_scope}.c \
	"$repo/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c -lz -o "$tmp/session"
mkdir "$tmp/session-card"
(cd "$tmp/session-card" && "$tmp/session")
echo "SD paths: saves, previews, per-game settings, controls and cheats share the resolved folder"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
	-DSAVE_WRITER_TEST -pthread -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/platform/3ds" -I"$repo/tests/gba_saves" \
	-DBB_PROGRESS_PATHS_PROBE=1 -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/battery_seal.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/app/services/"{bb_paths,bb_postcard_scan}.c \
	"$repo/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c -lz -o "$tmp/battery_seal"
mkdir "$tmp/seal-card"
(cd "$tmp/seal-card" && "$tmp/battery_seal")
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
	-DSAVE_WRITER_TEST -pthread -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/platform/3ds" -I"$repo/tests/gba_saves" \
	-DBB_PROGRESS_PATHS_PROBE=1 -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/toss_paths.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/app/services/"{bb_paths,bb_postcard_scan}.c \
	"$repo/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c \
	-Wl,--wrap=rename -lz -o "$tmp/toss_paths"
mkdir "$tmp/toss-card"
(cd "$tmp/toss-card" && "$tmp/toss_paths")
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined -pthread \
	-DSAVE_WRITER_TEST -DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/platform/3ds" \
	-I"$repo/tests/gba_saves" -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/e2e_swap.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir \
	"$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{bb_save,bb_later,older_points,battery_seal,bb_continue_read,postcard_files,bb_final,save_writer,safefile,history}.c -lz -o "$tmp/e2e_swap"
mkdir "$tmp/e2e-card"
(cd "$tmp/e2e-card" && "$tmp/e2e_swap")
cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I"$repo/include/breadbox" \
	"$repo/tests/sd_paths/migration.c" "$repo/app/services/bb_storage.c" "$repo/app/services/bb_paths.c" \
	-Wl,--wrap=opendir,--wrap=closedir,--wrap=rename,--wrap=stat,--wrap=readdir,--wrap=fopen,--wrap=fread,--wrap=fclose,--wrap=realloc,--wrap=mkdir -o "$tmp/migrate"
mkdir "$tmp/legacy-card"
(cd "$tmp/legacy-card" && "$tmp/migrate")
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g -pthread -I"$repo/include/breadbox" \
	-DBB_NEW_GAME_FOLDERS=1 \
	"$repo/tests/sd_paths/move.c" "$repo/app/services/"{bb_paths,bb_slot_store,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c "$repo/app/ui/"{safefile,history}.c \
	-Wl,--wrap=fwrite,--wrap=write,--wrap=rename,--wrap=renameat2,--wrap=mkdir,--wrap=link -lz -o "$tmp/move"
mkdir "$tmp/move-card"
(cd "$tmp/move-card" && ../move)
slot_ui_objects=()
for part in bb_slot_ui r15_chrome r15_screens theme_assets theme_pack; do
	cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined \
		-ffunction-sections -fdata-sections -DBB_NEW_GAME_FOLDERS=1 -DBB_RESIDENT_MODULE_BUILD=1 \
		-I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/tests/app/dev" \
		-c "$repo/modules/resident/$part.c" -o "$tmp/$part.o"
	slot_ui_objects+=("$tmp/$part.o")
done
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g -pthread -I"$repo/include/breadbox" \
	-ffunction-sections -Wl,--gc-sections -DBB_NEW_GAME_FOLDERS=1 \
	-I"$repo/tests/app/host" -I"$repo/app/ui" -I"$repo/platform/3ds" -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/slot_cuts.c" "$repo/app/services/"{bb_paths,bb_slot_launch,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history,shelf_card}.c "$repo/overlays/save_slots/"{save_slots,slot_manifest}.c "${slot_ui_objects[@]}" \
	"$repo/app/ui/battery_seal.c" "$repo/app/save_convert/"*.c "$repo/overlays/save_slots/gba_kind.c" "$repo/overlays/save_slots/import_metadata_nes.c" \
	-Wl,--wrap=fwrite,--wrap=write,--wrap=rename,--wrap=renameat2,--wrap=mkdir,--wrap=unlink,--wrap=rmdir \
	-Wl,--wrap=opendir,--wrap=stat,--wrap=fopen,--wrap=open,--wrap=strdup,--wrap=calloc -lz -lm -o "$tmp/slot_cuts"
mkdir "$tmp/slot-card"
(cd "$tmp/slot-card" && ASAN_OPTIONS=detect_leaks=0 ../slot_cuts)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/systems/gba" -I"$repo/app/ui" \
	"$repo/tests/sd_paths/settings_readers.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir "$repo/systems/gba/gba_settings.c" \
	"$repo/app/services/bb_paths.c" "$repo/app/ui/config_scope.c" "$repo/app/ui/safefile.c" -lz -o "$tmp/settings_readers"
mkdir "$tmp/settings-card"
(cd "$tmp/settings-card" && ../settings_readers)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g -pthread \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/move_regressions.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir \
	"$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{bb_controls,bb_profile,config_scope,safefile,history,postcard_files}.c \
	-Wl,--wrap=rename,--wrap=renameat2,--wrap=opendir -lz -o "$tmp/move_regressions"
mkdir "$tmp/review-card"
(cd "$tmp/review-card" && ../move_regressions)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -pthread -fsanitize=address,undefined \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/systems/gba" -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/families_blocked.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir \
	"$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{bb_profile,config_scope,doodle_model,safefile,history}.c \
	"$repo/systems/gba/gba_settings.c" \
	-Wl,--wrap=stat,--wrap=fopen,--wrap=opendir,--wrap=pthread_mutex_lock -lz -lm -o "$tmp/families_blocked"
mkdir "$tmp/fam-card"
(cd "$tmp/fam-card" && ../families_blocked)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -pthread -fsanitize=address,undefined \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/systems/nes" -I"$repo/app/ui" \
	"$repo/tests/sd_paths/nes_owner.c" "$repo/systems/nes/nes_progress.c" \
	"$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/tests/sd_paths/history_stub.c" "$repo/app/ui/safefile.c" \
	-Wl,--wrap=mkdir,--wrap=renameat2 -lz -o "$tmp/nes_owner"
mkdir "$tmp/nes-card"
(cd "$tmp/nes-card" && ../nes_owner)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -pthread -fsanitize=address,undefined \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/services" -I"$repo/app/ui" \
	"$repo/tests/sd_paths/io_chunks.c" \
	"$repo/app/services/"{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/tests/sd_paths/history_stub.c" "$repo/app/ui/safefile.c" \
	-Wl,--wrap=fread,--wrap=fwrite,--wrap=setvbuf,--wrap=malloc -lz -o "$tmp/io_chunks"
"$tmp/io_chunks"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -g -pthread -fsanitize=address,undefined \
	-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/ui" -I"$repo/core/deps/libretro-common/include" \
	"$repo/tests/sd_paths/toss_on_use.c" "$repo/tests/common/sd_mkdir.c" -Wl,--wrap=mkdir,--wrap=rename \
	"$repo/app/services/"{bb_paths,bb_slot_store,bb_slot_record,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_families,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c \
	"$repo/app/ui/"{safefile,history,postcard_files}.c -lz -o "$tmp/toss_on_use"
mkdir "$tmp/toss-on-use-card"
(cd "$tmp/toss-on-use-card" && ../toss_on_use)
