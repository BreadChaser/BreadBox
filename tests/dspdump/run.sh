#!/usr/bin/env bash
# The DSP firmware dump: atomic save, re-read verification and SHA-256 checks.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
	-I"$ROOT/tests/dspdump" -I"$ROOT/tests/dspdump/sdk" -I"$ROOT/include/breadbox" \
	-Wl,--wrap=fwrite,--wrap=fclose,--wrap=fopen,--wrap=fread,--wrap=malloc,--wrap=rename \
	"$ROOT/tests/dspdump/check.c" -lcrypto -o "$TMP/check"
(cd "$TMP" && ./check)
