#!/usr/bin/env bash
# GBA states across BIOSes on real games (routes.c), opt-in: the games, their key tapes and the retail BIOS file are
# the user's own and never in the repository. Builds the ARM core and routes.c (the production check/switch, the real
# retail CRC-32), then plays every ROMS/NAME.gba with KEYS/NAME.keys and prints one LOAD line per state and a summary.
#   tests/gba_state_bios/routes.sh ROMS KEYS BIOS_FILE OUT [FRAMES STEP RUN]
# Needs arm-linux-gnueabihf-gcc and qemu-arm (or ARM_TEST_CC / ARM_TEST_QEMU). JOBS games run at once (default 4).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
roms=$(cd "$1" && pwd); keys=$(cd "$2" && pwd); bios=$3; out=$(mkdir -p "$4" && cd "$4" && pwd)
frames=${5:-6000}; step=${6:-200}; run=${7:-600}
cc=${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}; qemu=${ARM_TEST_QEMU:-$(command -v qemu-arm || command -v qemu-arm-static)}
prefix=${cc%gcc}
build=$out/build; mkdir -p "$build" "$out/bios/empty"
cp "$bios" "$out/bios/gba_bios.bin"
if [[ ! -x $build/routes ]]; then
    cp -r "$root/gba-core" "$build/core"
    make -s -j"${JOBS:-4}" -C "$build/core" platform=armv6-hardfloat CC="$cc" CXX="${prefix}g++" \
        EXTRA_CFLAGS=-DSMALL_TRANSLATION_CACHE > "$build/core.log" 2>&1
    find "$build/core" -name '*.o' -print0 | xargs -0 "${prefix}ld" -r -o "$build/core.o"
    "$cc" -O2 -static -no-pie -I"$build/core/libretro/libretro-common/include" -I"$root/systems/gba" \
        -I"$root/include/breadbox" '-DGBA_CORE(n)=n' "$here/routes.c" "$root/systems/gba/gba_state_bios.c" \
        "$build/core.o" -lm -ldl -lrt -o "$build/routes"
fi
one() {
    local name=$1
    [[ -s $out/$name.txt ]] && grep -q '^DONE' "$out/$name.txt" && return 0
    { LOAD_S=${LOAD_S:-90} timeout 7200 "$qemu" "$build/routes" "$roms/$name.gba" "$keys/$name.keys" \
        "$frames" "$step" "$run" "$out/bios" 2>/dev/null; echo "DONE exit=$?"; } > "$out/$name.txt"
}
export -f one; export out roms keys frames step run qemu build
for r in "$roms"/*.gba; do basename "$r" .gba; done | xargs -P "${JOBS:-4}" -n 1 bash -c 'one "$0"'
python3 - "$out" <<'PY'
import collections, glob, re, sys
# per direction: the app's loads against the controls (a state whose same-BIOS control did not finish is left out)
total = collections.Counter()
for f in sorted(glob.glob(sys.argv[1] + '/*.txt')):
    loads = {}
    for line in open(f):
        if line.startswith('LOAD'):
            p = line.split(); m = dict(re.findall(r'(\w+)=(\S+)', line))
            loads[(p[1], p[2], m['at'])] = m
    for (d, how, at), m in loads.items():
        if how != 'same' or m['froze'] == '1':
            continue
        a = d.split('->')[0]; b = 'builtin' if a == 'retail' else 'retail'
        for h in ('raw', 'app'):
            x = loads.get((f'{a}->{b}', h, at))
            if not x:
                continue
            eq, run = map(int, x['pictures_equal'].split('/'))
            k = (f'{a}->{b}', h)
            total[k + ('states',)] += 1
            total[k + ('froze',)] += x['froze'] == '1'
            total[k + ('refused',)] += x.get('verdict') == '4'   # GBA_STATE_BIOS_REFUSE
            total[k + ('all pictures equal',)] += x['froze'] == '0' and eq == run
            total[k + ('differs within 10 frames',)] += x['froze'] == '0' and int(x['first_diff']) < 10 and eq != run
for d in sorted({k[0] for k in total}):
    for h in ('raw', 'app'):
        row = {k[2]: v for k, v in total.items() if k[:2] == (d, h)}
        if row:
            print(d, h, ', '.join(f'{k} {v}' for k, v in row.items()))
PY
