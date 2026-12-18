#!/bin/bash
# The pen play panel's app side through the real poll wrapper, on the real touch panel and shared layout (ASan + UBSan).
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DUI_PLAY_HOST -DBB_DIM_HOST \
 -Iapp/ui -Iinclude/breadbox \
 tests/play_panel/check.c app/ui/play_panel.c app/ui/ui_play_controls.c modules/resident/r15_chrome.c \
 app/ui/bottom_dim.c app/ui/bottom_dim_hooks.c -Wl,--wrap=ui_play_poll -lm -o "$tmp/check"
"$tmp/check"
