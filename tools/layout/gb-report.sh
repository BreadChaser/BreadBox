#!/usr/bin/env bash
# tools/layout/gb-report.sh [OUT]: Game Boy is on by default (apps/breadbox.mk); build the tree once more without it
# (BB_EXPERIMENTAL_GB=0) and hold both to the same layout: the Game Boy core is a loadable image
# (docs/dev/loadable-core.md), so every one of the 55 pins, the hot table and the fixed windows hold in both
# (check-data-pins.py), every PlayStation, library, frame-code and GBA code word of the default build equals the
# Game Boy-off build's or is explained (gap contents, calls and pointers to moved frontend symbols: config-report.py
# --require --maps), the default build has its core image in RomFS and the other has none. Then rebuild the default
# configuration and check that it is the same executable again (its log is build-on.log, for the gb_on gap budget).
# Any of these failing fails the run.
# Usage (after make, in the pinned container): bash tools/layout/gb-report.sh [OUT]
set -euo pipefail
cd "$(dirname "$0")/../.."
out=${1:-artifacts/gb-layout}
jobs=${BB_BUILD_JOBS:-3}
elf=build/3ds/BreadBox.elf
mkdir -p "$out"
[[ -f $elf ]] || { echo "gb-report: $elf missing (run make)" >&2; exit 2; }
[[ -f assets/romfs/cores/gb.bin ]] || { echo 'gb-report: the default build has no Game Boy core image in RomFS' >&2; exit 1; }
map=build/3ds/build-breadbox/.map
cp "$elf" "$out/on.elf"
cp "$map" "$out/on.map"
cp assets/romfs/cores/gb.bin "$out/gb.bin"
python3 -I tools/build/elf-identity.py "$elf" > "$out/on.identity"
status=0
if make -j"$jobs" BB_EXPERIMENTAL_GB=0 > "$out/build-off.log" 2>&1; then
	cp "$elf" "$out/off.elf"
	cp "$map" "$out/off.map"
	[[ ! -e assets/romfs/cores/gb.bin ]] || { echo 'gb-report: the Game Boy-off build kept the Game Boy core image' >&2; status=1; }
	python3 tools/layout/check-data-pins.py "$out/off.elf" || status=1
	python3 tools/layout/check-data-pins.py "$out/on.elf" || status=1
	python3 tools/layout/config-report.py --require --maps "$out/off.map" "$out/on.map" "$out/off.elf" "$out/on.elf" 'Game Boy on' | tee "$out/report.txt" ||
		status=1
else
	echo "gb-report: the Game Boy-off build failed (log $out/build-off.log):"
	tail -15 "$out/build-off.log"
	status=1
fi
make -j"$jobs" > "$out/build-on.log" 2>&1 || { tail -20 "$out/build-on.log" >&2; exit 1; }
grep '^core gb:' "$out/build-on.log" || true
python3 -I tools/build/elf-identity.py "$elf" > "$out/on-again.identity"
cmp -s "$out/on.identity" "$out/on-again.identity" ||
	{ echo 'gb-report: the default rebuild after the Game Boy-off build is not the same executable' >&2; exit 1; }
cmp -s assets/romfs/cores/gb.bin "$out/gb.bin" ||
	{ echo 'gb-report: the default rebuild made another Game Boy core image' >&2; exit 1; }
echo 'gb-report: default build restored (same executable, same core image)'
exit $status
