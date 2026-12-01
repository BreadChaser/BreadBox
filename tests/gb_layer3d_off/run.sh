#!/usr/bin/env bash
# Layered 3D for Game Boy and Game Boy Color is a separate switch (BB_GB_LAYER3D, apps/breadbox.mk), on by default.
# Compile the real adapter (systems/gb/sys_gb.c) both ways and check what its code can reach: without the switch it
# never hands the runner stereo ops (bb_retro_ctr_stereo, bb_gb_stereo_ops), so
# the stereo setup path cannot be entered for a Game Boy game; with the switch it does both (the test is not blind).
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=$(mktemp -d "${TMPDIR:-/tmp}/gb-layer3d-off.XXXXXX")
mkdir -p "$work/build/systems/gb" "$work/inc/sys"
python3 -c 'import sys;sys.path.insert(0,"tools/build");from coremk import loadable_header;print(loadable_header("gb"),end="")' \
 > "$work/build/systems/gb/loadable.h"
flags=(-std=gnu11 -c -iquote "$work/inc/sys" -DBB_RETRO_SPEED -include stddef.h -include string.h -include stdlib.h
 -DlinearAlloc=malloc -DlinearFree=free -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba
 -Isystems/common -Icore/deps/libretro-common/include)
cc "${flags[@]}" systems/gb/sys_gb.c -o "$work/off.o"
cc "${flags[@]}" -DBB_GB_LAYER3D -DBB_RETRO_LAYERED_PICTURE systems/gb/sys_gb.c -o "$work/on.o"
refs() { nm -u "$1" | awk '{print $2}' | grep -E '^(bb_retro_ctr_stereo|bb_gb_stereo_ops)$' | sort | tr '\n' ' ' || true; }
off=$(refs "$work/off.o"); on=$(refs "$work/on.o")
[[ -z $off ]] || { echo "FAIL: Game Boy without BB_GB_LAYER3D still reaches the stereo path: $off"; exit 1; }
[[ $on == 'bb_gb_stereo_ops bb_retro_ctr_stereo ' ]] ||
 { echo "FAIL: the check is blind: with BB_GB_LAYER3D the adapter should reach the stereo path, it reaches: '$on'"; exit 1; }
# The system's declared 3D: without the switch BB_STEREO_NONE and no 3D capability, with it layers and the capability
# (the preprocessed descriptor; enum names survive preprocessing).
pre=(); for f in "${flags[@]}"; do [[ $f == -c ]] && f=-E; [[ $f == -E ]] && pre+=(-P); pre+=("$f"); done
desc() { cc "${pre[@]}" "$@" systems/gb/sys_gb.c | tr -s ' \n' ' ' | grep -o '\.stereo = [A-Z_]*, \.stereo_available = [^,]*,' || true; }
d_off=$(desc); d_on=$(desc -DBB_GB_LAYER3D -DBB_RETRO_LAYERED_PICTURE)
[[ $d_off == '.stereo = BB_STEREO_NONE, .stereo_available = ((void *)0),' ]] ||
 { echo "FAIL: Game Boy without BB_GB_LAYER3D declares 3D: '$d_off'"; exit 1; }
[[ $d_on == '.stereo = BB_STEREO_LAYERS, .stereo_available = stereo_available,' ]] ||
 { echo "FAIL: the descriptor check is blind: with BB_GB_LAYER3D it reads '$d_on'"; exit 1; }
# That the default executable has no right-eye or runner stereo code at all is checked on the link
# (tools/layout/check-gb-layer3d.py, ci.sh layout).
echo 'PASS: Game Boy layered 3D with BB_GB_LAYER3D=0: declared BB_STEREO_NONE without a 3D capability, no stereo ops, stereo setup path not reachable'

# Exercise the actual shipping checker with defined CPU, PICA and shader symbols.
arm_cc=${DEVKITARM:-/opt/devkitpro/devkitARM}/bin/arm-none-eabi-gcc
check=tools/layout/check-gb-layer3d.py
symbols() { printf 'int %s;\n' "$@" | "$arm_cc" -x c -c - -o "$work/symbols.o"; }
common=(bb_system_gb bb_gb_stereo_ops bb_retro_ctr_stereo)
cpu=(bb_gb_stereo_cpu_init bb_gb_stereo_cpu_draw bb_gb_stereo_cpu_release)
symbols "${common[@]}" "${cpu[@]}"
BB_GB_LAYER3D=1 python3 "$check" "$work/symbols.o"
for invalid in missing-cpu pica shader; do
 case "$invalid" in
  missing-cpu) symbols "${common[@]}" ;;
  pica) symbols "${common[@]}" "${cpu[@]}" bb_gb_stereo_gpu_draw ;;
  shader) symbols "${common[@]}" "${cpu[@]}" gb_stereo_gpu_shbin ;;
 esac
 if BB_GB_LAYER3D=1 python3 "$check" "$work/symbols.o"; then
  echo "FAIL: shipping symbol check accepted $invalid"
  exit 1
 fi
done
symbols bb_system_gb
BB_GB_LAYER3D=0 python3 "$check" "$work/symbols.o"
