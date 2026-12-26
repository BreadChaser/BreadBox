#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	-I"$root/include/breadbox" \
	"$root/tests/audio_boost/check.c" "$root/platform/3ds/audio_boost.c" -lm -o "$tmp/check"
"$tmp/check"
