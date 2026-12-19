#!/usr/bin/env bash
# Host check: damaged save states and broken cartridge headers must never write out of
# bounds or hang. Builds the core with AddressSanitizer/UBSan; every mapper gets a
# cartridge, a few thousand mutated states and a few thousand mutated headers.
# NES_FUZZ_STATES / NES_FUZZ_HEADERS set the counts per cartridge (defaults are the quick gate size).
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/bb-nes-fuzz.XXXXXX")
export BB_NES_SAN="-fsanitize=address,undefined -fno-sanitize=alignment,bool -fno-sanitize-recover=undefined -g"
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
bash tests/nes_accuracy/build-host.sh systems/nes/core "$out" >"$out/build.log" 2>&1 || { tail -20 "$out/build.log"; exit 1; }
mappers=$(ls systems/nes/core/nes_emu/mappers/mapper*.hpp | sed 's/.*mapper0*\([0-9]*\)\.hpp/\1/; s/^$/0/')
for m in $mappers; do
	python3 systems/nes/tests/make-rom.py "$out/m.nes" "mapper-$m"
	NES_RUNNER_FUZZ=hostile "$out/runner" "$out/quicknes.so" "$out/m.nes" 1 2>"$out/err" >"$out/res" \
		|| { echo "mapper $m: a damaged state was accepted or broke the core"; grep -v '^Could not' "$out/err" | head -20; cat "$out/res"; exit 1; }
	NES_RUNNER_FUZZ="state:${NES_FUZZ_STATES:-3000}" "$out/runner" "$out/quicknes.so" "$out/m.nes" 1 2>"$out/err" >"$out/res" \
		|| { echo "mapper $m: state fuzz failed"; grep -v '^Could not' "$out/err" | head -20; exit 1; }
	NES_RUNNER_FUZZ="header:${NES_FUZZ_HEADERS:-1500}" "$out/runner" "$out/quicknes.so" "$out/m.nes" 1 2>"$out/err" >"$out/res" \
		|| { echo "mapper $m: header fuzz failed"; grep -v '^Could not' "$out/err" | head -20; exit 1; }
done
echo "NES state and header fuzz: PASS ($(echo $mappers | wc -w) mappers)"
# Reuse this instrumented build for the state replay, audio, IRQ and cheat checks.
python3 tests/nes_accuracy/test_runner.py "$out/runner" "$out/quicknes.so"
