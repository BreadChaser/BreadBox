#!/usr/bin/env bash
# tools/layout/check.sh: proves that frontend changes cannot move the emulator core
# (build/3ds/core-first.ld). Builds the frontend in a temporary copy against the already
# built core: as is; then with marked code, constants, data and late zeroed state that fill
# GAP_FILL percent (default 75) of the gap room the as-is build has free, so the packer is proven
# under load whatever room is left; the same plus a libm call; and once over-filled with code,
# which must fail with the packer's message. The as-is build's free room is checked against the
# recorded budget (tools/layout/gap-budget.json, gap_budget.py).
# tools/layout/compare.py then checks every core symbol and core code word.
# Usage: source the host tooling environment; make; bash tools/layout/check.sh [--pins FILE] [keep-dir]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
copy_inputs() {
	local dest=$1
	mkdir -p "$dest"
	# Copy the complete build-tool and app directories so recursive Makefiles
	# and script imports get the same inputs as the shipping tree.
	tar -C "$ROOT" --exclude='build/3ds/build-breadbox*' --exclude=build/3ds/.active-cfg --exclude='build/3ds/BreadBox.*' \
		--exclude=assets/romfs/gfx --exclude=assets/romfs/modules \
		--exclude=assets/romfs/overlays -cf - Makefile app platform include assets build/3ds \
		psx3d/vendor apps systems modules overlays images tools \
		tests/forwarder/stub_acl.py | tar -C "$dest" -xf -
}
if [[ ${1:-} == --copy-inputs ]]; then
	copy_inputs "${2:?fixture directory required}"
	exit
fi

pins=()
if [[ ${1:-} == --pins ]]; then
  pins=(--pins "$(realpath "${2:?candidate data pins required}")")
  shift 2
