#!/usr/bin/env bash
# session.sh [CASE]: the movie code with the real gpulib and GPU renderer, linked like the product: the core's files
# in a partial link with the Makefile's --wrap list. The renderer itself is checked with sanitizers in gpu-reference.
# ROOT: take the product's sources from another checkout. WORK: keep the objects there (then only new ones are built).
set -euo pipefail
cd "$(dirname "$0")/../.."
here=$PWD root=${ROOT:-$PWD} only=${1:-}
if [[ -n ${WORK:-} ]]; then work=$WORK; mkdir -p "$work"; else work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; fi
wraps=(-Wl,--wrap=GPUwriteDataMem -Wl,--wrap=pica_readback_all)
for list in UPLOAD_WRAP_SYMS MOVIE_WRAP_SYMS; do
	for s in $(sed -n "s/^$list := //p" "$root/Makefile"); do wraps+=("-Wl,--wrap=$s"); done
done
flags=(-std=gnu11 -O1 -g -fno-strict-aliasing -fno-pie -DPSX3D_SIM -DGPU_PICA -DUSE_ASYNC_GPU
	-DPICA_SIM_ATLAS_SEARCH -DPICA_SIM_DECODE_TILE -DPICA_SIM_PACK_VERTS -I"$root" -I"$here" -I"$root/core" -I"$root/tools/gpu-compare"
	-I"$root/core/include" -I"$root/include/breadbox" -I"$root/systems/ps1" -I"$root/core/deps/libretro-common/include")
san=(-fsanitize=address,undefined)
c() { [[ -n ${WORK:-} && $work/$2.o -nt $1 ]] || cc "${flags[@]}" -c "$1" -o "$work/$2.o" "${@:3}"; }
jobs=()
c "$root/core/plugins/gpu_pica/gpu_pica.c" pica & jobs+=($!)
c "$root/core/plugins/gpulib/gpu.c" gpu "${san[@]}" & jobs+=($!)
{ c "$root/core/plugins/gpulib/vout_pl.c" vout "${san[@]}"; c "$root/tools/gpu-compare/raster.c" raster
	c "$root/systems/ps1/atlas_search.c" atlas; c "$root/systems/ps1/pica_decode.c" decode; c "$root/systems/ps1/pica_pack.c" pack; } & jobs+=($!)
rm -f "$work/session.o" "$work/rows.o"   # they include the files under test
c "$here/tests/movie/session.c" session "${san[@]}" -Wall -Wextra -Wno-unused-variable & jobs+=($!)
c "$root/systems/ps1/vram_rows.c" rows "${san[@]}" -Wall -Wextra -DGPUwriteDataMem=gpulib_door & jobs+=($!)
for job in "${jobs[@]}"; do wait "$job"; done
cc -r -nostdlib -no-pie "${wraps[@]}" "$work"/{gpu,vout,pica}.o -o "$work/core.o"
cc "${san[@]}" -no-pie "$work"/{core,raster,atlas,decode,pack,session,rows}.o -lm -o "$work/session"
rc=0
for name in ${only:-$("$work/session")}; do
	"$work/session" "$name" || { echo "movie session: $name FAILED"; rc=1; }
done
exit $rc
