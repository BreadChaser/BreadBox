#!/usr/bin/env bash
# Every host check that needs no console, game image, BIOS or private file (CI runs this).
# They build the real frontend/core sources with ASan/UBSan against small fakes of the
# 3DS SDK; they do not run on the 3DS and cannot certify GPU, SOC or APT timing, or the
# real worker threads. What each one executes is described in docs/building.md.
#
# Usage: HOST_TEST_JOBS=N bash tools/build/host-tests.sh [--list|--keep-going|--fail-fast|--suites-file FILE] [name-filter]
# Needs: cc, python3, pkg-config, FreeType, libpng, libcurl, zlib, OpenSSL,
# ImageMagick (`magick` or `convert`). Logs go to $HOST_TEST_OUT (default: a temp dir).
# Each group gets its own empty TMPDIR and XDG_CACHE_HOME under it and keeps its
# temporary files there (tests/common/test_tmpdir.h for C); none writes to the home
# folder. Text widths use the bundled tests/fonts/DejaVuSans.ttf, not a system font.
set -uo pipefail
cd "$(dirname "$0")/../.."
list_only=false
keep_going=false
suites_file=${HOST_TEST_SUITES_FILE:-}
[[ ${HOST_TEST_KEEP_GOING:-0} == 1 ]] && keep_going=true
while [[ $# -gt 0 ]]; do
	case $1 in
	--list) list_only=true; shift ;;
	--keep-going) keep_going=true; shift ;;
	--fail-fast) keep_going=false; shift ;;
	--suites-file) suites_file=${2:?--suites-file requires a path}; shift 2 ;;
	--) shift; break ;;
	--*) echo "host-tests.sh: unknown option $1" >&2; exit 2 ;;
	*) break ;;
	esac
done
filter=${1:-}
$list_only && filter=''
declare -A allowed_suites=()
use_allowlist=false
if [[ -n $suites_file ]]; then
	[[ -f $suites_file ]] || { echo "host-tests.sh: suites file not found: $suites_file" >&2; exit 2; }
	use_allowlist=true
	while IFS= read -r sname; do
		[[ -z $sname || $sname == \#* ]] && continue
		allowed_suites[$sname]=1
	done < "$suites_file"
fi
unset HOST_TEST_SUITES_FILE
if [[ -n ${BB_HOST_PROFILE:-} && $BB_HOST_PROFILE != folders_on ]]; then
	echo "host-tests.sh: unsupported BB_HOST_PROFILE ${BB_HOST_PROFILE} (only folders_on is supported)" >&2; exit 2
fi
export BB_HOST_PROFILE=folders_on
if $list_only; then out=/dev/null; else
out=${HOST_TEST_OUT:-$(mktemp -d "${TMPDIR:-/tmp}/psx3d-host-tests.XXXXXX")}
mkdir -p "$out"
if ! command -v magick >/dev/null 2>&1; then   # ImageMagick 6 only ships `convert`
	mkdir -p "$out/bin"
	cat > "$out/bin/magick" <<'SH'
#!/bin/sh
case "${1:-}" in
identify) shift; exec identify "$@" ;;
convert) shift ;;
esac
exec convert "$@"
SH
	chmod +x "$out/bin/magick"
	export PATH="$out/bin:$PATH"
fi
# Unconditional shipping folder-layout profile (BB_NEW_GAME_FOLDERS=1), through tools/build/host-profile-cc.sh
# first on PATH. A host-tests.sh run inside a suite (build-contract) keeps the outer run's compiler.
BB_PROFILE_REAL_CC=${BB_PROFILE_REAL_CC:-$(command -v cc)} BB_PROFILE_ROOT=$PWD
export BB_PROFILE_REAL_CC BB_PROFILE_ROOT
mkdir -p "$out/profile-bin"
ln -sf "$PWD/tools/build/host-profile-cc.sh" "$out/profile-bin/cc"
export PATH="$out/profile-bin:$PATH"
fi
# HOST_TEST_SHARD=K/N: only every N-th suite from the K-th (1-based, in this file's order, after the name filter), so N
# jobs on N machines run the whole set between them (ci.sh host-tests takes the same variable).
shard_k=0 shard_n=0 shard_seen=0
if [[ -n ${HOST_TEST_SHARD:-} ]]; then
	[[ $HOST_TEST_SHARD =~ ^([1-9][0-9]*)/([1-9][0-9]*)$ ]] && (( BASH_REMATCH[1] <= BASH_REMATCH[2] )) ||
		{ echo "host-tests.sh: HOST_TEST_SHARD must be K/N with 1 <= K <= N" >&2; exit 2; }
	shard_k=${BASH_REMATCH[1]} shard_n=${BASH_REMATCH[2]}
fi
unset HOST_TEST_SHARD   # this run's alone: a suite that runs host-tests.sh itself (build-contract) runs whole
in_shard() { # true when the next suite (past the filter) belongs to this shard
	(( shard_n )) || return 0
	shard_seen=$((shard_seen + 1))
	(( (shard_seen - 1) % shard_n == shard_k - 1 ))
}
all_names=()
cores=$(nproc 2>/dev/null || echo 1)
default_jobs=$((cores / 2))
(( default_jobs > 0 )) || default_jobs=1
(( default_jobs < 4 )) || default_jobs=4
jobs=${HOST_TEST_JOBS:-$default_jobs}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo 'host-tests.sh: HOST_TEST_JOBS must be a positive integer' >&2; exit 2; }
passed=0
cancelled=0
stopped_early=false
failed=()
skipped=()
suite_names=()
suite_args_files=()
exec_order=()
order_file=${HOST_TEST_ORDER_FILE:-tools/build/host-suite-order.tsv}

