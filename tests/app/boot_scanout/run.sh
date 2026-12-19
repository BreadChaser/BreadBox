#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")"
cc "${@}" -std=c11 -Wall -Wextra -g -o "${TMPDIR:-/tmp}/bb-boot-scanout" check.c
"${TMPDIR:-/tmp}/bb-boot-scanout"
