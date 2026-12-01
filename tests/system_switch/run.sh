#!/usr/bin/env bash
# System switches leave the heap whole: the production small-block pool under
# the BreadBox link flags, and the source contracts of the switch fix.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
 -Itests/system_switch/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/system_switch/smallheap.c app/ui/bb_smallheap.c \
 -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc -o "$out/smallheap"
# Menu blocks across 30 mixed launches on a model of the Old 3DS heap (before/after lifetimes).
cc -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined tests/system_switch/menu_heap.c -o "$out/menu_heap"
"$out/menu_heap"
"$out/smallheap"
python3 tests/system_switch/contract.py
