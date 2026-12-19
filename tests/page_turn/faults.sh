#!/bin/bash
# Run the real page presenter and drawing editor with fault injection and one process per scenario.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
cp "$root"/tests/page_turn/fault/*.{c,h} "$out/"
cp "$root"/app/ui/{page_turn,doodle}.c "$out/"
sed -n '/^\/\/ The frame.s one sound/,/^\/\/ start (fading in)/p' "$root/app/ui/uisound.c" > "$out/sound_queue.inc"
{
 sed -n '/^enum { PICK_LINES/,/^static const ui_button_t pick_n_bar/p' "$root/app/ui/ui_questions.c"   # the question's list: rows, wrap, bar
 python3 "$root/tests/look_equivalence/extract.py" app/ui/ui_questions.c pick_n_draw pick_n_loop ui_confirm_pick_n_page ui_confirm_pick_n
} > "$out/pick_n.inc"
mkdir "$out/drawings"
export BB_DRAWING_TEST_ROOT="$out/drawings"
cflags=(-std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function
 -fsanitize=address,undefined -fno-sanitize-recover=all -I"$root/include/breadbox")
for model in doodle_model safefile; do
 cc "${cflags[@]}" -c "$root/app/ui/$model.c" -o "$out/$model.o"
done
# Keep the path service on the host side with its native lock implementation.
cc "${cflags[@]}" -pthread -c "$root/app/services/bb_paths.c" -o "$out/bb_paths.o"
cc "${cflags[@]}" -pthread -D__3DS__ -Wno-pointer-to-int-cast -I"$out" -I"$root/app/ui" \
 -Wl,--wrap=calloc,--wrap=free,--wrap=stat "$out"/{page_turn,doodle,faults,drawing}.c \
 "$root/app/ui/page_turn_model.c" "$out"/{doodle_model,safefile,bb_paths}.o -lm -o "$out/faults"
for scenario in whole-page no-gpu-right state-null work-null linear-second fade-release frag-heap frag-linear roomy release-all reopen-race sound-once sound-reverse same-frame routes reopen-turn launch-paths psx3d sound-never-start chained-turn rapid-entries rapid-destructive rapid-pause-reopen drawings drawings-psx3d; do "$out/faults" "$scenario"; done
