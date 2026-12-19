#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -D_GNU_SOURCE \
 -Iapp/ui -Iinclude/breadbox -Itests/common tests/bb_bios/check.c app/services/bb_bios.c systems/ps1/ps1_bios_files.c systems/gba/gba_bios_files.c app/ui/config_scope.c app/ui/safefile.c -Wl,--wrap=clock_gettime,--wrap=readdir -lz -o "$out/check"
(cd "$out" && ./check)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -D_GNU_SOURCE \
 -Iapp/ui -Iinclude/breadbox -Icore/include -Isystems/ps1 -Itests/common -DBB_TEST_BIOS_LOAD \
 -DSAVE_WRITER_TEST -Itests/gba_saves -Iplatform/3ds -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread \
 tests/bb_bios/ps1.c app/ui/bb_later.c systems/ps1/ps1_bios.c app/services/bb_bios.c systems/ps1/ps1_bios_files.c systems/gba/gba_bios_files.c app/ui/config_scope.c app/ui/safefile.c -Wl,--wrap=readdir -lz -o "$out/ps1"
(cd "$out" && ./ps1)
cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-format-truncation -fsanitize=address,undefined -D_GNU_SOURCE \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/common tests/bb_bios/gba.c systems/gba/gba_bios_choice.c app/ui/bb_profile.c app/services/bb_paths.c app/services/bb_bios.c systems/ps1/ps1_bios_files.c systems/gba/gba_bios_files.c app/ui/config_scope.c app/ui/safefile.c -lz -o "$out/gba"
(cd "$out" && ./gba)
