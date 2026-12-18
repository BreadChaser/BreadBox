#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/bb-nes-logo.XXXXXX")
cc -std=gnu11 -Wall -Wextra -Werror -Iapp/ui tests/nes_logo/check.c -o "$out/check" -lm
"$out/check"
cc -std=c11 -Wall -Wextra -Werror -Iapp/ui -Iinclude/breadbox \
  tests/nes_logo/recipe.c app/services/spine_recipe.c modules/resident/spine_recipe.c -o "$out/recipe" -lm
"$out/recipe" "$out/fixture.bbs"
