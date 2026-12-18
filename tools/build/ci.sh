#!/usr/bin/env bash
# What CI runs, inside the pinned container (see .github/workflows/build.yml):
#
#   tools/build/container.sh bash tools/build/ci.sh [toolchain|gates|build|baseline|layout|host-tests|all]
#
#   toolchain   the installed devkitPro packages match tools/build/toolchain.lock
#   gates       size gate and the source-text and UI_METRIC ratchets (tools/architecture; see docs/building.md)
#   build       3DSX, ELF and CIA, plus the identity record (section hashes, CXI hash)
#   layout      tools/layout/check.sh (a grown frontend must not move the emulator core) and
#               baseline-check.sh (frame code and core match the accepted build); then a report of
#               the Game Boy-off build held to this build's layout (gb-report.sh: pins, windows, core words);
#               and this tree with each test-hook patch linked flag-off and flag-on (hooks-link.sh;
#               skipped unless BB_TEST_HOOKS names the patches); then the loose layout (BB_NEW_GAME_FOLDERS=0)
#               through the same checks (loose_layout)
#   baseline    required public reference comparison (optional candidate ELF argument)
#   layout-only a fresh link plus the layout checks, the gap budget and hooks-link.sh only
#               (merge-to-trunk.sh --rebased)
#   host-tests  tools/build/host-tests.sh: every check that needs no ROM, BIOS or console
#   host-tests-loose  the same suites built with the loose 0.9.5 layout
#               (both host-test steps take HOST_TEST_SHARD=K/N: every N-th suite from the K-th, one shard per machine)
#
# Needs no secrets and no game images. Results go to $CI_OUT (default ./artifacts).
set -euo pipefail
cd "$(dirname "$0")/../.."
step=${1:-all}
jobs=${BB_BUILD_JOBS:-3}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo 'ci.sh: BB_BUILD_JOBS must be a positive integer' >&2; exit 2; }
export BB_BUILD_JOBS=$jobs
name=BreadBox
out=${CI_OUT:-$PWD/artifacts}
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}   # fixes __DATE__/__TIME__
[[ $SOURCE_DATE_EPOCH =~ ^[0-9]+$ ]] || { echo "ci.sh: SOURCE_DATE_EPOCH is not set and git has no commit time" >&2; exit 1; }
commit=${PSX3D_COMMIT:-$(git rev-parse HEAD)}
mkdir -p "$out"

toolchain() {
	python3 tools/build/toolchain.py check
	# The Dockerfile pins the same image as the lock.
	lock=$(awk '$1 == "image" { print $2 }' tools/build/toolchain.lock)
	docker=$(sed -n 's/^FROM \(.*\)$/\1/p' tools/build/Dockerfile)
	[[ $lock == "$docker" ]] || { echo "Dockerfile FROM ($docker) differs from toolchain.lock ($lock)" >&2; exit 1; }
}

build() {
	make -j"$jobs"
	# The CIA contains a randomized ticket, so two CIAs of one build differ. The CXI (the
	# executable container inside it) is deterministic: compare that and the ELF sections.
	# The build is the release package of BB_VERSION (make release: its release title number only).
	make -j"$jobs" release BANNERTOOL="$(command -v bannertool)" MAKEROM="$(command -v makerom)"
	bash tools/build/check-image-readers.sh build/3ds/build-breadbox   # only bb_save.o and battery_pin.o touch a state's battery image
	bash tests/forwarder/template-repro.sh
	cp build/3ds/$name.3dsx build/3ds/$name.cia build/3ds/$name.cxi build/3ds/$name.elf "$out/"
	python3 -I tools/build/elf-identity.py build/3ds/$name.elf > "$out/identity.txt"
	(cd "$out" && sha256sum "$name.3dsx" "$name.cia" "$name.elf" "$name.cxi" > SHA256SUMS)
	{ echo "commit $commit"; echo "SOURCE_DATE_EPOCH $SOURCE_DATE_EPOCH"; grep '^package' tools/build/toolchain.lock | awk '{print $2, $3}'; } > "$out/BUILD-INFO.txt"
	cat "$out/identity.txt"
}

baseline() { BASELINE_JOBS=${BASELINE_JOBS:-$jobs} bash tools/layout/baseline-check.sh "${1:-build/3ds/BreadBox.elf}"; }

