#!/usr/bin/env bash
# Build the simulator core and the replay runner into <out> (needs the ARM cross compiler).
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
python3 "$repo/tests/core/prepare.py" "$out"
fakes=$repo/tools/dynarec-speed/fake3ds
make -C "$out/core" -f Makefile.libretro platform=ctrsim CTR_GPU=pica CFLAGS_OPT=-O2 \
 PICA_CFLAGS="-I$fakes -DPICA_LAYOUT_SPLIT" -j"${JOBS:-5}" > "$out/build.log" 2>&1 || { tail -40 "$out/build.log"; exit 1; }
arm-linux-gnueabihf-gcc -O2 -g -march=armv6k -mfloat-abi=hard -mfpu=vfp -marm -DPICA \
 -I"$fakes" -I"$out/core" -I"$out/core/include" -I"$out/core/deps/libretro-common/include" \
 -o "$out/runner" "$repo/tools/state-replay/runner.c" "$out/core/pcsx_rearmed_libretro_ctrsim.a" -static -lpthread -lm
arm-linux-gnueabihf-gcc -O2 -g -march=armv6k -mfloat-abi=hard -mfpu=vfp -marm -DPICA -DAPP_STATE \
 -I"$fakes" -I"$out/core" -I"$out/core/include" -I"$out/core/deps/libretro-common/include" \
 -I"$repo/include/breadbox" -I"$repo/systems/ps1" \
 -Wl,--wrap=retro_serialize,--wrap=retro_unserialize,--wrap=Apply_Hacks_Cdrom \
 -o "$out/runner-app" "$repo/tools/state-replay/runner.c" "$repo/systems/ps1/statefile.c" "$repo/systems/ps1/state_ext.c" "$repo/systems/ps1/state_ext_gpu.c" \
 "$repo/systems/ps1/ps1_timing.c" \
 "$out/core/pcsx_rearmed_libretro_ctrsim.a" -static -lpthread -lm
echo "built $out/runner $out/runner-app"
