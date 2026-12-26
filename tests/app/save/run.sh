#!/bin/bash
# Host test of the crash-safe save files (memory cards, states, settings),
# with injected faults, plus mutations that each must make it fail.
set -euo pipefail
repo_root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
# Exercise the production restore boundary with the card worker held.
sed -n '/^BB_FRONTEND_COLD PS1_REWIND_CONTROL int rewind_step_direct(void)/,/^}/p' \
  "$repo_root/systems/ps1/rewind.c" > "$tmp/card_step.inc"
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DSAFEFILE_TEST \
  -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" "$repo_root/tests/app/save/check.c" \
  "$repo_root/app/ui/safefile.c" -o "$tmp/check"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -g -DSAFEFILE_TEST \
  -include "$repo_root/tests/app/save/host.h" -I"$repo_root/tests/app/host" -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" \
  -I"$repo_root/core/deps/libretro-common/include" -I"$tmp" -DBB_CARD_PLAY_TEST "$repo_root/tests/app/save/cards.c" -Wl,--wrap=stat,--wrap=fopen \
  "$repo_root/systems/ps1/cards.c" "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" "$repo_root/app/ui/history.c" -o "$tmp/cards"
"$tmp/cards"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -g -DSAFEFILE_TEST \
  -include "$repo_root/tests/app/save/host.h" -I"$repo_root/tests/app/host" -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" \
  -I"$repo_root/core/deps/libretro-common/include" "$repo_root/tests/app/save/card_start.c" -Wl,--wrap=remove,--wrap=opendir,--wrap=stat,--wrap=fopen \
  "$repo_root/systems/ps1/cards.c" "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" "$repo_root/app/ui/history.c" -o "$tmp/card-start"
"$tmp/card-start"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -g -DSAFEFILE_TEST -DBB_NEW_GAME_FOLDERS=1 \
  -include "$repo_root/tests/app/save/host.h" -I"$repo_root/tests/app/host" -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" \
  -I"$repo_root/systems/ps1" -I"$repo_root/core/deps/libretro-common/include" -DBB_CARD_PLAY_TEST "$repo_root/tests/app/save/cards_folders.c" \
  "$repo_root/systems/ps1/cards.c" "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" "$repo_root/app/ui/history.c" \
  -Wl,--wrap=stat,--wrap=fstat,--wrap=opendir,--wrap=readdir,--wrap=closedir,--wrap=time \
  -Wl,--wrap=fopen,--wrap=fread,--wrap=fwrite,--wrap=fclose,--wrap=fseek,--wrap=rename,--wrap=remove,--wrap=mkdir \
  -lcrypto -o "$tmp/cards-folders"
"$tmp/cards-folders"
cc -std=gnu11 -O1 -Wall -Wextra -Wno-sign-compare -Werror -fsanitize=address,undefined -g \
  -I"$repo_root/core/include" -I"$repo_root/include/breadbox" "$repo_root/tests/app/save/states.c" -o "$tmp/states"
"$tmp/states"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DSAFEFILE_TEST -DHIST_BUDGET=12000 -DBBP_ROOT='"."' \
  -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" "$repo_root/tests/app/save/history.c" "$repo_root/app/ui/history.c" \
  "$repo_root/app/ui/safefile.c" -o "$tmp/history"
"$tmp/history"
python3 - "$repo_root" "$tmp" <<'PYCODE'
from pathlib import Path
import sys
source = (Path(sys.argv[1]) / 'app/ui/history.c').read_text()
start = source.find('enum history_level')
native = source.find('#ifdef __3DS__\nenum { HISTORY_DIR_BATCH', start)
end = source.find('\n#endif', native)
if (start < 0 or native < 0 or end < 0 or
    '\nstatic BB_MENU_CODE bool history_sd_bound(' not in source[start:end] or
    not source.startswith('\n#endif\n\nstatic BB_MENU_CODE bool history_tree_bound(', end)):
    raise SystemExit('history.c: SD inventory block changed; update the history_sd test extraction')
(Path(sys.argv[2]) / 'history_sd_under_test.inc').write_text(
    source[start:native] + source[native + len('#ifdef __3DS__\n'):end])
PYCODE
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$tmp" -I"$repo_root/include/breadbox" \
  "$repo_root/tests/app/save/history_sd.c" -o "$tmp/history-sd-check"
"$tmp/history-sd-check"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DHIST_BUDGET=5 -Wl,--wrap=readdir,--wrap=rename,--wrap=remove \
  -I"$repo_root/include/breadbox" "$repo_root/tests/app/save/history_faults.c" \
  "$repo_root/app/ui/history.c" "$repo_root/app/ui/safefile.c" -o "$tmp/history-faults"
