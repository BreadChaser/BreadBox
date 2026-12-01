#!/bin/bash
# The settings file at the app's end: bounded wait, applet loop serviced, nothing started after an abandoned exit.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -Wall -Werror -fsanitize=address,undefined -g -I"$root/tests/app/host" -I"$root/include/breadbox" \
  "$root/tests/settings_exit/check.c" -o "$tmp/check"
"$tmp/check"
