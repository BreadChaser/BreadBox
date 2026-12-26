#!/usr/bin/env bash
# Synthetic MIPS programs against the real ARM11 dynarec/interpreter. No games/BIOS.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
qemu=$(command -v qemu-arm-static || command -v qemu-arm || true)
if ! command -v arm-linux-gnueabihf-gcc >/dev/null || [[ -z $qemu ]]; then
 echo 'SKIP core-microtests: install gcc-arm-linux-gnueabihf and qemu-user'
 exit 77
fi
ulimit -c 0
work=${CORE_TEST_WORK:-$(mktemp -d)}
mkdir -p "$work"
[[ -n ${CORE_TEST_WORK:-} ]] || trap 'rm -rf "$work"' EXIT
for unit in voice_phase chain_copy counter_rate; do
 cc -O2 -Wall -Werror "$repo/tests/core/$unit.c" -o "$work/$unit"
 "$work/$unit"
 arm-linux-gnueabihf-gcc -static -O2 -march=armv6k -marm -mfpu=vfp "$repo/tests/core/$unit.c" -o "$work/$unit-arm"
 "$qemu" "$work/$unit-arm"
done
python3 "$repo/tests/core/prepare.py" "$work"
fakes=$repo/tools/dynarec-speed/fake3ds
make -C "$work/core" -f Makefile.libretro platform=ctrsim CTR_GPU=pica CFLAGS_OPT=-O2 \
 DEBUG_SYMS=1 ASSERTS=1 PICA_CFLAGS="-I$fakes -DPICA_LAYOUT_SPLIT" -j"${JOBS:-4}" > "$work/build.log" 2>&1 || { tail -80 "$work/build.log"; exit 1; }
suites=("$@")
if (( ${#suites[@]} == 0 )); then suites=(memory patterns block_edges gte gte_sequences liveness determinism multipage state_restore rewind_capture smc_edges device_edges); fi
for suite in "${suites[@]}"; do
 case $suite in memory|patterns|block_edges|gte|gte_sequences|liveness|determinism|multipage|state_restore|rewind_capture|smc_edges|device_edges) ;; *) echo "unknown core suite: $suite" >&2; exit 2;; esac
 app=(); exe=synthetic.exe; archive="$work/core/pcsx_rearmed_libretro_ctrsim.a"
 if [[ $suite == state_restore || $suite == rewind_capture ]]; then   # the app's state path, wrapped as in the app
  arm-linux-gnueabihf-objcopy --globalize-symbol=reset_pending "$archive" "$work/wrapped-core.a"
  archive="$work/wrapped-core.a"
  app=(-I"$repo/include/breadbox" -I"$repo/systems/ps1" -Wl,--wrap=retro_serialize,--wrap=retro_unserialize
       -Wl,--wrap=retro_init,--wrap=retro_deinit,--wrap=retro_unload_game,--wrap=video_game_end
       "$repo/app/ui/breadbox_handoff.c"
       "$repo/systems/ps1/statefile.c" "$repo/systems/ps1/state_ext.c" "$repo/systems/ps1/state_ext_gpu.c"); exe=timer.exe
  if [[ $suite == rewind_capture ]]; then
   app+=(-DBB_REWIND_VRAM_TEST -Wl,--wrap=pica_readback_all "$repo/systems/ps1/rewind_vram.c")
  fi
 elif [[ $suite == device_edges ]]; then   # counts GPU readbacks and fill settles made for CPU transfers
  app=(-Wl,--wrap=pica_readback_rect,--wrap=pica_settle_rect)
 elif [[ $suite == determinism ]]; then
  app=(-I"$repo/include/breadbox" -Wl,--wrap=Apply_Hacks_Cdrom "$repo/systems/ps1/ps1_timing.c")
 fi
 arm-linux-gnueabihf-gcc -O2 -g -march=armv6k -mfloat-abi=hard -mfpu=vfp -marm -DPICA -DDYNAREC_MICROTEST \
  -I"$fakes" -I"$work/core" -I"$work/core/include" -I"$work/core/deps/libretro-common/include" \
  -o "$work/$suite" "$repo/tools/dynarec-speed/runner.c" "$repo/tests/core/$suite.c" "${app[@]}" \
  "$archive" -static -lpthread -lm
 (cd "$work" && "$qemu" "./$suite" "$exe" 1 - "$repo/tests/core/options.ini")
 if [[ $suite == patterns || $suite == block_edges ]]; then   # and with RAM where the console puts it when 0x13000000 is taken
  (cd "$work" && RAM_AT=0x0fe00000 "$qemu" "./$suite" "$exe" 1 - "$repo/tests/core/options.ini")
 fi
done
