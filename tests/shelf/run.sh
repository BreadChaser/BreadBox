#!/bin/sh
# Host check of the bookshelf controller (room themes) under ASan/UBSan.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I"$root/tests/app/host" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$root/systems/gba" \
	-I"$root/core/deps/libretro-common/include" "$here/shelf.c" "$root/app/ui/bb_order.c" "$root/app/ui/shelf_frame.c" "$root/app/ui/ui_follow.c" "$root/app/ui/safefile.c" -lm -o "$tmp/shelf"
for look in day night psx3d simple; do "$tmp/shelf" "$look"; done
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" "$here/order.c" "$root/app/ui/bb_order.c" -o "$tmp/order"
"$tmp/order"

python3 "$here/cells.py"

python3 "$(dirname "$0")/grain.py"
python3 "$here/path-tail.py"

# The 0.9.5 look: the spine stock (A1, spine_paper.c) and the key light's numbers (B2, box_light.c / .v.pica)
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$root/app/ui" \
	-I"$root/include/breadbox" "$here/spine_paper.c" "$root/app/ui/spine_paper.c" -lm -o "$tmp/spine-paper"
"$tmp/spine-paper"
cc -std=c11 -Wall -Wextra -Werror "$here/box_light.c" -lm -o "$tmp/box-light"
"$tmp/box-light"

# Use the pinned SDK's real texture types and wrap the finish call in the production baker.
arm_cc=${ARM_LINUX_CC:-arm-linux-gnueabihf-gcc}
qemu=$(command -v qemu-arm-static || command -v qemu-arm)
sdk=${DEVKITPRO:-/opt/devkitpro}/libctru/include
"$arm_cc" -std=gnu11 -Wall -Wextra -Werror -static -D__3DS__ \
	-I"$root/tests/c3d_abi/stub" -I"$root/app/ui" -I"$root/include/breadbox" -I"$root/platform/3ds" -I"$sdk" \
	"$here/spine_finish.c" "$root/app/ui/spine_finish.c" "$root/app/ui/shelf_scene_spines.c" \
	"$root/app/ui/spine_paper.c" "$root/app/ui/box_fallback.c" -Wl,--wrap=spine_finish -lm -o "$tmp/spine_finish"
(ulimit -c 0; "$qemu" "$tmp/spine_finish")