# No suite currently needs serialization: test servers bind ephemeral ports, suites
# use TMPDIR, and explicit build/output directories below are rewritten per suite.
serial_suites=()
# Exit 77 is a missing prerequisite, never a pass.

# The gcc-12 AddressSanitizer in the pinned image crashes at random (an endless stream of
# "AddressSanitizer:DEADLYSIGNAL") on kernels with high-entropy ASLR (vm.mmap_rnd_bits=32:
# Ubuntu 24.04 runners, recent desktop kernels). Run the tests without ASLR where that is
# allowed. Docker's default seccomp profile refuses it; there the workflow lowers
# vm.mmap_rnd_bits on the host instead.
norandom=()
if setarch "$(uname -m)" -R true 2>/dev/null; then norandom=(setarch "$(uname -m)" -R); fi

scratch_note() { # scratch_note <scratch> <log>: a failed suite whose temp folder is gone was hit from outside
	[[ -d $1/tmp ]] || printf 'host-tests: %s/tmp vanished while the suite ran: deleted from outside the suite (2026-11-20 flake: four suites at once)\n' "$1" >> "$2"
}

# In the folder profile a suite whose own script names BB_NEW_GAME_FOLDERS already builds both layouts as it means to:
# the profile's cc leaves it alone (BB_PROFILE_OWN_FLAG).
profile_own_flag() {
	local arg
	for arg; do
		if [[ -f $arg ]] && grep -q BB_NEW_GAME_FOLDERS "$arg"; then export BB_PROFILE_OWN_FLAG=1; return; fi
	done
	unset BB_PROFILE_OWN_FLAG
}

is_failure_rc() { # true when exit code fails this run (stops fail-fast pool)
	local rc=$1
	(( rc == 0 )) && return 1
	[[ $rc == 77 && $filter == casefold ]] && return 1
	return 0
}

kill_tree() { # kill_tree <signal> <pid>: signal a worker subshell and its descendants
	local sig=$1 pid=$2 child
	for child in $(ps -o pid= --ppid "$pid" 2>/dev/null || true); do
		kill_tree "$sig" "$child"
	done
	kill -s "$sig" "$pid" 2>/dev/null || true
}

