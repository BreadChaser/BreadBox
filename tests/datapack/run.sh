#!/usr/bin/env bash
# Data pack builder and validator (tools/datapack): good packs and every kind of damage, through the real preset parser.
# Also the box-art presets (tools/presets/cover_presets.py) and their cover-presets section.
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/datapack.XXXXXX")
trap 'rm -rf "$work"' EXIT
python3 -I "$root/tests/datapack/check.py" "$work"
python3 -I "$root/tests/datapack/cover_presets.py" "$work"