layout() {
	baseline "${1:-build/3ds/BreadBox.elf}"
	# Core must not move under frontend growth, and the frame code must match the accepted
	# build (tools/layout/baseline.json; the pinned public archive is built when needed).
	# No step is optional.
	if [[ ${BB_LAYOUT_TEST:-0} != 1 ]]; then python3 tests/layout_baseline/check.py; fi
	bash tools/layout/check.sh
	python3 tools/layout/test-pinned.py build/3ds/BreadBox.elf build/3ds/BreadBox.elf build/3ds/build-breadbox
	python3 tools/layout/test-page-only.py
	python3 tools/layout/test-literal-slots.py
	# Game Boy ships with its layered 3D (BB_GB_LAYER3D=0 would leave out the right eye and the runner's stereo path).
	python3 tools/layout/check-gb-layer3d.py build/3ds/BreadBox.elf
	# build() left the RELEASE=1 ELF (BB_DEV_REMOTE=0) in build/3ds/ for baseline/pin checks above;
	# restore the default build (BB_DEV_REMOTE=1) before gb-report, gap budgets and test-hook linking.
	make -j"$jobs"
	# Game Boy is on by default; a build without it keeps this layout too (loadable core, docs/dev/loadable-core.md).
	bash tools/layout/gb-report.sh "$out/gb-layout"
	python3 tools/layout/gap_budget.py check shipping "$out/gb-layout/build-on.log"
	# Trunk plus the test-hook patches must still link (BB_TEST_HOOKS): test packages stay buildable.
	bash tools/build/hooks-link.sh "$out/hooks-link"
	loose_layout
}
# Check the fallback against the original loose records and budgets, then restore the product.
loose_layout() {
	BB_NEW_GAME_FOLDERS=0 make -j"$jobs" > "$out/loose.log" 2>&1 || { tail -30 "$out/loose.log" >&2; exit 1; }
	python3 tools/layout/check-menu-overlays.py build/3ds/BreadBox.elf
	python3 tools/layout/gap_budget.py check loose "$out/loose.log"
	python3 tools/layout/gap_budget.py check gb_on "$out/loose.log"
	python3 tools/layout/gap_budget.py check nes_on "$out/loose.log"
	ACCEPTED_CHANGES_PROFILE= baseline build/3ds/BreadBox.elf
	python3 tools/layout/check-gb-layer3d.py build/3ds/BreadBox.elf
	BB_NEW_GAME_FOLDERS=0 bash tools/build/hooks-link.sh "$out/hooks-link-loose"
	make -j"$jobs" > "$out/default-again.log" 2>&1 || { tail -30 "$out/default-again.log" >&2; exit 1; }
}
# The relink + layout stage alone, for a branch whose rebased patch already passed the full gate
# (merge-to-trunk.sh --rebased): a fresh link of the ELF, the data pins and fixed windows, the accepted
# records, core and pinned code (baseline-check.sh), the gap budget of this exact tree and the test-hook link.
layout_only() {
	rm -f build/3ds/BreadBox.elf "$out/layout-only.jsonl"
	make -j"$jobs" 2>&1 | tee "$out/layout-only-build.log"
	baseline build/3ds/BreadBox.elf
	python3 tools/layout/check-gb-layer3d.py build/3ds/BreadBox.elf
	python3 tools/layout/gap_budget.py check shipping "$out/layout-only-build.log"
	python3 tools/layout/gap_budget.py merge-check
	cp build/3ds/BreadBox.elf "$out/BreadBox.elf"
	bash tools/build/hooks-link.sh "$out/hooks-link"
	printf '%s\n' layout-only > "$out/layout-only.jsonl"
}
gates() {
	python3 tools/architecture/size-gate.py
	python3 tools/architecture/test-text-ratchet.py
	python3 tools/architecture/ui-metric-ratchet.py
}
host_tests() { HOST_TEST_JOBS=${HOST_TEST_JOBS:-} HOST_TEST_OUT="$out/host-tests" bash tools/build/host-tests.sh; }
host_tests_loose() { HOST_TEST_JOBS=${HOST_TEST_JOBS:-} HOST_TEST_OUT="$out/host-tests-loose" BB_HOST_PROFILE=loose bash tools/build/host-tests.sh; }

case $step in host-tests|all) python3 tools/architecture/include-graph.py ;; esac
case $step in
toolchain) toolchain ;;
gates) gates ;;
build) build ;;
baseline) baseline "${2:-build/3ds/BreadBox.elf}" ;;
layout) layout "${2:-build/3ds/BreadBox.elf}" ;;
layout-only) layout_only ;;
host-tests) host_tests ;;
host-tests-loose) host_tests_loose ;;
all)
 rm -f "$out/ci-phases.jsonl"
 for phase in toolchain gates build layout host-tests host-tests-loose; do
  echo "CI_STEP $phase"
  case $phase in host-tests) host_tests ;; host-tests-loose) host_tests_loose ;; *) "$phase" ;; esac
  printf '%s\n' "$phase" >> "$out/ci-phases.jsonl"
 done ;;
*) echo "usage: ci.sh [toolchain|gates|build|baseline|layout|layout-only|host-tests|host-tests-loose|all]" >&2; exit 2 ;;
esac
