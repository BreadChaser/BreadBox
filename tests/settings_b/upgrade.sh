#!/usr/bin/env bash
# Requires v0.9.6 history. Run independently of source-only host suites.
set -euo pipefail
cd "$(dirname "$0")/../.."
old=ca12b3de4b9723590c715068119376502e9cb804
git cat-file -e "$old^{commit}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for version in released candidate; do
 dir=$tmp/$version
 mkdir "$dir"
 extra=()
 if [[ $version == released ]]; then
  for f in app/ui/{config.c,config_scope.c,config_controls.inc,bb_profile.c} systems/ps1/gamecfg.c; do
   git show "$old:$f" > "$dir/${f##*/}"
  done
  sed -E 's@"../../../(app/ui|systems/ps1)/(config|config_scope|gamecfg)\.c"@"\2.c"@' tests/app/host/check.c > "$dir/upgrade_host.c"
  git show "$old:systems/gb/sys_gb.c" > "$dir/sys_gb.c"
  git show "$old:systems/gb/gb_retro.h" > "$dir/gb_retro.h"
  profile=$dir/bb_profile.c
 else
  cp tests/app/host/check.c "$dir/upgrade_host.c"
  extra=(-DCANDIDATE)
  cp systems/gb/{sys_gb.c,gb_retro.h} "$dir/"
  profile=app/ui/bb_profile.c
 fi
 # The release has three palettes and different row indices. Compile each real schema.
 sed -n '/^enum { BB_GB_PALETTES/p' "$dir/gb_retro.h" > "$dir/gb_schema.inc"
 sed -n '/^static const char \*const sizes\[\]/,/^static const bb_setting_desc settings\[\]/p' "$dir/sys_gb.c" >> "$dir/gb_schema.inc"
 sed -n '/^static const bb_setting_desc settings\[\]/,/^};/p' "$dir/sys_gb.c" | tail -n +2 >> "$dir/gb_schema.inc"
 cc -std=gnu11 -w -g -fsanitize=address,undefined -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -I"$dir" -Itests/app/host -Icore/deps/libretro-common/include -Iapp/ui -Iinclude/breadbox -Iplatform/3ds \
  -DPSX3D_DEFAULTS="\"$PWD/assets/romfs/presets/defaults.ini\"" -DPSX3D_TEST_PRESETS="\"$PWD/assets/romfs/presets\"" \
  "${extra[@]}" $(pkg-config --cflags freetype2) tests/settings_b/upgrade.c "$profile" \
  systems/ps1/clip.c app/services/bb_paths.c app/ui/safefile.c tools/input-replay/mock-core.c \
  $(pkg-config --libs freetype2) -lz -lm -o "$dir/check"
done
for dim in 0 1; do
 mkdir "$tmp/$dim"
 (cd "$tmp/$dim"; ../released/check "$dim" 0; ../candidate/check "$dim" 1; ../released/check "$dim" 2)
done
