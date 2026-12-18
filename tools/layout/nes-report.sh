#!/usr/bin/env bash
# NES is on by default (apps/breadbox.mk); compare the default build (GB + NES) against NES-off and NES-only.
# Run in the pinned build container after make. An optional argument selects the output folder.
set -euo pipefail
cd "$(dirname "$0")/../.."
unset BB_EXPERIMENTAL_NES BB_EXPERIMENTAL_GB
out=${1:-artifacts/nes-layout}
jobs=${BB_BUILD_JOBS:-3}
elf=build/3ds/BreadBox.elf
map=build/3ds/build-breadbox/.map
mkdir -p "$out"
[[ -f $elf ]] || { echo "nes-report: $elf missing (run make)" >&2; exit 2; }
[[ -s assets/romfs/cores/nes.bin && -s assets/romfs/cores/gb.bin ]] ||
	{ echo 'nes-report: the default build is missing a loadable core image in RomFS' >&2; exit 1; }
cp "$elf" "$out/on.elf"
cp "$map" "$out/on.map"
cp assets/romfs/cores/nes.bin "$out/nes.bin"
cp assets/romfs/cores/gb.bin "$out/gb.bin"
python3 -I tools/build/elf-identity.py "$elf" > "$out/on.identity"

build_variant() {
 local variant=$1
 shift
 make -j"$jobs" "$@" > "$out/build-$variant.log" 2>&1 ||
  { tail -40 "$out/build-$variant.log" >&2; return 1; }
 cp "$elf" "$out/$variant.elf"
 cp "$map" "$out/$variant.map"
 python3 tools/layout/check-data-pins.py "$out/$variant.elf"
}

build_variant off BB_EXPERIMENTAL_NES=0 BB_EXPERIMENTAL_GB=1
[[ ! -e assets/romfs/cores/nes.bin && -s assets/romfs/cores/gb.bin ]]
python3 tools/layout/config-report.py --require --maps "$out/off.map" "$out/on.map" \
 "$out/off.elf" "$out/on.elf" 'NES enabled' | tee "$out/report.txt"
build_variant nes-only BB_EXPERIMENTAL_NES=1 BB_EXPERIMENTAL_GB=0
[[ -s assets/romfs/cores/nes.bin && ! -e assets/romfs/cores/gb.bin ]]
build_variant on
[[ -s assets/romfs/cores/nes.bin && -s assets/romfs/cores/gb.bin ]]
grep '^core nes:' "$out/build-on.log"
python3 -I tools/build/elf-identity.py "$elf" > "$out/on-again.identity"
diff -u "$out/on.identity" "$out/on-again.identity"
cmp -s assets/romfs/cores/nes.bin "$out/nes.bin" ||
	{ echo 'nes-report: the default rebuild made another NES core image' >&2; exit 1; }
cmp -s assets/romfs/cores/gb.bin "$out/gb.bin" ||
	{ echo 'nes-report: the default rebuild made another Game Boy core image' >&2; exit 1; }
python3 tools/layout/gap_budget.py check nes_on "$out/build-on.log"
echo 'nes-report: default build restored (same executable, same core images)'
