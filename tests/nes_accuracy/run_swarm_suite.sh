#!/usr/bin/env bash
set -euo pipefail

repo_root=$(cd "$(dirname "$0")/../.." && pwd)
out_root=${1:?usage: run_swarm_suite.sh OUTPUT_DIR}
rom_root="$out_root/roms"

mkdir -p "$out_root"
if ! command -v tesseract >/dev/null 2>&1 || [ ! -e /usr/include/zlib.h ]; then
	sudo apt-get update -qq
	sudo apt-get install -y -qq tesseract-ocr zlib1g-dev
fi


bash "$repo_root/tests/nes_accuracy/build-host.sh" \
	"$repo_root/systems/nes/core" "$out_root/host"
python3 "$repo_root/tests/nes_accuracy/test_runner.py" \
	"$out_root/host/runner" "$out_root/host/quicknes.so"
PYTHONPATH="$repo_root/tests/nes_accuracy" \
	python3 "$repo_root/tests/nes_accuracy/test_screen_results.py"
git clone -q https://github.com/christopherpow/nes-test-roms.git "$rom_root"
git -C "$rom_root" checkout -q 95d8f621ae55cee0d09b91519a8989ae0e64753b   # the revision the lane report records
python3 "$repo_root/tests/nes_accuracy/patch_status_ram.py" "$rom_root"
NES_SAVE_FRAMES=1 NES_MAX_FRAMES="${NES_MAX_FRAMES:-6000}" \
	python3 "$repo_root/tests/nes_accuracy/run_suite.py" \
	"$out_root/host/runner" "$out_root/host/quicknes.so" \
	"$rom_root" "$out_root/ours.jsonl"
PYTHONPATH="$repo_root/tests/nes_accuracy" python3 "$repo_root/tests/nes_accuracy/run_state_suite.py" \
	"$out_root/host/runner" "$out_root/host/quicknes.so" "$rom_root" "$out_root/state.jsonl" 5 97 1203
python3 "$repo_root/tests/nes_accuracy/check_expected.py" "$out_root/ours.jsonl" \
	"$repo_root/tests/nes_accuracy/expected_pass.txt"
