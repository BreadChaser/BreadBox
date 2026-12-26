#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/gba-video-arm.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# 1. Host x86_64 ASan + UBSan check (exercises full harness & C++ reference paths;
#    upstream video.cc casts u8 vram[] to u32* and shifts u16 attr1 << 23)
X86_FLAGS="-O1 -Wall -Wno-unused-but-set-variable -fsanitize=address,undefined -fno-sanitize=shift-base,object-size -fno-rtti -fno-exceptions -std=c++11 -DINLINE=inline -DFRONTEND_SUPPORTS_RGB565 -Igba-core -Igba-core/libretro/libretro-common/include"
c++ $X86_FLAGS -DTU_PREFIX=ref_ -DTU_NS=ref_ns -DGBA_VIDEO_C_REF -c tests/gba_video_arm/tu_wrap.cc -o "$tmp/ref_x86.o"
c++ $X86_FLAGS -DTU_PREFIX=arm_ -DTU_NS=arm_ns -c tests/gba_video_arm/tu_wrap.cc -o "$tmp/arm_x86.o"
c++ -O1 -Wall -fsanitize=address,undefined -fno-rtti -fno-exceptions -std=c++11 \
    tests/gba_video_arm/check.cc "$tmp/ref_x86.o" "$tmp/arm_x86.o" -o "$tmp/check-x86"
"$tmp/check-x86"

# 2. ARMv6K QEMU differential check: REAL C++ video.cc (-DGBA_VIDEO_C_REF) vs ARMv6K assembly (gba_video_arm.S)
arm_cxx=$(command -v "${ARM_TEST_CXX:-arm-linux-gnueabihf-g++}" || true)
arm_cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
if [[ -n ${ARM_TEST_QEMU:-} ]]; then
    qemu=$(command -v "$ARM_TEST_QEMU" || true)
else
    qemu=$(command -v qemu-arm || command -v qemu-arm-static || true)
fi
if [[ -z "$arm_cxx" || -z "$arm_cc" || -z "$qemu" ]]; then
    if [[ ${REQUIRE_ARM:-0} == 1 ]]; then
        echo "FAIL gba-video-arm: REQUIRE_ARM=1 but arm-linux-gnueabihf-g++ or qemu-arm is missing" >&2
        exit 1
    fi
    echo "SKIP ARMv6K gba_video_arm: install arm-linux-gnueabihf-g++ and qemu-arm"
    exit 77
fi

ARM_FLAGS="-DBB_GBA_RELAYOUT_TEST -O2 -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -Wall -Wno-unused-but-set-variable -DINLINE=inline -DFRONTEND_SUPPORTS_RGB565 -DARM_ARCH -Igba-core -Igba-core/libretro/libretro-common/include"
"$arm_cxx" $ARM_FLAGS -fno-rtti -fno-exceptions -std=c++11 \
    -DTU_PREFIX=ref_ -DTU_NS=ref_ns -DGBA_VIDEO_C_REF -c tests/gba_video_arm/tu_wrap.cc -o "$tmp/ref_arm.o"
"$arm_cxx" $ARM_FLAGS -fno-rtti -fno-exceptions -std=c++11 \
    -DTU_PREFIX=arm_ -DTU_NS=arm_ns -c tests/gba_video_arm/tu_wrap.cc -o "$tmp/arm_arm.o"
"$arm_cc" -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -c gba-core/arm/gba_video_arm.S -o "$tmp/gba_video_arm.o"
arm_nm=$("$arm_cc" -print-prog-name=nm)
"$arm_nm" -g --defined-only "$tmp/gba_video_arm.o" > "$tmp/symbols"
wrap=()
while read -r addr type kernel; do
    [[ $type == T ]] || continue
    case $kernel in
        gba_text_*_arm) macro=TEXT_KERNEL ;;
        gba_merge_blend_arm) macro=BLEND_KERNEL ;;
        gba_merge_brightness_arm) macro=BRIGHTNESS_KERNEL ;;
        *) echo "FAIL no coverage wrapper for $kernel" >&2; exit 1 ;;
    esac
    echo "$macro($kernel)" >> "$tmp/kernels.inc"
    wrap+=("-Wl,--wrap=$kernel")
done < "$tmp/symbols"
"$arm_cxx" $ARM_FLAGS -fno-rtti -fno-exceptions -std=c++11 -static \
    -I"$tmp" tests/gba_video_arm/check.cc tests/gba_video_arm/coverage.cc \
    "$tmp/ref_arm.o" "$tmp/arm_arm.o" "$tmp/gba_video_arm.o" "${wrap[@]}" -o "$tmp/check-arm"
"$qemu" "$tmp/check-arm"
