#!/usr/bin/env bash
# Compiles and runs tests/c3d_abi/check.c with an ARM Linux cross compiler under qemu-user.
# -fshort-enums matches devkitARM's enum size. Missing prerequisites return 77;
# the suite runner rejects every skipped suite.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
cc=${ARM_LINUX_CC:-arm-linux-gnueabihf-gcc}
qemu=$(command -v qemu-arm-static || command -v qemu-arm || true)
sdk=${DEVKITPRO:-/opt/devkitpro}/libctru/include
if ! command -v "$cc" >/dev/null || [[ -z $qemu || ! -d $sdk ]]; then
	echo "SKIP c3d_abi: needs $cc, qemu-arm and the libctru headers (ARM_LINUX_CC, DEVKITPRO)"
	exit 77
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$cc" -std=gnu11 -Wall -Wextra -Werror -static -fshort-enums -marm -fomit-frame-pointer -D__3DS__ \
	-I"$repo/tests/c3d_abi/stub" -I"$repo/app/ui" -I"$repo/include/breadbox" -I"$repo/platform/3ds" -I"$sdk" "$repo/tests/c3d_abi/check.c" \
	"$repo/systems/ps1/picadirect_copy.s" -o "$work/check"
"$qemu" "$work/check"
home=()   # as build/3ds/Makefile links citro3d's HOME hook
if grep -q -- '--wrap=C3Di_RenderQueueEnableVBlank' "$repo/build/3ds/Makefile"; then home=(-Wl,--wrap=C3Di_RenderQueueEnableVBlank); fi
"$cc" -std=gnu11 -Wall -Wextra -Werror -static -fshort-enums -D__3DS__ -ffunction-sections -fdata-sections \
	-I"$repo/tests/c3d_abi/stub" -I"$repo/app/ui" -I"$repo/include/breadbox" -I"$repo/platform/3ds" -I"$sdk" \
	"$repo/tests/c3d_abi/queue_close.c" "$repo/tests/c3d_abi/home_hook.c" "${home[@]}" -Wl,--gc-sections -o "$work/queue-close"
"$qemu" "$work/queue-close"
