#!/bin/bash
# The in-game bottom screen's idle dim, one test per rule: timer, the wrapped calls and the real touch panel (ASan + UBSan).
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for dev in 0 1; do
cc -DBB_DEV_REMOTE="$dev" -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DUI_PLAY_HOST -DBB_DIM_HOST -DBB_LCD_TEST -Itests/bottom_dim \
 -Iapp/ui -Iinclude/breadbox \
 tests/bottom_dim/check.c app/ui/bottom_dim.c app/ui/bottom_dim_hooks.c app/ui/ui_play_controls.c \
 -Wl,--wrap=ui_play_poll -lm -o "$tmp/check"
"$tmp/check"
done
