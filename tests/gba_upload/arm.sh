#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
cc=${ARM_TEST_CC:-$(command -v arm-linux-gnueabihf-gcc || true)}
qemu=${ARM_TEST_QEMU:-$(command -v qemu-arm || command -v qemu-arm-static || true)}
if [[ -z "$cc" || -z "$qemu" ]]; then
    echo "SKIP ARM GBA upload: install ARM Linux GCC and qemu-user"
    exit 77
fi
bb_upload_tmp=$(mktemp -d)
trap 'rm -rf "$bb_upload_tmp"' EXIT
"$cc" -O2 -Wall -Wextra -Werror -static -marm -march=armv6k -mfpu=vfp \
    -D__3DS__ -DBB_TEST_ARM_UPLOAD tests/gba_upload/check.c \
    tests/gba_upload/arm-registers.S -o "$bb_upload_tmp/check"
"$qemu" "$bb_upload_tmp/check"
printf '#include <stdint.h>\ntypedef uint16_t u16;\n' > "$bb_upload_tmp/color-types.h"
"$cc" -O2 -Wall -Wextra -Werror -static -marm -march=armv6k -mfpu=vfp \
    -D__3DS__ -DCOMMON_H -Dgba_cc_lut=gpsp_gba_cc_lut -include "$bb_upload_tmp/color-types.h" \
    tests/gba_color/arm-upload.c systems/gba/gba_color.c gba-core/gba_cc_lut.c \
    -lm -o "$bb_upload_tmp/color"
"$qemu" "$bb_upload_tmp/color"
