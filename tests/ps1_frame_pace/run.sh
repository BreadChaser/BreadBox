#!/usr/bin/env bash
# Host test of the frame pacer against a simulated LCD (check.c)
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d); trap 'rm -r "$tmp"' EXIT
cat > "$tmp/3ds.h" <<'H'
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64; typedef int64_t s64;
#define SYSCLOCK_ARM11 268111856
#define GSP_SCREEN_TOP 0
u64 svcGetSystemTick(void);
void svcSleepThread(s64);
bool gspIsPresentPending(unsigned);
H
cat > "$tmp/platform_video.h" <<'H'
#pragma once
#include <3ds.h>
extern u32 video_top_swaps, video_top_swap_tick;
u32 video_refresh_tick(void);
bool video_display_changed(void);
H
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$tmp" -Iinclude/breadbox -Isystems/ps1 \
	tests/ps1_frame_pace/check.c systems/ps1/frame_pace.c -lm -o "$tmp/check"
"$tmp/check"
