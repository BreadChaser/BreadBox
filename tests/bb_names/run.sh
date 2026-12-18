#!/bin/sh
# Host test of the name areas (app/ui/bb_names.c).
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fsanitize-address-use-after-scope -I"$root/include/breadbox" \
	"$root/tests/bb_names/check.c" "$root/app/ui/bb_names.c" -o "$tmp/check"
"$tmp/check"
