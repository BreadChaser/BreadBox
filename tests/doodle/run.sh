#!/usr/bin/env bash
# Host test of the page drawings (doodle_model.c) on the real crash-safe file code (safefile.c).
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 -DSAFEFILE_TEST \
 -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" \
 "$root/tests/doodle/check.c" "$root/app/ui/doodle_model.c" "$root/app/ui/safefile.c" -lm -o "$out/check"
TMPDIR="$out" "$out/check"
