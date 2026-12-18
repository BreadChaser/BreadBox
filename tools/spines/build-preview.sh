#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=${1:?output executable}
cc -std=c11 -O2 -Wall -Wextra -Werror -Iapp/ui -Iinclude/breadbox \
  tools/spines/preview.c app/services/spine_recipe.c modules/resident/spine_recipe.c app/ui/covers_png.c app/ui/covers_pack.c \
  $(pkg-config --cflags --libs libpng) -lm -o "$out"
