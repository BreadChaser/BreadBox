#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$1
# Link the production descriptors without pulling in either cartridge core.
for id in gb nes; do
 sed -n '/^static const char \*const sizes\[\]/,/BB_PROFILE_DIM_ROW/p' "systems/$id/sys_$id.c" > "$out/${id}_schema.inc"
 echo '};' >> "$out/${id}_schema.inc"
done
cc -std=gnu11 -g -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined \
 -DBB_RETRO_SPEED -DBB_DESCRIPTOR_GAME_ROWS -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds \
 -I"$out" -Isystems/gb -Isystems/common -Icore/deps/libretro-common/include tests/settings_b/scope_files.c \
 app/ui/{bb_profile,bb_controls,config_scope,safefile}.c app/services/bb_paths.c -lz -lm -o "$out/scope-files"
mkdir "$out/scope-card"
(cd "$out/scope-card" && ../scope-files)
