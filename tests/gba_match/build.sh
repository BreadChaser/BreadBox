#!/bin/bash
# Build only native host code, out of tree.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:?usage: build.sh OUTPUT_DIRECTORY}
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 - "$out" <<'PYDISK'
import shutil,sys
if shutil.disk_usage(sys.argv[1]).free < 5*1024**3:
    sys.exit('Less than 5 GiB free; refusing host build')
PYDISK
jobs=$(( $(nproc) / 2 ))
(( jobs > 0 )) || jobs=1
(( jobs < 2 )) || jobs=2
trace_make=()
if [[ ${GBA_MATCH_TRACE:-0} == 1 ]]; then
    python3 "$root/tests/gba_match/trace-core.py" "$out"
    trace_make=(-f "$out/trace.mk")
fi
make -C "$out" -f "$root/gba-core/Makefile" "${trace_make[@]}" CORE_DIR="$root/gba-core" \
    platform=unix HAVE_DYNAREC=0 CPU_ARCH= ASFLAGS="-I$root/gba-core" \
    SHARED="-shared -Wl,--version-script=$root/gba-core/link.T" -j"$jobs"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation \
    -I"$root/gba-core/libretro/libretro-common/include" \
    "$root/tests/gba_match/runner.c" -ldl -o "$out/runner"
python3 - "$root" "$out" <<'PY'
import hashlib,json,platform,subprocess,sys
from pathlib import Path
root,out=map(Path,sys.argv[1:])
def git(*args):
    return subprocess.check_output(['git','-C',str(root),*args],text=True).strip()
files={name:hashlib.sha256((out/name).read_bytes()).hexdigest()
       for name in ('gpsp_libretro.so','runner')}
(out/'build.json').write_text(json.dumps({
    'source_commit':git('rev-parse','HEAD'),
    'core_tree':git('rev-parse','HEAD:gba-core'),
    'core_dirty':bool(git('status','--porcelain','--','gba-core')),
    'compiler':subprocess.check_output(['cc','--version'],text=True).splitlines()[0],
    'machine':platform.machine(),'engine':'interpreter','sha256':files
},indent=2)+'\n')
PY
