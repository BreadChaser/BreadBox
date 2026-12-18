#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Iinclude/breadbox tests/app/covers/wait.c -o "$tmp/check"
"$tmp/check"
