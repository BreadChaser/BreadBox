#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/bb-menu-overlay-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

# The packaged ABI is checked against the application before Controls opens.
python3 - "$ROOT" <<'PYABI'
import json, pathlib, re, sys
root = pathlib.Path(sys.argv[1])
header = (root / "include/breadbox/controls_diagram_overlay.h").read_text()
spec = json.loads((root / "overlays/controls_diagram/overlay.json").read_text())
assert int(re.search(r"BB_CONTROLS_DIAGRAM_ABI\s*=\s*(\d+)", header)[1]) == spec["abi"]
PYABI

# 1. Core loader, malformed-image matrix, credits overlay entry, and paused-core intactness
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	-I"$ROOT/include/breadbox" -I"$ROOT/app/ui" -I"$ROOT/tests/app/host" \
	"$ROOT/tests/menu_overlay/host.c" \
	"$ROOT/app/ui/menu_overlay_image.c" \
	"$ROOT/app/ui/menu_overlay_run.c" \
	"$ROOT/overlays/credits/credits_overlay.c" \
	-o "$TMP/menu-overlay-host"
"$TMP/menu-overlay-host"

cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$ROOT/include/breadbox" \
	"$ROOT/tests/menu_overlay/forwarder_dispatch.c" \
	"$ROOT/overlays/forwarder/forwarder_overlay.c" -o "$TMP/forwarder-overlay-dispatch"
"$TMP/forwarder-overlay-dispatch"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$ROOT/include/breadbox" -I"$ROOT/overlays/forwarder_media" \
	-DMEDIA_MANIFEST_ABI="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["abi"])' "$ROOT/overlays/forwarder_media/overlay.json")" \
	"$ROOT/tests/menu_overlay/forwarder_media_dispatch.c" \
	"$ROOT/overlays/forwarder_media/forwarder_media_overlay.c" -o "$TMP/forwarder-media-overlay-dispatch"
"$TMP/forwarder-media-overlay-dispatch"

# 2. Resident breadbox_credits.c dispatch and fallback path
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	-I"$ROOT/tests/menu_overlay/stubs" -I"$ROOT/include/breadbox" -I"$ROOT/app/ui" \
	"$ROOT/tests/menu_overlay/fallback_host.c" \
	-o "$TMP/menu-overlay-fallback"
"$TMP/menu-overlay-fallback"

# 3. Boot-loaded resident module (Layer 2 menu_runtime.c + moved menu helpers) and typed table checks
# The plain module is the 0.9.5 layout's; the folder layout's is the feature build below (its part defines
# BB_NEW_GAME_FOLDERS=1): this suite builds both layouts itself, so the folder host profile leaves it alone.
python3 "$ROOT/tools/build/menu-overlay.py" gen-resident "$TMP/gen" >/dev/null
resident_sources=$(python3 "$ROOT/tools/build/menu-overlay.py" host-sources resident)
mapfile -t RESIDENT_SOURCES <<< "$resident_sources"
resident_host() {
	cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DBB_RESIDENT_MODULE_BUILD=1 \
		-I"$TMP/gen" -I"$ROOT/include/breadbox" -I"$ROOT/app/ui" -I"$ROOT/app/services" -I"$ROOT/tests/app/dev" \
		"$ROOT/tests/menu_overlay/resident_host.c" "${RESIDENT_SOURCES[@]}" "$@" \
		-lm -lz -lcrypto -o "$TMP/resident-module-host"
	(cd "$ROOT" && "$TMP/resident-module-host")
}
resident_host
feature_args=$(python3 "$ROOT/tools/build/menu-overlay.py" host-feature-args resident)
if [[ -n "$feature_args" ]]; then
	mapfile -t FEATURE_ARGS <<< "$feature_args"
	resident_host -Wno-misleading-indentation -Wno-format-truncation "${FEATURE_ARGS[@]}"
fi

# 4. Build tool, VA-disjointness gate, sealing contract, and crash symbolization checks
python3 "$ROOT/tests/menu_overlay/build_check.py"
python3 "$ROOT/tests/menu_overlay/edit_scope_test.py"

cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -I"$ROOT/include/breadbox" \
 "$ROOT/tests/menu_overlay/backups.c" "$ROOT/overlays/backups/inventory.c" -o "$TMP/backups"
"$TMP/backups"

# 5. Home menu image fixed-loader + export/poison validation + stub post-close state
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$ROOT/include/breadbox" -I"$ROOT/app/ui" -I"$ROOT/app/settings" -I"$ROOT/tests/app/host" \
 "$ROOT/tests/menu_overlay/home_host.c" "$ROOT/app/ui/menu_overlay_image.c" -o "$TMP/home-image-host"
"$TMP/home-image-host"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$ROOT/include/breadbox" -I"$ROOT/app/ui" -I"$ROOT/app/settings" -I"$ROOT/tests/app/host" \
 "$ROOT/tests/menu_overlay/stub_host.c" "$ROOT/app/settings/settings_home_stub.c" -o "$TMP/settings-stub-host"
"$TMP/settings-stub-host"
