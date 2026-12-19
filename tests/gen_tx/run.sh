#!/usr/bin/env bash
# Generation transactions (bb_gen*.c) on the fake card that models power cuts (fakefs.c): every call cut, the last
# two directory operations dropped every way, open files torn every way. Pass 1 (sanitizers): every scenario and the
# named checks. Pass 2 (optimized, one process per scenario): a second cut at every call inside each recovery.
# --quick skips pass 2.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
tmp=${TMPDIR:-/tmp}/gen-tx.$$
mkdir -p "$tmp"
src=("$repo/tests/gen_tx/check.c" "$repo/tests/gen_tx/fakefs.c" "$repo/app/services/"{bb_gen,bb_gen_file,bb_gen_io}.c)
inc=(-DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" -I"$repo/app/services" -I"$repo/tests/gen_tx")
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-misleading-indentation -g -fsanitize=address,undefined -pthread \
	"${inc[@]}" "${src[@]}" -lz -o "$tmp/check"
ASAN_OPTIONS=detect_leaks=0 "$tmp/check" --quick
cc -std=gnu11 -O1 -Wall -Wextra -Werror -g -fsanitize=address,undefined -pthread "${inc[@]}" "$repo/tests/gen_tx/two_owner.c" \
	"$repo/tests/gen_tx/fakefs.c" "$repo/app/services/"{bb_gen,bb_gen_file,bb_gen_io}.c -lz -o "$tmp/two_owner"
ASAN_OPTIONS=detect_leaks=0 "$tmp/two_owner"
cc -std=gnu11 -Wall -Wextra -Werror -fsyntax-only -DBB_NEW_GAME_FOLDERS=1 -I"$repo/include/breadbox" "$repo/app/services/bbfs_posix.c"
echo "gen-tx: bbfs_posix.c compiles for the host"
bash "$repo/tests/save_import/run.sh"
[[ ${1:-} == --quick ]] && exit 0
bash "$repo/tests/save_import/run.sh" --nested-import
cc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -pthread "${inc[@]}" "${src[@]}" -lz -o "$tmp/nested"
names=(FirstMove UseOlder KeepCurrent UseOlder_EmptyOldSide RestoreWhole HoldRestore HoldDiscoversLiveName FirstEmpty)
jobs=${GEN_TX_JOBS:-$(( $(nproc) > 6 ? 6 : $(nproc) ))}
printf '%s\n' "${names[@]}" | xargs -P "$jobs" -I{} "$tmp/nested" --nested {}
echo "gen-tx: second cuts inside recovery pass for ${#names[@]} scenarios"
