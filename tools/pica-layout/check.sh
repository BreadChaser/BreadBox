#!/usr/bin/env bash
# Host coverage for the paths moved out of renderer hot functions.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
out=${PICA_LAYOUT_CHECK_OUT:-${TMPDIR:-/tmp}/psx3d-pica-layout}
mkdir -p "$out"
cd "$repo"
python3 - "$out" <<'PY'
from pathlib import Path
import sys
s=Path('core/plugins/gpulib/gpu.c').read_text()
a=s.index('const unsigned char cmd_lengths[256]');b=s.index('};',a)+2
out=Path(sys.argv[1]);(out/'commands.h').write_text(s[a:b]+'\n')
(out/'commands.c').write_text('#include "commands.h"\n')
PY
for layout in baseline split; do
 flags=()
 if [[ $layout == split ]]; then flags+=(-DPICA_LAYOUT_SPLIT -DPICA_SIM_DECODE_TILE -DPICA_SIM_PACK_VERTS); fi
 cc -O1 -g -fno-strict-aliasing -fsanitize=address,undefined \
  -DPSX3D_SIM -DGPU_PICA -DPICA_SIM_ATLAS_SEARCH -DPICA_SIM_HASH "${flags[@]}" -I core -I "$out" -I tools/gpu-compare \
  tools/pica-layout/commands-test.c tools/gpu-compare/raster.c \
  core/plugins/gpu_pica/gpu_pica.c systems/ps1/atlas_search.c systems/ps1/pica_decode.c systems/ps1/pica_pack.c \
  core/plugins/gpulib/vout_pl.c "$out/commands.c" -Wl,--wrap=ps1_atlas_search_2x2 -Wl,--wrap=ps1_atlas_search_2x2_u32 -lm -o "$out/commands-$layout"
 "$out/commands-$layout" > "$out/commands-$layout.log"
done
cmp "$out/commands-baseline.log" "$out/commands-split.log"
cc -O1 -g -fno-strict-aliasing -fsanitize=address,undefined \
 -DPSX3D_SIM -DGPU_PICA -DPICA_SIM_ATLAS_SEARCH -DPICA_SIM_DECODE_TILE -DPICA_SIM_PACK_VERTS -DPICA_LAYOUT_SPLIT -I core -I "$out" -I tools/gpu-compare \
 tools/gpu-compare/regress.c tools/gpu-compare/raster.c \
 core/plugins/gpu_pica/gpu_pica.c systems/ps1/atlas_search.c systems/ps1/pica_decode.c systems/ps1/pica_pack.c \
 core/plugins/gpulib/vout_pl.c "$out/commands.c" -Wl,--wrap=ps1_atlas_search_2x2 -Wl,--wrap=ps1_atlas_search_2x2_u32 -lm -o "$out/regress"
"$out/regress" > "$out/regress.log"
echo 'line command/timing/pixels and polygon/presentation sanitizer checks: PASS'
