#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
wrap=(opendir readdir closedir fopen fread ferror fwrite fflush fileno fsync fseek fclose remove rename clock_gettime)
flags=()
for name in "${wrap[@]}"; do flags+=("-Wl,--wrap=$name"); done
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 \
 -I"$root/tests/app/host" -I"$root/include/breadbox" \
 "$root/tests/notice_store/check.c" -lz "${flags[@]}" -o "$out/check"
"$out/check"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -I"$root/tests/app/host" -I"$root/include/breadbox" \
 "$root/tests/notice_store/migrate.c" -Wl,--wrap=rename -lz -o "$out/migrate"
(cd "$out" && ./migrate)