mkdir "$tmp/history-sd"
"$tmp/history-faults" "$tmp/history-sd"
python3 "$repo_root/tests/app/save/mutations.py"
"$tmp/check"
# SD errors on <name>/.bak/.tmp are never absence
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DSAFEFILE_TEST -Wl,--wrap=stat,--wrap=fopen,--wrap=nanosleep \
  -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" "$repo_root/tests/app/save/io_errors.c" \
  "$repo_root/app/ui/safefile.c" -o "$tmp/io-errors"
"$tmp/io-errors"
cc -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  "$repo_root/tests/app/save/thumb.c" -o "$tmp/thumb"
"$tmp/thumb"

cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -g -Wno-misleading-indentation -DSAFEFILE_TEST -DSAVE_WRITER_TEST -DBB_PS1_CARD_CLOSE_TEST -pthread -I"$repo_root/tests/gba_saves" \
 -include "$repo_root/tests/app/save/host.h" -I"$repo_root/tests/app/host" -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" \
 -I"$repo_root/core/deps/libretro-common/include" "$repo_root/tests/app/save/cards_ownership.c" -Wl,--wrap=fopen,--wrap=stat,--wrap=malloc,--wrap=calloc,--wrap=opendir \
 "$repo_root/systems/ps1/cards.c" "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" "$repo_root/app/ui/history.c" "$repo_root/app/ui/bb_save.c" "$repo_root/app/ui/bb_later.c" "$repo_root/app/ui/older_points.c" "$repo_root/app/ui/battery_seal.c" "$repo_root/app/ui/bb_continue_read.c" "$repo_root/app/services/bb_paths.c" "$repo_root/app/ui/postcard_files.c" "$repo_root/app/ui/save_writer.c" -lz -o "$tmp/final-cards"
TMPDIR="$tmp" "$tmp/final-cards"

# The final Continue controller is compiled verbatim from emu.c with a model core.
python3 - "$repo_root" "$tmp" <<'PYCODE'
from pathlib import Path
import sys
source=(Path(sys.argv[1])/'systems/ps1/emu.c').read_text()
start=source.index('typedef struct { char path[PATH_LEN], prefix[PATH_LEN], group[PATH_LEN];')
end=source.index('\n\n#define NO_SLOT',start)
(Path(sys.argv[2])/'continue.inc').write_text(source[start:end])
PYCODE
cc -std=gnu11 -Wall -Wextra -Werror -Wno-missing-field-initializers -fsanitize=address,undefined -g -DSAFEFILE_TEST \
 -I"$tmp" -I"$repo_root/app/ui" -I"$repo_root/include/breadbox" -I"$repo_root/systems/ps1" \
 "$repo_root/tests/app/save/continue.c" "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" \
 -Wl,--wrap=fopen,--wrap=malloc -o "$tmp/final-continue"
mkdir "$tmp/continue-sd"
"$tmp/final-continue" "$tmp/continue-sd"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" -I"$repo_root/app/ui" \
  "$repo_root/tests/app/save/output_buffer.c" "$repo_root/app/ui/safefile.c" -Wl,--wrap=malloc,--wrap=setvbuf -o "$tmp/output-buffer"
(cd "$tmp" && ./output-buffer)
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DHIST_BUDGET=100000 -DBB_NEW_GAME_FOLDERS=1 -DBBP_ROOT='"fixture"' \
  -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" -I"$repo_root/app/ui" \
  "$repo_root/tests/app/save/history_requests.c" "$repo_root/app/ui/history.c" "$repo_root/app/ui/safefile.c" \
  -Wl,--wrap=stat,--wrap=opendir,--wrap=mkdir,--wrap=remove -o "$tmp/history-requests"
"$tmp/history-requests"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DSAFEFILE_FSTAT_TEST \
  -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" -I"$repo_root/app/ui" \
  "$repo_root/tests/app/save/io_requests.c" "$repo_root/app/ui/safefile.c" \
  -Wl,--wrap=stat,--wrap=fstat,--wrap=fread,--wrap=setvbuf,--wrap=malloc -o "$tmp/io-requests"
"$tmp/io-requests"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  -I"$repo_root/include/breadbox" -I"$repo_root/platform/3ds" -I"$repo_root/app/ui" \
  "$repo_root/tests/app/save/sidecar_requests.c" "$repo_root/app/ui/bb_continue_read.c" \
  "$repo_root/app/ui/bb_final.c" "$repo_root/app/ui/safefile.c" "$repo_root/app/services/bb_paths.c" \
  -Wl,--wrap=fopen,--wrap=stat,--wrap=rename,--wrap=remove,--wrap=setvbuf -lz -o "$tmp/sidecar-requests"
"$tmp/sidecar-requests"