fi
[ -f "$ROOT/core/pcsx_rearmed_libretro_ctr.a" ] || { echo "build the core first (make)"; exit 2; }
name=BreadBox
objdir=build-breadbox
WORK=${1:-$(mktemp -d "${TMPDIR:-/tmp}/psx3d-layout.XXXXXX")}
mkdir -p "$WORK"
if [[ $# -eq 0 ]]; then
  trap 'rm -rf "$WORK"' EXIT
fi
# These pairs use this candidate as their baseline, not baseline.json's release.
# No deliberate changes are permitted in the growth stress comparisons.
printf '{"functions":{}}\n' > "$WORK/candidate-acceptance.json"
export ACCEPTED_CHANGES="$WORK/candidate-acceptance.json"

build() { # build <name> [extra C source] [shrink]: fixture builds run with the link's gap alarm off;
	# shrink moves 12 KiB of the frontend's zeroed state out of its window (shrink_fixture.py)
	local dir=$WORK/$1 alarm=1
	[ -z "${2:-}" ] || alarm=0
	rm -rf "$dir"; mkdir -p "$dir"
	copy_inputs "$dir"
	# Regenerate textures in the probe, but use the same release notes as the shipping app.
	mkdir -p "$dir/assets/romfs/gfx"
	cp "$ROOT/assets/romfs/gfx/whatsnew.txt" "$dir/assets/romfs/gfx/"
	ln -s "$ROOT/core" "$dir/core"
	# BreadBox's generated linker profile and namespaced blob are prepared by
	# the root build; share that read-only input for these frontend-only links.
	ln -s "$ROOT/gba-core" "$dir/gba-core"
	# VPATH searches this directory for generated host glue. Exposing the
	# core's intermediate video.o/input.o also makes make skip the frontend
	# objects with those basenames. Share only final/generated link inputs.
	mkdir -p "$dir/build"
	cp -as "$ROOT/build/systems" "$dir/build/systems"
	find "$dir/build/systems" -type l -name '*.o' ! -name '*_core_blob.o' -delete
	# The grown file links first (build/3ds/link-order.txt), in front of every frontend object.
	if [ "${3:-}" = shrink ]; then
		python3 "$ROOT/tools/layout/shrink_fixture.py" "$WORK/base/build/3ds/$name.elf" \
			"$(ls "$WORK"/base/build/3ds/$objdir/*.map "$WORK"/base/build/3ds/$objdir/.map 2>/dev/null | head -1)" \
			"$dir/build/3ds/core-first-breadbox.ld" 12288 >&2 || exit 2
	fi
	[ -z "${2:-}" ] || { printf '%s\n' "$2" > "$dir/app/ui/aaa_layout_grow.c"; sed -i '0,/^[a-z0-9_]*\.c$/s//aaa_layout_grow.c\n&/' "$dir/build/3ds/link-order.txt"; }
	BB_GAP_ALARM=$alarm make -s -j"${BB_BUILD_JOBS:-3}" -C "$dir/build/3ds" > "$dir/build.log" 2>&1 || { tail -20 "$dir/build.log" >&2; exit 2; }
	echo "$dir/build/3ds/$name.elf"
}

grow_source() { # grow_source PIECES CONSTS DATA LATE STRINGS [extra statement]
	# PIECES 256-byte functions, CONSTS 512-byte constant tables, DATA 256-byte initialized arrays,
	# LATE bytes of late zeroed state, STRINGS string literals (in a BB_MENU_OBJECT file).
	local pieces=$1 consts=$2 data=$3 late=$4 strings=$5 i
	echo '// Layout check only: makes the frontend bigger; never shipped.'
	echo '#include "cold_code.h"'
	for ((i=0; i<consts; i++)); do echo "BB_MENU_CONST const char layout_const_$i[512] = { 1 };"; done
	for ((i=0; i<data; i++)); do echo "BB_MENU_DATA char layout_data_$i[256] = { 1 };"; done
	echo "BB_LATE_BSS char layout_grow_bss[$late];"
	# An unmarked file of menu code: its strings and zeroed state would overflow their fixed windows.
	echo 'BB_MENU_OBJECT;'
	echo 'static char layout_menu_state[64];'
	echo 'static int layout_menu_count = 7;'
	echo '__attribute__((noinline)) const char *layout_menu_text(int i)'
	echo '{'
	for ((i=0; i<strings; i++)); do
		printf '\tif (i == %d) return "layout check menu text line %d, long enough to fill the constants window quickly.";\n' "$i" "$i"
	done
	echo '	layout_menu_state[i & 63] = (char)layout_menu_count++;'
	echo '	return layout_menu_state;'
	echo '}'
	# The ARM compiler ignores the C retain attribute. Use the assembler
	# section flag so ld keeps the full unused payload under --gc-sections.
	for ((i=0; i<pieces; i++)); do
		# Never a bare number: BB_MENU_CODE names its section ".bb_menu.text.<__COUNTER__>", and with 116 constants and
		# data before it the constructor below was ".bb_menu.text.116", the name of piece 16 (one section counted once by
		# the packer, linked twice).
		printf '__asm__(".pushsection .bb_menu.text.grow_%d,\\"axR\\",%%progbits\\n.balign 4\\n"' "$i"
		printf '".global layout_text_%d\\n.type layout_text_%d,%%function\\nlayout_text_%d:\\n"' "$i" "$i" "$i"
		printf '".fill 63,4,0xe1a00000\\n.word 0xe12fff1e\\n.size layout_text_%d, . - layout_text_%d\\n.popsection");\n' "$i" "$i"
	done
	echo 'BB_MENU_CODE __attribute__((constructor)) static void layout_grow(void)'
	echo '{'
	echo '	__asm__ volatile("" :: "r"(layout_menu_text(layout_grow_bss[1])), "r"(layout_grow_bss));'
	for ((i=0; i<consts; i++)); do echo "	__asm__ volatile(\"\" :: \"r\"(layout_const_$i));"; done
	for ((i=0; i<data; i++)); do echo "	__asm__ volatile(\"\" :: \"r\"(layout_data_$i));"; done
	echo "	${6:-}"
	echo '}'
}

cd "$ROOT"
# The growth fixture proves the shipping profile (ps1 + gba; a Game Boy build has it too, its core is loadable).
# A tree configured with NES has no fixed windows.
if grep -q -E '\.sys\.exec\.nes ' "$ROOT/build/3ds/core-first-breadbox.ld"; then
	echo "SKIP layout growth check: this tree was last built with NES on;"
	echo "     rebuild with plain make for the shipping layout, or see tools/layout/gb-report.sh"
	exit 0
fi
base=$(build base)
status=0
# The candidate's own gap room against the record: a draw must be recorded (tools/layout/gap-budget.json).
python3 "$ROOT/tools/layout/gap_budget.py" check shipping "$WORK/base/build.log" || status=1
# The fixture is sized from what the candidate has free (gap_budget.py fixture).
sizes=$(python3 "$ROOT/tools/layout/gap_budget.py" fixture "$WORK/base/build.log" "${GAP_FILL:-75}") || exit 2
read -r pieces consts data late strings over <<< "$sizes"
echo "growth fixture (${GAP_FILL:-75}% of the free gap room): $pieces x 256 B code, $consts x 512 B constants," \
	"$data x 256 B data, $late B late zeroed, $strings strings"
fixture() { grow_source "$pieces" "$consts" "$data" "$late" "$strings" "${1:-}"; }
grown=$(build grown "$(fixture)")
libm=$(build libm "$(fixture '{ extern float layout_copy_sign(float, float) __asm__("copysignf"); layout_grow_bss[2] = (char)layout_copy_sign(layout_grow_bss[3], layout_grow_bss[4]); }')")

size() { /opt/devkitpro/devkitARM/bin/arm-none-eabi-size -A "$1" | awk '$1 ~ /^\.(text|rodata.frontend|data|bss)$/ {printf "%s %d  ", $1, $2}'; }
echo "base:  $(size "$base")"
echo "grown: $(size "$grown")"
NM=/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm
for elf in "$grown" "$libm"; do
	if ! "$NM" --defined-only -S "$elf" | awk -v want="$pieces" '$NF ~ /^layout_text_[0-9]+$/ && $2 == "00000100" {n++} END {exit n!=want}'; then
		echo "FAIL $elf must contain the $pieces linked 256-byte fixture functions" >&2
		status=1
	fi
done
if "$NM" --defined-only "$base" | awk '$NF == "copysignf" {found=1} END {exit !found}' ||
   ! "$NM" --defined-only "$libm" | awk '$NF == "copysignf" {found=1} END {exit !found}'; then
	echo 'FAIL growth fixture must link a new library routine' >&2
	status=1
fi
python3 "$ROOT/tools/layout/check-data-pins.py" "${pins[@]}" "$base" "$grown" "$libm" || status=1
python3 "$ROOT/tools/layout/check-menu-overlays.py" "${pins[@]}" --reference "$base" "$grown" || status=1
echo "== frontend grown (code, constants, data, bss)"
python3 "$ROOT/tools/layout/compare.py" --exact-core-data --frontend-objects "$WORK/base/build/3ds/$objdir" "$base" "$grown" || status=1
python3 "$ROOT/tools/layout/check-pinned.py" "$base" "$grown" "$WORK/grown/build/3ds/$objdir" || status=1
echo "== frontend grown and a new libm function linked (libraries may move, the core may not)"
python3 "$ROOT/tools/layout/compare.py" --allow-lib-moves --exact-core-data --frontend-objects "$WORK/base/build/3ds/$objdir" "$base" "$libm" || status=1
python3 "$ROOT/tools/layout/check-pinned.py" "$base" "$libm" "$WORK/libm/build/3ds/$objdir" || status=1
python3 "$ROOT/tools/layout/check-system-pinned.py" "$base" "$grown" "$WORK/grown/build/3ds/$objdir" || status=1
python3 "$ROOT/tools/layout/check-system-pinned.py" "$base" "$libm" "$WORK/libm/build/3ds/$objdir" || status=1
echo "== frontend zeroed state 12 KiB smaller (the window pads before the TLS block: nothing after it moves)"
shrunk=$(build shrunk "" shrink)
python3 "$ROOT/tools/layout/check-data-pins.py" "${pins[@]}" "$shrunk" || status=1
python3 "$ROOT/tools/layout/compare.py" --exact-core-data --frontend-objects "$WORK/base/build/3ds/$objdir" "$base" "$shrunk" || status=1
python3 "$ROOT/tools/layout/check-pinned.py" "$base" "$shrunk" "$WORK/shrunk/build/3ds/$objdir" || status=1
python3 "$ROOT/tools/layout/shrink_fixture.py" --check "$base" "$shrunk" || status=1
# Over-filled: more code than the gaps hold must stop the link with the packer's message (never move a pin).
printf '%s\n' "$(grow_source "$over" 0 0 16 4)" > "$WORK/grown/app/ui/aaa_layout_grow.c"
if BB_GAP_ALARM=0 make -s -j"${BB_BUILD_JOBS:-3}" -C "$WORK/grown/build/3ds" > "$WORK/grown/over.log" 2>&1; then
	echo "FAIL $over fixture functions (more than the free gap room) linked: the packer must refuse them" >&2
	status=1
elif ! grep -q 'largest remaining text slot' "$WORK/grown/over.log"; then
	echo 'FAIL the over-filled link failed without the packer message:' >&2; tail -5 "$WORK/grown/over.log" >&2
	status=1
else
	echo "over-filled fixture ($over x 256 B code) refused by the packer, as it must be"
fi
# Grown past the zeroed-state window by an unmarked variable: the link must stop and name it.
printf '%s\n' '// Layout check only.' 'char layout_zeroed_overflow[1048576];' \
	'__attribute__((constructor)) static void layout_overflow(void) { __asm__ volatile("" :: "r"(layout_zeroed_overflow)); }' \
	> "$WORK/grown/app/ui/aaa_layout_grow.c"
if BB_GAP_ALARM=0 make -s -j"${BB_BUILD_JOBS:-3}" -C "$WORK/grown/build/3ds" > "$WORK/grown/overflow.log" 2>&1; then
	echo 'FAIL a 1 MiB unmarked zeroed variable linked: the zeroed-state window must stop it' >&2
	status=1
elif ! grep -q 'fixed layout window bss' "$WORK/grown/overflow.log" || ! grep -q 'layout_zeroed_overflow' "$WORK/grown/overflow.log"; then
	echo 'FAIL the zeroed-state overflow did not stop with the window message naming the variable:' >&2
	tail -8 "$WORK/grown/overflow.log" >&2
	status=1
else
	echo 'zeroed-state window overflow refused, naming layout_zeroed_overflow, as it must be'
fi

# Grown past the initialized-data window by an unmarked initialized variable: the link must stop and name the window.
printf '%s\n' '// Layout check only.' 'int layout_sysdata_overflow[262144] = {1};' \
	'__attribute__((constructor)) static void layout_overflow(void) { __asm__ volatile("" :: "r"(layout_sysdata_overflow)); }' \
	> "$WORK/grown/app/ui/aaa_layout_grow.c"
if BB_GAP_ALARM=0 make -s -j"${BB_BUILD_JOBS:-3}" -C "$WORK/grown/build/3ds" > "$WORK/grown/overflow-data.log" 2>&1; then
	echo 'FAIL a 1 MiB unmarked initialized variable linked: the initialized-data window must stop it' >&2
	status=1
elif ! grep -q 'fixed layout window sysdata' "$WORK/grown/overflow-data.log" || ! grep -q 'layout_sysdata_overflow' "$WORK/grown/overflow-data.log"; then
	echo 'FAIL the initialized-data overflow did not stop with the sysdata window message naming the variable:' >&2
	tail -8 "$WORK/grown/overflow-data.log" >&2
	status=1
else
	echo 'initialized-data window overflow refused, naming layout_sysdata_overflow, as it must be'
fi

exit $status
