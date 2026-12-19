#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
. "$root/tests/common/folder_profile.sh"
folder_src=$(for f in $GBA_FOLDER_SRC; do printf '%s ' "$root/$f"; done)
# The generated core table is compiled unchanged; its common.h only supplies u16.
printf '#include <stdint.h>\ntypedef uint16_t u16;\n' > "$tmp/common.h"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" -I"$root/systems/gba" \
 -include "$tmp/common.h" -DCOMMON_H \
 "$root/app/ui/config_scope.c" "$root/tests/gba_color/check.c" "$root/systems/gba/gba_color.c" "$root/systems/gba/gba_settings.c" "$root/app/services/bb_paths.c" \
 "$root/systems/gba/gba_saveid.c" "$root/systems/gba/gba_legacy.c" "$root/systems/gba/gba_save_scan.c" "$root/systems/gba/gba_cart.c" "$root/app/ui/safefile.c" $folder_src \
 "$root/gba-core/gba_cc_lut.c" -lminizip -lcrypto -lz -lm -o "$tmp/check"
(cd "$tmp" && ./check)
# Build the unit with the original presenter from gba.c. The surrounding
# application and GPU are mocked, while both production upload paths run.
python3 - "$root/systems/gba/gba.c" "$tmp/gba-original-picture.h" <<'PY'
from pathlib import Path
import re
import sys

source = Path(sys.argv[1]).read_text()
functions = []
for signature in (r"static unsigned morton\([^\n]+\)",
                  r"static void video_callback\([^\n]+\)"):
    match = re.search(r"^" + signature + r"\n\{.*?^\}", source, re.M | re.S)
    assert match is not None, signature
    functions.append(match[0])
Path(sys.argv[2]).write_text("\n\n".join(functions) + "\n")
PY
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$tmp" -I"$root/tests/gba_color/host" -I"$root/systems/gba" -I"$root/include/breadbox" \
 -I"$root/core/deps/libretro-common/include" -include "$tmp/common.h" -DCOMMON_H \
 "$root/tests/gba_color/presentation.c" "$root/systems/gba/gba_picture.c" \
 "$root/systems/gba/gba_frame_upload.c" \
 "$root/systems/gba/gba_color.c" "$root/gba-core/gba_cc_lut.c" -lm -o "$tmp/presentation"
(cd "$tmp" && ./presentation)
