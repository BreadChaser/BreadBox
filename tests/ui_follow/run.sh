#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'unlink "$out/check"; rmdir "$out"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Itests/app/host -Iinclude/breadbox \
  tests/ui_follow/check.c app/ui/ui_follow.c -o "$out/check"
"$out/check"