build_exec_order() {
	local count=${#suite_names[@]} i
	exec_order=()
	(( count )) || return 0
	if [[ -f $order_file ]]; then
		local idx
		while read -r idx; do
			exec_order+=("$idx")
		done < <(
			for ((i=0; i<count; i++)); do printf '%d\t%s\n' "$i" "${suite_names[$i]}"; done |
			awk -F '\t' '
				NR == FNR {
					if ($0 ~ /^#/ || NF < 3) next
					freq[$1] = $2 + 0
					dur[$1] = $3 + 0
					seen[$1] = 1
					next
				}
				{
					idx = $1; name = $2
					f = seen[name] ? freq[name] : 0
					d = seen[name] ? dur[name] : 30.0
					ord = (f > 0) ? d : (999999.9 - d)
					printf "%06d\t%010.1f\t%06d\n", 999999 - f, ord, idx
				}
			' "$order_file" - | LC_ALL=C sort -k1,1n -k2,2n -k3,3n | awk -F '\t' '{ print $3 + 0 }'
		)
	else
		for ((i=0; i<count; i++)); do exec_order+=("$i"); done
	fi
}

register_suite() { # register_suite <name> <command...>
	local name=$1 index=${#suite_names[@]}
	shift
	[[ -z $filter || $name == *$filter* ]] || return 0
	in_shard || return 0
	local args_file="$out/.parallel/$index.args"
	mkdir -p "$out/.parallel"
	printf '%s\0' "$@" > "$args_file"
	suite_names+=("$name")
	suite_args_files+=("$args_file")
}

run_serial_index() { # run_serial_index <index>
	local index=$1 name=${suite_names[$1]} args_file=${suite_args_files[$1]}
	local scratch="$out/scratch/$name" start=$SECONDS rc=0
	local -a command=()
	rm -rf "$scratch"; mkdir -p "$scratch/tmp" "$scratch/cache"
	mapfile -d '' -t command < "$args_file"
	(ulimit -f 204800; export TMPDIR="$scratch/tmp" XDG_CACHE_HOME="$scratch/cache" PYTHONPYCACHEPREFIX="$scratch/cache/pycache"
		profile_own_flag "${command[@]}"
		"${norandom[@]}" "${command[@]}") > "$out/$name.log" 2>&1 || rc=$?
	[[ $rc == 0 ]] || scratch_note "$scratch" "$out/$name.log"
	rm -rf "$scratch"
	if [[ $rc == 0 ]]; then
		passed=$((passed + 1))
		printf 'PASS %3ds  %s\n' $((SECONDS - start)) "$name"
	elif [[ $rc == 77 ]]; then
		skipped+=("$name")
		printf 'SKIP %3ds  %s\n' $((SECONDS - start)) "$name"
		cat "$out/$name.log"
	else
		failed+=("$name")
		printf 'FAIL %3ds  %s\n' $((SECONDS - start)) "$name"
		tail -n 40 "$out/$name.log" | sed 's/^/     | /'
	fi
	return "$rc"
}

finish_serial() {
	local count=${#exec_order[@]} pos idx rc
	for ((pos=0; pos<count; pos++)); do
		idx=${exec_order[$pos]}
		rc=0
		run_serial_index "$idx" || rc=$?
		if ! $keep_going && is_failure_rc "$rc"; then
			stopped_early=true
			cancelled=$((count - pos - 1))
			break
		fi
	done
}

run_parallel_suite() { # run_parallel_suite <index>
	local index=$1 name=${suite_names[$1]} args_file=${suite_args_files[$1]}
	local scratch="$out/scratch/$name" suite_out="$out/suites/$name" start=$SECONDS rc=0
	local -a command=() private_command=()
	rm -rf "$scratch" "$suite_out"
	mkdir -p "$scratch/tmp" "$scratch/cache" "$suite_out"
	mapfile -d '' -t command < "$args_file"
	local arg
	for arg in "${command[@]}"; do
		private_command+=("${arg//"$out"/$suite_out}")
	done
	(ulimit -f 204800
		export TMPDIR="$scratch/tmp" XDG_CACHE_HOME="$scratch/cache" PYTHONPYCACHEPREFIX="$scratch/cache/pycache"
		profile_own_flag "${command[@]}"
		"${norandom[@]}" "${private_command[@]}") > "$out/$name.log" 2>&1 || rc=$?
	[[ $rc == 0 ]] || scratch_note "$scratch" "$out/$name.log"
	local elapsed=$((SECONDS - start))
	printf '%s %s\n' "$rc" "$elapsed" > "$out/.parallel/$index.result.tmp"
	mv "$out/.parallel/$index.result.tmp" "$out/.parallel/$index.result"
	if is_failure_rc "$rc"; then
		: > "$out/.parallel/.failed"
	fi
	case $rc in
	0) printf 'PASS %3ds  %s\n' "$elapsed" "$name" ;;
	77) printf 'SKIP %3ds  %s\n' "$elapsed" "$name" ;;
	*) printf 'FAIL %3ds  %s\n' "$elapsed" "$name" ;;
	esac
	rm -rf "$scratch" "$suite_out"
}

wait_for_pool() { # wait for one running suite, preserving the manager's status
	wait -n || true
}

finish_parallel() {
	local count=${#suite_names[@]} active=0 pos idx i rc elapsed name pid
	local -A pid_to_idx=()
	rm -f "$out/.parallel/.failed"
	reap_done() {
		local p
		for p in "${!pid_to_idx[@]}"; do
			if ! kill -0 "$p" 2>/dev/null; then
				wait "$p" 2>/dev/null || true
				unset "pid_to_idx[$p]"
			fi
		done
		active=${#pid_to_idx[@]}
	}
	abort_pool() {
		local p sidx sname
		stopped_early=true
		for p in "${!pid_to_idx[@]}"; do
			kill_tree TERM "$p"
		done
		if (( ${#pid_to_idx[@]} )); then
			sleep 0.2
			for p in "${!pid_to_idx[@]}"; do
				kill_tree KILL "$p"
				wait "$p" 2>/dev/null || true
				sidx=${pid_to_idx[$p]}
				sname=${suite_names[$sidx]}
				rm -rf "$out/scratch/$sname" "$out/suites/$sname"
				unset "pid_to_idx[$p]"
			done
		fi
		active=0
	}
	for ((pos=0; pos<count; pos++)); do
		if ! $keep_going && [[ -f "$out/.parallel/.failed" ]]; then
			abort_pool
			break
		fi
		idx=${exec_order[$pos]}
		name=${suite_names[$idx]}
		if [[ " ${serial_suites[*]} " == *" $name "* ]]; then
			while (( active )); do
				wait_for_pool
				reap_done
				if ! $keep_going && [[ -f "$out/.parallel/.failed" ]]; then
					abort_pool
					break 2
				fi
			done
			run_parallel_suite "$idx"
			if ! $keep_going && [[ -f "$out/.parallel/.failed" ]]; then
				stopped_early=true
				break
			fi
			continue
		fi
		while (( active >= jobs )); do
			wait_for_pool
			reap_done
			if ! $keep_going && [[ -f "$out/.parallel/.failed" ]]; then
				abort_pool
				break 2
			fi
		done
		run_parallel_suite "$idx" &
		pid=$!
		pid_to_idx[$pid]=$idx
		active=${#pid_to_idx[@]}
	done
	while (( active )); do
		wait_for_pool
		reap_done
		if ! $keep_going && [[ -f "$out/.parallel/.failed" ]]; then
			abort_pool
			break
		fi
	done

	for ((i=0; i<count; i++)); do
		name=${suite_names[$i]}
		if [[ ! -f "$out/.parallel/$i.result" ]]; then
			cancelled=$((cancelled + 1))
			continue
		fi
		read -r rc elapsed < "$out/.parallel/$i.result"
		case $rc in
		0) passed=$((passed + 1)) ;;
		77) skipped+=("$name") ;;
		*) failed+=("$name") ;;
		esac
	done
}

run() { # run <name> <command...>
 if $use_allowlist && [[ -z ${allowed_suites[$1]:-} ]]; then return 0; fi
 if $list_only; then in_shard && printf '%s\n' "$1"; return; fi
 [[ -z $filter || $1 == *$filter* ]] && all_names+=("$1")
 register_suite "$@"
}

# Frontend code against a fake SDK: menus, settings, input, config, presets, widescreen, clips.
run auto-update bash tests/update/run.sh
run forwarder-cia    bash tests/forwarder/run.sh
run sd-paths bash tests/sd_paths/run.sh
# Local opt-in only. The gate requires every suite in --list to run on every host.
if [[ $filter == casefold ]]; then
	run casefold bash tests/sd_paths/run_casefold.sh bash tests/sd_paths/run.sh
fi
run ps1-save-move bash tests/sd_paths/ps1_move.sh
run ps1-disc-serial bash tests/ps1_disc_serial/run.sh
run gen-tx bash tests/gen_tx/run.sh --quick   # the second-cut pass: tests/gen_tx/run.sh with no argument
run owner-state bash tests/owner_state/check.sh   # the low-level owner readers are used only by the owner-state module
run first-start bash tests/first_start/run.sh   # NES and Game Boy make a first Play's folder behind the loading card
run route-sweep bash tests/route_sweep/run.sh --quick   # full M1+M2 sweep: tests/route_sweep/run.sh --full
run share-room python3 tests/share_room/check.py
run art-smdh24 python3 tests/art/smdh24.py
run looks            bash tests/looks/run.sh
run look-equivalence bash tests/look_equivalence/run.sh
run shelf-input python3 tests/room/input.py
run shelf-preload python3 tests/room/preload.py
run room-spines python3 tests/room/spines.py
run shelf-camera python3 tests/room/camera.py
run room-restore python3 tests/room/restore.py
run room-tv python3 tests/room/tv.py
run room-stops python3 tests/room/stops.py
run room-build-sh bash tests/room/build-sh.sh
run room-missing bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Icore/deps/libretro-common/include tests/room/look.c app/ui/look_theme.c app/ui/theme.c -o "$0/room-look" && "$0/room-look"' "$out"
run room-loaders python3 tests/room/loaders.py
run room-hands-ready python3 tests/room/hands_ready.py
run room-light-wiring python3 tests/room/light-wiring.py
run room-fixes python3 tests/room/fixes.py
run room-top-edge python3 tests/room/topedge.py
run room-lightmap python3 tests/room/lightmap.py
run ui-fit bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/ui_fit/check.c -o "$1/ui-fit" && "$1/ui-fit"' _ "$out"
run bb-text bash tests/bb_text/run.sh
run ui-strings python3 tests/ui_fit/strings.py
run welcome bash -c 'cc -D_GNU_SOURCE -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox -Iapp/ui tests/welcome/check.c app/ui/welcome.c app/ui/whatsnew_model.c -o "$1/welcome" && "$1/welcome"' _ "$out"
run first-run-keys python3 tests/welcome/first_run_keys.py
run ui-sound python3 tests/ui_sound/check.py
run dsp-dump bash tests/dspdump/run.sh
run postcard-text python3 tests/postcards/text_fit.py
run continue-card python3 tests/postcards/continue_card.py
run postcard-board python3 tests/postcards/board_grid.py
run place-cards python3 tests/place_cards/check.py
run card-headers python3 tests/ui_consistency/card_headers.py
run update-lines     python3 tests/ui_fit/update_lines.py
run room-refresh bash -c 'cc -Wall -Wextra -Werror -Iapp/ui tests/room/refresh.c -o "$1/room-refresh" && "$1/room-refresh"' _ "$out"
run room-pace bash -c 'cc -Wall -Wextra -Werror -DHT_TRACE -Itests/room/host -Iinclude/breadbox tests/room/pace.c app/ui/room_pace.c -o "$1/room-pace" && "$1/room-pace"' _ "$out"
run ui-mark bash -c 'python3 tools/ui/mark_masks.py --check && cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/ui_mark/check.c -lm -o "$1/ui-mark" && "$1/ui-mark"' _ "$out"
run ui-paper bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/ui_paper/check.c -lm -o "$1/ui-paper" && "$1/ui-paper"' _ "$out"
run text-baseline bash tests/text_baseline/run.sh
run play-controls    bash tests/play_controls/run.sh
run bottom-dim       bash tests/bottom_dim/run.sh
run play-panel       bash tests/play_panel/run.sh
run ps1-pad          bash tests/ps1_pad/run.sh
run disc-timing      python3 tests/disc_timing/check.py
run disc-thread      python3 tests/disc_timing/thread.py
run ps1-frame-pace  bash tests/ps1_frame_pace/run.sh
run chd-read         bash tests/chd_read/run.sh
run cdrom-seek       sh tests/cdrom_seek/run.sh
run ps1-messages     python3 tests/ps1_messages/check.py
run ps1-save-osd     python3 tests/ps1_messages/osd_saved.py
run ps1-card-close   python3 tests/ps1_card_question/check.py
run parity           bash tests/parity/run.sh
run cheat-lists      bash tests/cheatdb/run.sh
run snes-cheat-dispatch bash tests/snes_cheat_dispatch/run.sh
run data-pack        bash tests/datapack/run.sh
run ps1-cheat-undo   bash tests/ps1_cheat_undo/run.sh
run retro-quicknes   bash tests/retro_host/quicknes.sh
run nes-cart         bash tests/nes_cart/run.sh
run nes-accuracy    bash tests/nes_accuracy/run_host.sh
run nes-fuzz        bash tests/nes_accuracy/run_fuzz.sh
run retro-tooling    python3 tests/retro_host/tooling.py
run retro-host       bash tests/retro_host/run.sh
run shell-guard      python3 tools/architecture/shell-guard.py --strict
run loose-header-guard python3 tools/architecture/loose-header-guard.py --self-test
run ownership-guard  python3 tools/architecture/ownership-guard.py --strict
run include-graph    python3 tests/include_graph/check.py
run ownership-guard-controls python3 tests/ownership/check.py
run system-ui-guard    python3 tools/architecture/system-ui-guard.py
run menu-conformance   python3 tools/architecture/menu-conformance.py
run arch-gates       python3 tests/arch_gates/check.py
run trunk-gate       bash tests/trunk_gate/run.sh
run main-lifecycle python3 tests/main_lifecycle/check.py
run ui-confirm-classes bash tests/ui_confirm/check.sh
run ui-guard bash tests/ui_guard/run.sh
run ui-follow bash tests/ui_follow/run.sh
run docs-current     python3 tests/docs_current/check.py
run build-contract   python3 tests/layout_baseline/build_contract.py
run layout-compare   python3 tests/layout_compare/check.py
run core-literals    python3 tests/layout_core_literals/check.py
run repo-hygiene     python3 tests/repo_hygiene/check.py
run system-interface bash tests/system_iface/run.sh
run system-conformance env BB_EXPERIMENTAL_NES=1 bash tests/system_conformance/run.sh
run gb-blipper         bash tests/gb_blipper/run.sh
run gb-wave            bash tests/gb_wave/run.sh
run gb-palette-lines   bash tests/gb_palette_lines/run.sh
run gb-cart            bash tests/gb_cart/run.sh
run gb-state           env BB_GB_STATE_BUILD="$out/gb-state" bash tests/gb_state/run.sh
run core-blob          bash tests/core_blob/run.sh
run menu-overlay       bash tests/menu_overlay/run.sh
run backup-sheet       bash tests/backup_sheet/run.sh
run arena            bash tests/arena/run.sh
run system-build     python3 tests/system_build/check.py
run layout-budget    python3 tests/layout_budget/check.py
run app-targets      bash tests/app_targets/run.sh
run ui-consistency   python3 tests/ui_consistency/check.py
run ui-wording      python3 tests/ui_consistency/wording.py
run pause-shared     python3 tests/ui_consistency/pause_shared.py
run ps1-continue     python3 tests/save_service/ps1_continue_question.py
run ps1-back         python3 tests/save_service/ps1_back.py
run ui-depth         python3 tests/ui_consistency/depth.py
run ui-list-input    python3 tests/ui_consistency/input.py
run system-3d        bash -c 'cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined tests/system_3d/check.c -o "$0/system-3d" && "$0/system-3d"' "$out"
run psx3d-import bash tests/psx3d_import/run.sh
run save-service bash tests/save_service/run.sh
run save-convert bash tests/save_convert/run.sh
run import_metadata_gba bash tests/import_metadata_gba/run.sh
run save-slots   bash tests/save_slots/run.sh
run doodle bash tests/doodle/run.sh
run notice-store bash tests/notice_store/run.sh
run postcard-delete bash tests/postcard_delete/run.sh
run postcard-open-fast bash tests/postcard_open_fast/run.sh
run slot-map      bash tests/slot_map/run.sh
run log-ring       bash tests/log_ring/run.sh
run system-switch bash tests/system_switch/run.sh
run gba-save-safety  python3 tests/gba_saves/run.py
run gba-backup-bound bash tests/gba_history/run.sh
run gba-runtime      python3 tests/gba/run.py
run gba-speed        bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Isystems/common -Icore/deps/libretro-common/include tests/gba_speed/check.c -o "$0/gba-speed" && "$0/gba-speed"' "$out"
run gb-speed         env BB_GB_SPEED_BUILD="$out/gb-speed" bash tests/gb_speed/run.sh
run gba-presentation python3 tests/gba/presentation.py
run gba-latch       python3 tests/gba/latch.py
run gba-alternation bash -c 'cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -Itests/gba_color/host -Iinclude/breadbox -Icore/deps/libretro-common/include tests/gba/alternation.c systems/gba/gba_phase.c -o "$0/gba-alternation" && "$0/gba-alternation"' "$out"
run gba-upload       bash tests/gba_upload/run.sh
run gba-upload-arm   bash tests/gba_upload/arm.sh
run gba-emit-calls   python3 tests/gba_emit/call_relocations.py
run gba-block        python3 tests/gba_block/run.py
run gba-indexed      bash tests/gba_indexed/run.sh
run gba-journal      bash tests/gba_journal/run.sh
run gba-layers       bash -c 'cc -O2 -std=c11 -Wall -Wextra -Werror tests/gba_layers/check.c -o "$0/gba-layers" && "$0/gba-layers"' "$out"
run gba-bitmap       bash tests/gba_bitmap/run.sh
run gba-bitmap-effects bash tests/gba_bitmap_effects/run.sh
run gba-bitmap-arm  bash tests/gba_bitmap_effects/arm.sh
run gba-brightness   bash tests/gba_brightness/run.sh
run gba-blend        python3 tests/gba_blend/check.py
run gba-sound        bash tests/gba_sound/run.sh
run gba-video-arm    bash tests/gba_video_arm/run.sh
run gba-jit          python3 tests/gba/jit.py
run gba-prefetch     python3 tests/gba/prefetch.py
run gba-vram-smc     python3 tests/gba/vram-smc.py
run gba-ram-stores   python3 tests/gba_dispatch/ram-stores.py
run gba-ctr-jit      python3 tests/gba_dispatch/ctr-arena.py
run gba-ctr-sync     python3 tests/gba_dispatch/ctr-cache-sync.py
run gba-cache-replay python3 tests/gba_dispatch/cache-replay.py
run gba-stable-jit python3 tests/gba_dispatch/stable-jit.py --arm --retain
run gba-dispatch-guard python3 tests/gba_dispatch/dispatch-guard.py
run gba-exit-failure python3 tests/gba_dispatch/exit-failure.py
run gba-range        python3 tests/gba_dispatch/range.py
run gba-range-growth python3 tests/gba_dispatch/range.py --ram-growth
run gba-burst        python3 tests/gba_dispatch/burst.py
run gba-state-timing python3 tests/gba_dispatch/state-timing.py
run gba-scheduler    python3 tests/gba_dispatch/scheduler.py
run gba-self-branch  python3 tests/gba_dispatch/self-branch.py
run gba-imm-split    python3 tests/gba_emit/imm_split.py
run gba-mixer-arm    bash tests/gba_native_mixer/oracle.sh
run gba-mixer-sites  bash -c 'cc -O2 -no-pie -fsanitize=address,undefined -DBB_GBA_MIXER_ARM_HOST -Isystems/gba tests/gba_native_mixer/discovery.c systems/gba/gba_native_mixer.c systems/gba/gba_mixer_switch.c -o "$TMPDIR/gba-mixer-sites" && "$TMPDIR/gba-mixer-sites"'
run gba-sram-timing  python3 tests/gba_dispatch/sram-timing.py
run gba-state-bios python3 tests/gba_state_bios/run.py
run gba-state-exact python3 tests/gba_state_exact/run.py
run card-dim-in     bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -Iinclude/breadbox -Iapp/ui tests/card_dim_in/check.c -o "$0/card-dim-in" && "$0/card-dim-in"' "$out"
run gba-firered-idle bash -c 'cc -O2 -Wall -Wextra -Werror tests/gba_dispatch/firered-idle.c -o "$TMPDIR/firered-idle" && "$TMPDIR/firered-idle"'
run gba-skip-table   python3 tests/gba/skip-table.py
run gba-cpuset       python3 tests/gba_dispatch/cpuset.py
run gba-match       python3 tests/gba_match/check.py
run gba-core-fixes  python3 tests/gba/core-fixes.py
run gba-stereo       bash tests/gba_stereo/run.sh
run gba-stereo-fill  bash tests/gba_stereo_fill/run.sh
run gba-observation  python3 tests/gba/hw1.py
run gba-remote       python3 tests/gba/remote.py
run shared-library   bash tests/bb_library/run.sh
run name-areas       sh tests/bb_names/run.sh
run library-letters  bash tests/library_letters/run.sh
run card-tilt        bash tests/card_tilt/run.sh
run card-slide       bash tests/card_slide/run.sh
run page-turn        bash tests/page_turn/run.sh
run page-turn-faults bash tests/page_turn/faults.sh
run shelf-card       bash tests/shelf_card/run.sh
run gba-cart         bash tests/gba_cart/run.sh
run gba-identity     bash tests/gba_identity/run.sh
run gba-move-settled bash tests/gba_move_settled/run.sh
run gba-legacy bash tests/gba_legacy/run.sh
run gba-state-owner bash tests/save_service/state-owner.sh
run bb-disc          bash tests/bb_disc/run.sh
run shared-index     bash tests/bb_index/run.sh
run setup-work       bash tests/setup_work/run.sh
run bb-formats       bash tests/bb_formats/run.sh
run ui-format        bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/ui_format/check.c -o "$0/ui-format" && "$0/ui-format"' "$out"
run folder-picker    bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/ui_format/folder_peek.c app/ui/folder_peek.c -o "$0/folder-picker" && "$0/folder-picker"' "$out"
run config-reset     bash tests/config_reset/run.sh
run settings-exit    bash tests/settings_exit/run.sh
run controls-rows    bash tests/bb_controls_rows/run.sh
run control-view     bash tests/control_view/run.sh
run bios-choice      bash tests/bb_bios/run.sh
run remote-pause     bash tests/remote_pause/run.sh
run gb-banking       env BB_GB_BANKING_BUILD="$out/gb-banking" bash tests/gb_cart/banking.sh
run gb-lcd           env BB_GB_LCD_BUILD="$out/gb-lcd" bash tests/gb_lcd/run.sh
run gb-div           env BB_GB_DIV_BUILD="$out/gb-div" bash tests/gb_div/run.sh
run gb-irq           env BB_GB_IRQ_BUILD="$out/gb-irq" bash tests/gb_irq/run.sh
run gb-oam           env BB_GB_OAM_BUILD="$out/gb-oam" bash tests/gb_oam/run.sh
run gb-rst           env BB_GB_RST_BUILD="$out/gb-rst" bash tests/gb_rst/run.sh
run gb-stat-vblank  env BB_GB_STAT_VBLANK_BUILD="$out/gb-stat-vblank" bash tests/gb_stat_vblank/run.sh
run gb-halt          env BB_GB_HALT_BUILD="$out/gb-halt" bash tests/gb_halt/run.sh
run gb-host          env BB_GB_HOST_BUILD="$out/gb-host" bash tests/gb_host/run.sh
run gb-palette       bash tests/gb_palette/run.sh
run gb-layer3d-off   bash tests/gb_layer3d_off/run.sh
run gb-stat-oam-edge bash tests/gb_stat_oam_edge/run.sh
run gb-cgb-pcm       bash tests/gb_pcm/run.sh
run credits          python3 tests/bb_credits/check.py
run gb-covers        python3 tests/gb_covers/run.py
run gba-covers       bash tests/gba_covers/run.sh
run gba-library      python3 tests/gba_library/run.py
run frontend-ui      env PSX3D_MOCKUPS="$out/mockups" bash tests/app/host/run.sh
run theme-scenes     python3 tests/themes/run.py
run theme-values     python3 tests/themes/values.py
run theme-engine     bash tests/themes/run.sh
run shelf-carton     bash -c 'cc -std=c11 -Wall -Wextra -Werror tests/shelf_carton/check.c -lm -o "$0/shelf-carton" && "$0/shelf-carton"' "$out"
run shelf            bash tests/shelf/run.sh
run shelf-scene-live bash tests/shelf_scene_live/run.sh
run box-fallback     bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox tests/shelf/box_fallback.c app/ui/box_fallback.c -o "$0/box-fallback" && "$0/box-fallback"' "$out"
run shelf-frame      bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Itests/app/host tests/shelf_frame/check.c app/ui/shelf_frame.c app/ui/room_bbr.c app/ui/hands.c -lm -o "$0/shelf-frame" && "$0/shelf-frame"' "$out"
run cue-tracks       sh tests/cue_tracks/run.sh
run scene-batch      bash tests/scene_batch/run.sh
run room-light       bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/light.c app/ui/room_light.c app/ui/room_bbr.c -lm -o "$0/room-light" && "$0/room-light"' "$out"
run room-steam       bash -c 'cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/room/steam.c -o "$0/room-steam" && "$0/room-steam"' "$out"
run room             bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/check.c app/ui/home_view.c app/ui/room_bbr.c -lm -o "$0/room" && "$0/room" && python3 tests/room/transition.py && python3 tests/room/swap-sites.py && python3 tests/room/box-light.py' "$out"
run room-walls       bash -c '
  cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/walls.c app/ui/room_board.c app/ui/room_bbr.c -lm -o "$0/room-walls" && "$0/room-walls"
  python3 - "$0/room_board_scan.inc" <<'\''PY'\''
from pathlib import Path; import sys
s = Path("app/ui/room_walls_scan.c").read_text()
start = s.index("typedef struct {\n#if BB_PS1_FOLDERS")
Path(sys.argv[1]).write_text(s[start:])
PY
  cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$0" -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/board_stop.c app/ui/room_board.c app/ui/room_bbr.c app/ui/safefile.c -Wl,--wrap=fopen -lm -o "$0/room-board-stop" && "$0/room-board-stop"
' "$out"
run room-depth       bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/depth.c app/ui/room_board.c app/ui/room_bbr.c -lm -o "$0/room-depth" && "$0/room-depth"' "$out"
run hands            bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/hands.c app/ui/hands.c -lm -o "$0/hands" && "$0/hands" && python3 tests/room/hands-sleeve.py' "$out"
run hands-stale      bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/hands_stale_track.c app/ui/hands.c -lm -o "$0/hands-stale" && "$0/hands-stale"' "$out"
run turn-loop        bash -c 'cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/room/turn_loop.c app/ui/hands.c -lm -o "$0/turn-loop" && "$0/turn-loop"' "$out"
run gba-color        bash tests/gba_color/run.sh
run settings-b       bash tests/settings_b/run.sh
run ps1-gamecfg      bash tests/ps1_gamecfg/run.sh
run settings-ui      env PSX3D_SETTINGS_OUTPUT="$out/settings" python3 tests/settings/run.py
run settings-spec    env SPEC_DUMP="$out/settings-menu.tsv" bash tests/settings/spec.sh
run renderer-config  bash tests/renderer_config.sh
run widescreen       bash tests/widescreen/run.sh
run presets          bash tests/presets/run.sh
run data-pack-runtime bash tests/app/datapack/run.sh
run heap-split      bash -c 'cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Iinclude/breadbox tests/heap_split/check.c -o "$0/heap-split" && "$0/heap-split"' "$out"
run memory-budgets  python3 tests/memory_budgets/check.py
run statsview        bash -c 'cc -std=c99 -Wall -Wno-unused-parameter -Wno-unused-function -fsanitize=address,undefined -g -Itests/app/host/skip -Iinclude/breadbox tests/statsview/check.c -o "$0/statsview" && "$0/statsview" > /dev/null' "$out"
run stereo-flat     bash -c 'cc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/stereo/flat.c systems/ps1/gpustereo_core.c -lm -o "$0/stereo-flat" && "$0/stereo-flat"' "$out"
run stereo-exact    bash -c 'cc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -g -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/stereo/exact.c systems/ps1/gpustereo_core.c -lm -o "$0/stereo-exact" && "$0/stereo-exact"' "$out"
run audio-resampler  bash -c 'cc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -g tests/audio_resample_test.c platform/3ds/audio_resample.c platform/3ds/audio_tsm.c -lm -o "$0/audio-resampler" && "$0/audio-resampler"' "$out"
run audio-capture    bash -c 'cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-format -Wno-pointer-to-int-cast -fsanitize=address,undefined -g -Itests/app/host/skip -Iinclude/breadbox -Iplatform/3ds tests/audio_capture/check.c platform/3ds/audio_resample.c platform/3ds/audio_tsm.c -lm -o "$0/audio-capture" && "$0/audio-capture"' "$out"
run audio-reserve    bash -c 'cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-format -Wno-pointer-to-int-cast -fsanitize=address,undefined -g -Itests/app/host/skip -Iinclude/breadbox -Iplatform/3ds tests/audio_reserve/check.c platform/3ds/audio_resample.c platform/3ds/audio_tsm.c -lm -o "$0/audio-reserve" && "$0/audio-reserve"' "$out"
run oldmode-switch  bash -c 'cc -Wall -Wextra -Werror -Iinclude/breadbox tests/oldmode/check.c platform/3ds/bb_oldmode.c -o "$0/oldmode-switch" && "$0/oldmode-switch"' "$out"
run gpu-movie-conversion-host bash tests/mdec/run.sh host
run gpu-movie-conversion-arm  bash tests/mdec/run.sh arm
run vram-rows        bash tests/vram_rows/run.sh
run gpu-movie-uploads bash -c 'cc -std=gnu11 -O1 -Wall -Wextra -fsanitize=address,undefined -fno-strict-aliasing -fno-pie -no-pie -g -DGPU_PICA -Iinclude/breadbox -Isystems/ps1 -Icore -Icore/include tests/movie/check.c -o "$0/gpu-movie-uploads" && "$0/gpu-movie-uploads"' "$out"
run gpu-movie-session bash tests/movie/session.sh
run gte-flagless     bash tests/gte_flagless/run.sh
run gte-dpcs         bash tests/gte_dpcs/run.sh
run input-replay     env BUILD_DIR="$out/clips" bash tools/input-replay/check.sh
run frameskip        bash tools/frameskip/check.sh
# Developer server/updater protocol and the cover downloader worker.
run dev-server       bash tests/app/dev/run.sh
run sd-throughput    bash tests/sd_bench/run.sh
run covers           bash tests/app/covers/run.sh
run covers-formats   bash tests/covers_formats/run.sh
run nes-logo         bash tests/nes_logo/run.sh
run boxart           bash tests/app/boxart/run.sh
run library          bash tests/app/library/run.sh
run save-safety      bash tests/app/save/run.sh
run save-names       bash tests/app/saveid/run.sh
run c3d-abi          bash tests/c3d_abi/run.sh
run covers-worker    python3 tests/app/covers/worker.py
run covers-network   python3 tests/app/covers/worker.py --network
run launch-wait      bash tests/app/covers/launch.sh
run covers-rebuild   bash tests/app/covers/rebuild.sh
run covers-lifetime  bash tests/app/covers/lifetime.sh
run covers-lanes     bash tests/app/covers/lanes.sh
run covers-wait      bash tests/app/covers/wait.sh
run covers-priority  bash tests/app/covers/fg.sh
run covers-match     python3 tests/app/covers/match.py
run core-microtests bash tests/core/run.sh
run whats-new       python3 tests/whatsnew/check.py
run title-version   python3 tests/title_version/check.py
run app-version     python3 tests/app_version/check.py
# Core/renderer/video code extracted from the sources and run on the host.
run video-scanout    python3 tests/app/vout/check.py
run boot-scanout     bash tests/app/boot_scanout/run.sh
run display-fit      bash tests/app/display/run.sh
run video-teardown   python3 tools/frontend-overhead/library_check.py
run pica-atlas       bash tests/pica_atlas/run.sh
run pica-decode      bash tests/pica_decode/run.sh
run pica-pack        bash tests/pica_pack/run.sh
run gpu-skipped-fill bash -c 'cc -O2 -std=gnu11 -DUSE_ASYNC_GPU -ffunction-sections -fdata-sections -Wl,--gc-sections -Icore/include -Icore/deps/libretro-common/include tests/core/skipped_fill.c -o "$0/skipped-fill" && "$0/skipped-fill"' "$out"
run gpu-reference    env BUILD_DIR="$out/gpu" bash tools/gpu-compare/regress.sh
run pica-layout      env PICA_LAYOUT_CHECK_OUT="$out/pica-layout" bash tools/pica-layout/check.sh
run host-runner      python3 tests/host_runner/check.py
run tier1-select     python3 tests/tier1_select/check.py
run build-objdirs    python3 tests/build_objdirs/check.py

$list_only && exit 0

build_exec_order
if (( jobs == 1 )); then
	finish_serial
else
	finish_parallel
	for ((i=0; i<${#suite_names[@]}; i++)); do
		[[ -f "$out/.parallel/$i.result" ]] || continue
		name=${suite_names[$i]}
		read -r rc _ < "$out/.parallel/$i.result"
		if [[ $rc == 77 ]]; then
			cat "$out/$name.log"
		elif [[ $rc != 0 ]]; then
			tail -n 40 "$out/$name.log" | sed 's/^/     | /'
		fi
	done
fi

echo
# a shard, custom suites-file, or fail-fast early stop is not a complete run either
incomplete="$filter${HOST_TEST_SHARD:+ shard $HOST_TEST_SHARD}${suites_file:+ suites-file}$($stopped_early && echo ' fail-fast')"
python3 - "$out/summary.json" "$passed" "${#failed[@]}" "${#skipped[@]}" "$incomplete" "${all_names[@]}" <<'PYCODE'
import json, sys
with open(sys.argv[1], 'w') as f:
 json.dump(dict(passed=int(sys.argv[2]), failed=int(sys.argv[3]), skipped=int(sys.argv[4]),
                complete=not sys.argv[5], suites=sys.argv[6:]), f)
PYCODE
if $stopped_early; then
	echo "$passed passed, ${#failed[@]} failed, ${#skipped[@]} skipped, $cancelled cancelled (stopped at first failure; rerun with --keep-going for the full list) (logs: $out)"
else
	echo "$passed passed, ${#failed[@]} failed, ${#skipped[@]} skipped (logs: $out)"
fi
(( passed + ${#failed[@]} + ${#skipped[@]} )) || { echo "no host test group matches '$filter'" >&2; exit 2; }
if [[ ${#failed[@]} -ne 0 ]]; then
	printf 'failed:'
	for name in "${failed[@]}"; do printf ' %s (%s/%s.log)' "$name" "$out" "$name"; done
	printf '\n'
	exit 1
fi

if (( ${#skipped[@]} )) && [[ $filter != casefold ]]; then
 echo "skipped suites fail this run: ${skipped[*]}" >&2
 exit 1
fi
