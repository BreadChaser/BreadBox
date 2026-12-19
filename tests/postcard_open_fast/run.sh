#!/usr/bin/env bash
# The postcard boards' open and fill (shared board and PS1 board) with their production controllers.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
export BB_REPO_ROOT="$root"
extract=$root/tests/look_equivalence/extract.py
{ cat "$root/tests/postcards/board_page_stub.inc"; echo "static bool pc_flat;"; python3 "$extract" app/ui/components/postcards.inc pc_board pc_layout pc_strip_shown pc_hit
  python3 "$extract" app/ui/postcards.c selectable neighbour pc_bar_build pc_bar_keys pc_input; } > "$out/postcards-controller.inc"
# app/ui/ui.c's screen hand-over for the PS1 suite's section a, renamed so the other sections keep a pass-through
python3 "$extract" app/ui/ui.c motion_now swap_sound ui_moved ui_swap_keys ui_resume_sample |
 sed 's/\bui_swap_keys\b/real_swap_keys/g; s/\bui_moved\b/real_moved/g; s/\bui_resume_sample\b/real_resume_sample/g' > "$out/ui-swap-real.inc"
wrap=-Wl,--wrap=opendir,--wrap=readdir,--wrap=stat,--wrap=fopen,--wrap=fread,--wrap=rename,--wrap=pthread_create,--wrap=pthread_join

sed '/^#include "components\/bb_pause.inc"/d' "$root/app/ui/bb_pause.c" > "$out/bb-pause-real.inc"
cc -std=gnu11 -w -g -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread \
 -DBB_STATE_PREFLIGHT -DSAVE_WRITER_TEST -D_GNU_SOURCE -DHOST_APT_HOOKS_EXTERN $wrap \
 -I"$out" -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" \
 -I"$root/platform/3ds" -I"$root/systems/ps1" -I"$root/tests/gba_saves" -I"$root/core/deps/libretro-common/include" \
 "$root/tests/postcard_open_fast/check_shared.c" "$root/overlays/backups/inventory.c" "$root/app/ui/bb_session.c" \
 "$root/app/ui/bb_save.c" "$root/app/ui/bb_later.c" "$root/app/ui/older_points.c" "$root/app/ui/battery_seal.c" "$root/app/ui/bb_continue_read.c" "$root/app/services/bb_paths.c" "$root/app/ui/postcard_files.c" "$root/app/ui/bb_final.c" \
 "$root/app/ui/save_writer.c" "$root/app/ui/safefile.c" "$root/app/ui/history.c" "$root/app/ui/postcard_fill.c" \
 -lz -lm -o "$out/check_shared"

sed -e '/^#include "components\/savestates.inc"/d' \
 -e '/^static u32 states_bar_touch.*(void)r15;/d' \
 "$root/systems/ps1/savestates.c" > "$out/ps1-savestates-real.inc"
python3 "$extract" "$root/systems/ps1/cards.c" cards_list > "$out/ps1-card-list.inc"
# statefile.c on its own, its memcpy routed to the test's trailer rendezvous (check_ps1.c section h)
cc -std=gnu11 -w -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-builtin-memcpy -Dmemcpy=pace_memcpy -D_GNU_SOURCE \
 -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/ps1" \
 -I"$root/core/include" -I"$root/core/deps/libretro-common/include" -c "$root/systems/ps1/statefile.c" -o "$out/statefile.o"
cc -std=gnu11 -w -g -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread \
 -DSAVE_WRITER_TEST -D_GNU_SOURCE -DHOST_APT_HOOKS_EXTERN $wrap \
 -I"$out" -I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" \
 -I"$root/platform/3ds" -I"$root/systems/ps1" -I"$root/core/include" -I"$root/tests/gba_saves" \
 -I"$root/core/deps/libretro-common/include" \
 "$root/tests/postcard_open_fast/check_ps1.c" "$root/tests/menu_overlay/board_sheet.c" "$root/overlays/backups/inventory.c" "$root/overlays/restore/restore.c" \
 "$out/statefile.o" "$root/app/ui/bb_save.c" "$root/app/ui/bb_later.c" "$root/app/ui/older_points.c" "$root/app/ui/battery_seal.c" "$root/app/ui/bb_continue_read.c" "$root/app/services/bb_paths.c" "$root/app/ui/bb_final.c" "$root/app/ui/save_writer.c" \
 "$root/app/ui/postcard_files.c" \
 "$root/app/ui/safefile.c" "$root/app/ui/history.c" "$root/app/ui/postcard_fill.c" \
 -lz -lm -o "$out/check_ps1"
# Stress both complete harnesses without rebuilding under every iteration.
for ((run = 1; run <= ${POF_RUNS:-1}; run++)); do
 mkdir "$out/iteration"
 TMPDIR="$out/iteration" "$out/check_shared" ${POF_SHARED_SECTIONS:-}
 TMPDIR="$out/iteration" "$out/check_ps1" ${POF_PS1_SECTIONS:-}
 rm -rf "$out/iteration"
 printf 'Postcard run %d passed\n' "$run"
done
bash "$root/tests/postcard_open_fast/autosave.sh"
