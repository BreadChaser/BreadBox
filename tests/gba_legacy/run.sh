#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
. tests/common/folder_profile.sh
# The launch card's menu side: the production backdrop dispatcher, built with the host renderer headers.
for f in app/ui/scene.c tests/gba_legacy/launch_menu.c; do
 cc -std=gnu11 -Wall -Wextra -Werror -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -c "$f" -o "$out/$(basename "$f" .c).o"
done
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude/breadbox -Isystems/gba \
 tests/gba_legacy/check.c "$out/scene.o" "$out/launch_menu.o" systems/gba/{gba_saveid,gba_legacy,gba_save_scan,gba_launch_progress}.c app/services/bb_paths.c app/ui/safefile.c $GBA_FOLDER_SRC \
 -Wl,--wrap=fopen,--wrap=fread,--wrap=fwrite,--wrap=fclose,--wrap=rename,--wrap=opendir,--wrap=readdir,--wrap=stat,--wrap=mkdir,--wrap=remove,--wrap=link -lz -o "$out/check"
run() { mkdir "$out/$1" && (cd "$out/$1" && ../check "$1"); }
for v in '' -settings -leftover-owner -damaged-owner-tmp -leftover-imported -damaged-claim -listing-fails -overflow -close -cut-stage -appears -name-rule -damaged-owner -profile; do
 run "first-launch$v"
done
# The "Preparing" figure: monotonic, its only 100% last; then a Close at every bookkeeping picture.
pictures=$(run first-launch-progress)
for ((picture=1;picture<=pictures;picture++)); do run "first-launch-progress-$picture"; done
for v in question question-close versions-close warm warm-versions warm-choose warm-battery; do run "first-launch-progress-$v"; done
run directories
run launch-directory-cache
run battery-copy
run continue-copy
run later-family
run records
run peers
run peers-close
run peer-launches
run whole
run copy-progress
run single-read
run list-close
run launch-card
run launch-card-none
run damaged
run downgrade
run first-downgrade
run incomplete
run interrupted
run combined
count=$(run count)
for ((step=1;step<=count;step++)); do run "$step"; done
# The same faults with the launch's folder listing answering absent names (as on the 3DS).
listed=$(run listed-count)
for ((step=1;step<=listed;step++)); do run "listed-$step"; done
run listed-twice
printf 'GBA legacy adoption: complete old family, unreadable directory, %d injected file faults and %d with the launch listing PASS\n' "$count" "$listed"
