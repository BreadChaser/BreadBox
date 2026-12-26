#!/usr/bin/env python3
"""Enforce BreadBox's per-system x per-model memory budgets & reserve pool invariants:
1. Compiles and runs tests/memory_budgets/check.c (ASan + UBSan) under the
   shipping folders_on profile (BB_NEW_GAME_FOLDERS=1) against fixed_loader.h,
   heap_split.h, and mem_limits.h.
2. Audits every MEMREGION_APPLICATION consumer outside the app heaps directly from
   source and build/3ds/core-first.ld (never hand-written constants), including a
   negative control proving an 11 MiB reserve fails on folders_on Old 3DS.
3. Audits live system descriptor .budget declarations in systems/*/sys_*.c and
   C2D_TextBufNew() glyph ceiling in app/ui/ui.c.
4. Validates the checked-in real BB_MEM_MAP=1 measured baseline
   (tests/memory_budgets/measured-baseline.json) — plus any extra --check-summary
   files — against bb_mem_budgets.h, including Citro2D per-frame vertex, index,
   and glyph peaks and zero C2D buffer drops.

How to re-measure and refresh measured-baseline.json:
  1. make BB_MEM_MAP=1 cia
  2. Run headless Azahar (or console remote `memmap`) on Old and New 3DS to capture
     Home, PS1, GBA summaries and busy-screen C2D peaks (PSX3D/Room/Simple/CJK/Pause).
  3. python3 tests/memory_budgets/check.py \\
         --check-summary old_80mb path/to/old-summary.json \\
         --check-summary new_124mb path/to/new-summary.json
  4. Update tests/memory_budgets/measured-baseline.json and tighten margins in
     tests/memory_budgets/bb_mem_budgets.h.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUDGETS_H = ROOT / 'tests/memory_budgets/bb_mem_budgets.h'
BASELINE_JSON = ROOT / 'tests/memory_budgets/measured-baseline.json'
REQUIRED_RESERVE_MARGIN = 256 * 1024
ALLOWED_ALLOC_FILES = {
    'app/ui/main.c',
    'platform/3ds/bb_fixed_loader.c',
    'core/frontend/libretro.c',
}


def parse_budgets_header():
    txt = BUDGETS_H.read_text()
    rows = {}
    scene = None
    for line in txt.splitlines():
        m = re.search(r'^\s*\[BB_SCENE_([A-Z0-9]+)\]\s*=\s*\{', line)
        if m and m.group(1) != 'COUNT':
            scene = m.group(1).lower()
            rows[scene] = {}
            continue
        m = re.search(
            r'\[BB_BUDGET_([A-Z0-9_]+)\]\s*=\s*\{\s*(true|false)\s*,\s*(true|false)\s*,\s*([^,]+),\s*(\d+)u?,\s*(\d+)u?,\s*(\d+)u?,\s*(\d+)u?,\s*(\d+)u?,\s*(\d+)u?\s*\}',
            line,
        )
        if m and scene:
            model = m.group(1).lower()
            rows[scene][model] = {
                'supported': m.group(2) == 'true',
                'measured': m.group(3) == 'true',
                'heap_used_kib_max': int(m.group(5)),
                'linear_used_kib_max': int(m.group(6)),
                'vram_used_kib_max': int(m.group(7)),
                'exec_arena_kib_max': int(m.group(8)),
                'min_heap_largest_kib': int(m.group(9)),
                'min_linear_free_kib': int(m.group(10)),
            }
    assert len(rows) == 6, f'expected 6 scenes in bb_mem_budgets.h, got {sorted(rows)}'

    def grab_u32(name):
        m = re.search(rf'#define\s+{name}\s+(\d+)u?', txt)
        assert m, f'missing #define {name} in bb_mem_budgets.h'
        return int(m.group(1))

    limits = {
        'static_prog_max': grab_u32('BB_MEM_STATIC_PROG_MAX'),
        'c2d_vtx_peak_max': grab_u32('BB_MEM_C2D_VTX_PEAK_MAX'),
        'c2d_idx_peak_max': grab_u32('BB_MEM_C2D_IDX_PEAK_MAX'),
        'c2d_glyph_peak_max': grab_u32('BB_MEM_C2D_GLYPH_PEAK_MAX'),
    }
    return rows, limits


def audit_reserve_pool():
    """Derive all MEMREGION_APPLICATION reserve consumers from source & linker script."""
    found = set()
    for d in ('core', 'app', 'platform', 'systems', 'modules'):
        base = ROOT / d
        if not base.is_dir():
            continue
        for p in base.rglob('*.[ch]'):
            t = p.read_text(errors='ignore')
            if 'svcControlMemory' in t and 'MEMOP_ALLOC' in t:
                found.add(str(p.relative_to(ROOT)))
    if found != ALLOWED_ALLOC_FILES:
        return [f'MEMOP_ALLOC callers mismatch: got {sorted(found)}, expected {sorted(ALLOWED_ALLOC_FILES)}']

    psxmem = (ROOT / 'core/libpcsxcore/psxmem.c').read_text()
    maps = {}
    for m in re.finditer(r'psxMap\(\s*0x[0-9a-fA-F]+\s*,\s*(0x[0-9a-fA-F]+)\s*,\s*\d+\s*,\s*(MAP_TAG_\w+)\s*\)', psxmem):
        sz, tag = int(m.group(1), 16), m.group(2)
        maps['psxM_ram' if tag == 'MAP_TAG_RAM' else f'{tag}_{sz:#x}'] = (
            max(maps.get('psxM_ram', 0), sz) if tag == 'MAP_TAG_RAM' else sz
        )
    dyn = (ROOT / 'core/libpcsxcore/new_dynarec/pcsxmem.c').read_text()
    ml = re.search(r'psxMap\(\s*0x[0-9a-fA-F]+\s*,\s*(0x[0-9a-fA-F]+)\s*\*\s*sizeof\(mem_readtab\[0\]\)\s*,\s*\d+\s*,\s*MAP_TAG_LUTS\s*\)', dyn)
    assert ml, 'missing MAP_TAG_LUTS in pcsxmem.c'
    maps['MAP_TAG_LUTS'] = int(ml.group(1), 16) * 4
    ps1_total = sum(maps.values())

    fl = (ROOT / 'include/breadbox/fixed_loader.h').read_text()
    ov = int(re.search(r'BB_OVERLAY_SLOT_BYTES\s*=\s*(\d+)u?\s*\*\s*1024u?', fl).group(1)) * 1024
    ingame = int(re.search(r'BB_INGAME_IMAGE_MAX_BYTES\s*=\s*(\d+)u?\s*\*\s*1024u?', fl).group(1)) * 1024
    mods = [int(x) * 1024 for x in re.findall(r'BB_RESIDENT_MODULE_MAX_BYTES\s*=\s*(\d+)u?\s*\*\s*1024u?', fl)]
    assert len(mods) >= 1
    mod_caps = {'folders_on': mods[0]}

    ld = (ROOT / 'build/3ds/core-first.ld').read_text()
    bss_end = int(re.search(r'\.bb_bss_padding\b.*?MAX\(ABSOLUTE\(0x([0-9a-fA-F]+)\)', ld).group(1), 16)
    static_elf = (bss_end - 0x100000 + 0xfff) & ~0xfff

    hs = (ROOT / 'include/breadbox/heap_split.h').read_text()
    expr = re.search(r'#define\s+BB_SPLIT_RESERVE\s+(.+)', hs).group(1).split('/*')[0].strip()
    expr = re.sub(r'(\d+)u\b', r'\1', expr.replace('BB_SPLIT_MIB', str(1024 * 1024)))
    reserve_bytes = int(eval(expr, {'__builtins__': {}}, {}))

    def sim(remaining, limit, reserve):
        MB = 1024 * 1024
        surplus = (limit - 64 * MB) if (64 * MB < limit <= 100 * MB) else 0
        if remaining < 19 * MB + 8 * MB + reserve:
            surplus = 0
        base = remaining - surplus
        linear_max = 32 * MB if limit > 100 * MB else 24 * MB
        linear = min(min(max(base // 3, 19 * MB), linear_max), remaining)
        need = linear + 8 * MB + reserve
        heap = (base - linear - reserve) if base > need else 8 * MB
        if surplus:
            if base < need:
                surplus = remaining - need
            more = ((surplus // 3) * 2) & ~0xfff
            if linear + more > 32 * MB:
                more = max(0, 32 * MB - linear)
            linear += more
            heap += surplus - more
        heap = min(heap, 64 * MB)
        if heap + linear > remaining:
            heap = remaining - linear
        return (heap & ~0xfff), (linear & ~0xfff)

    def check_res(res):
        MB = 1024 * 1024
        fails = []
        for prof, mod_max in mod_caps.items():
            peak = ps1_total + mod_max + ov + ingame
            for mname, limit in (('old_64mb', 64 * MB), ('old_80mb', 80 * MB), ('new_124mb', 124 * MB)):
                rem = (limit - static_elf - 1 * MB) & ~0xfff
                h, l = sim(rem, limit, res)
                unalloc = rem - h - l
                if unalloc - peak < REQUIRED_RESERVE_MARGIN:
                    fails.append(f'{prof}/{mname}: unalloc={unalloc//1024}K < peak={peak//1024}K + 256K')
        return fails

    # Negative control: prove 11 MiB fails on folders_on Old 3DS (48 KiB short once resident module is counted)
    neg = check_res(11 * 1024 * 1024)
    assert any('folders_on/old_80mb' in f for f in neg), f'negative control failed for 11 MiB: {neg}'
    return check_res(reserve_bytes)


def audit_c2d_capacities(base):
    """Resolve live C2D_TextBufNew() and C2D_Init() capacities from ui.c / ui.h / video.c
    (never silently skipped when macro constants are used) and verify >= 2.0x headroom
    above the measured busy-screen peaks in measured-baseline.json."""
    failures = []
    ui_c = (ROOT / 'app/ui/ui.c').read_text()
    ui_h = (ROOT / 'include/breadbox/ui.h').read_text()

    def resolve_macro_or_int(token, header_txt):
        if token.isdigit():
            return int(token)
        dm = re.search(rf'#define\s+{re.escape(token)}\s+(\d+)u?\b', header_txt)
        return int(dm.group(1)) if dm else None

    tm = re.search(r'void ui_init\(void\)\s*\{[^}]*C2D_TextBufNew\(\s*([A-Za-z0-9_]+)\s*\)', ui_c, re.S)
    if not tm:
        return ['app/ui/ui.c: could not parse C2D_TextBufNew(...) in ui_init()']
    glyph_cap = resolve_macro_or_int(tm.group(1), ui_h)
    if glyph_cap is None:
        return [f'include/breadbox/ui.h: could not resolve glyph cap macro {tm.group(1)}']
    if glyph_cap > 8192:
        failures.append(f'ui_init C2D_TextBufNew({tm.group(1)}={glyph_cap}) exceeds 8192-glyph upper cap')

    # Resolve C2D object capacity: UI_C2D_MAX_OBJECTS in ui.h if present, else C2D_Init in video.c.
    om = re.search(r'#define\s+UI_C2D_MAX_OBJECTS\s+(\d+)u?\b', ui_h)
    if om:
        obj_cap = int(om.group(1))
    else:
        vc = (ROOT / 'platform/3ds/video.c').read_text()
        vm = re.search(r'C2D_Init\(\s*(\d+)\s*\)', vc)
        if not vm:
            return ['platform/3ds/video.c: could not parse C2D_Init(...)']
        obj_cap = int(vm.group(1))
    vtx_cap, idx_cap = obj_cap * 4, obj_cap * 6

    # Measure worst peaks from checked-in busy-screen baseline and require >= 2.0x headroom.
    max_v = max_i = max_g = 0
    for screens in base.get('c2d_busy', {}).values():
        for row in screens.values():
            max_v = max(max_v, row.get('vtx_peak', 0))
            max_i = max(max_i, row.get('idx_peak', 0))
            max_g = max(max_g, row.get('glyph_peak', 0))
    if max_g == 0 or max_v == 0 or max_i == 0:
        failures.append('measured-baseline.json c2d_busy peaks are missing or zero')
    else:
        if glyph_cap < max_g * 2:
            failures.append(f'C2D glyph cap {glyph_cap} < 2x measured peak {max_g} (need >= {max_g * 2})')
        if vtx_cap < max_v * 2:
            failures.append(f'C2D vertex cap {vtx_cap} < 2x measured peak {max_v} (need >= {max_v * 2})')
        if idx_cap < max_i * 2:
            failures.append(f'C2D index cap {idx_cap} < 2x measured peak {max_i} (need >= {max_i * 2})')
    return failures


def audit_system_descriptors(budgets):
    files = {
        'ps1': ROOT / 'systems/ps1/sys_ps1.c',
        'gba': ROOT / 'systems/gba/sys_gba.c',
        'gb': ROOT / 'systems/gb/sys_gb.c',
        'nes': ROOT / 'systems/nes/sys_nes.c',
        'snes': ROOT / 'systems/snes/sys_snes.c',
    }
    failures = []
    for sys_id, path in files.items():
        src = path.read_text()
        m = re.search(r'\.budget\s*=\s*\{(.+?)\}(?:\s*,|\s*\})', src, re.S)
        if not m:
            failures.append(f'{path.relative_to(ROOT)}: missing .budget declaration')
            continue
        block = m.group(1)
        for hm in re.finditer(r'\.heap_kib\s*=\s*(\d+)(?:\s*\*\s*(\d+))?', block):
            val = int(hm.group(1)) * (int(hm.group(2)) if hm.group(2) else 1)
            cap = max(v['heap_used_kib_max'] for v in budgets[sys_id].values() if v['supported'])
            if val > cap:
                failures.append(f'{sys_id}: declared launch heap_kib={val} exceeds budget max {cap}')
        for lm in re.finditer(r'\.linear_kib\s*=\s*(\d+)(?:\s*\*\s*(\d+))?', block):
            val = int(lm.group(1)) * (int(lm.group(2)) if lm.group(2) else 1)
            cap = max(v['linear_used_kib_max'] for v in budgets[sys_id].values() if v['supported'])
            if val > cap:
                failures.append(f'{sys_id}: declared launch linear_kib={val} exceeds budget max {cap}')
        for em in re.finditer(r'\.exec_kib\s*=\s*(\d+)', block):
            val = int(em.group(1))
            cap = max(v['exec_arena_kib_max'] for v in budgets[sys_id].values() if v['supported'])
            if val > cap:
                failures.append(f'{sys_id}: declared exec_kib={val} exceeds budget max {cap}')
    return failures


def check_summary_dict(data, model_key, budgets, limits):
    key = model_key.lower().removesuffix('mb')
    failures = []
    for scene in ('home', 'ps1', 'gba', 'gb', 'nes', 'snes'):
        if scene not in data or data[scene].get('skipped'):
            continue
        row = data[scene]
        b = budgets[scene][key]
        if not b['supported']:
            continue
        prog_kib = (row['prog_rx'] + row['prog_ro'] + row['prog_rw']) // 1024
        heap_used_kib = row['heap_used'] // 1024
        heap_lg_kib = row['heap_largest'] // 1024
        lin_used_kib = row['linear_used'] // 1024
        lin_free_kib = row['linear_free'] // 1024
        vram_used_kib = row['vram_used'] // 1024
        if prog_kib > limits['static_prog_max']:
            failures.append(f'{model_key}/{scene}: static prog {prog_kib}K > {limits["static_prog_max"]}K')
        if heap_used_kib > b['heap_used_kib_max']:
            failures.append(f'{model_key}/{scene}: heap_used {heap_used_kib}K > {b["heap_used_kib_max"]}K')
        if heap_lg_kib < b['min_heap_largest_kib']:
            failures.append(f'{model_key}/{scene}: heap_largest {heap_lg_kib}K < {b["min_heap_largest_kib"]}K')
        if lin_used_kib > b['linear_used_kib_max']:
            failures.append(f'{model_key}/{scene}: linear_used {lin_used_kib}K > {b["linear_used_kib_max"]}K')
        if lin_free_kib < b['min_linear_free_kib']:
            failures.append(f'{model_key}/{scene}: linear_free {lin_free_kib}K < {b["min_linear_free_kib"]}K')
        if vram_used_kib > b['vram_used_kib_max']:
            failures.append(f'{model_key}/{scene}: vram_used {vram_used_kib}K > {b["vram_used_kib_max"]}K')
        # C2D peak and zero-drop check on every checkpoint
        if row.get('c2d_vtx_peak', 0) > limits['c2d_vtx_peak_max']:
            failures.append(f'{model_key}/{scene}: c2d_vtx_peak {row["c2d_vtx_peak"]} > {limits["c2d_vtx_peak_max"]}')
        if row.get('c2d_idx_peak', 0) > limits['c2d_idx_peak_max']:
            failures.append(f'{model_key}/{scene}: c2d_idx_peak {row["c2d_idx_peak"]} > {limits["c2d_idx_peak_max"]}')
        if row.get('c2d_glyph_peak', 0) > limits['c2d_glyph_peak_max']:
            failures.append(f'{model_key}/{scene}: c2d_glyph_peak {row["c2d_glyph_peak"]} > {limits["c2d_glyph_peak_max"]}')
        if row.get('c2d_drops', 0) != 0:
            failures.append(f'{model_key}/{scene}: c2d_drops={row["c2d_drops"]} (must be 0)')
    return failures


def check_c2d_busy_dict(c2d_busy, limits):
    failures = []
    for model, screens in c2d_busy.items():
        for screen, row in screens.items():
            vp = row.get('vtx_peak', 0)
            ip = row.get('idx_peak', 0)
            gp = row.get('glyph_peak', 0)
            dr = row.get('drops', 0)
            if vp > limits['c2d_vtx_peak_max']:
                failures.append(f'c2d/{model}/{screen}: vtx_peak {vp} > {limits["c2d_vtx_peak_max"]}')
            if ip > limits['c2d_idx_peak_max']:
                failures.append(f'c2d/{model}/{screen}: idx_peak {ip} > {limits["c2d_idx_peak_max"]}')
            if gp > limits['c2d_glyph_peak_max']:
                failures.append(f'c2d/{model}/{screen}: glyph_peak {gp} > {limits["c2d_glyph_peak_max"]}')
            if dr != 0:
                failures.append(f'c2d/{model}/{screen}: drops={dr} (must be 0)')
    return failures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check-summary', action='append', nargs=2, metavar=('MODEL', 'JSON'),
                    help='Validate measured BB_MEM_MAP summary JSON (MODEL in old_64mb, old_80mb, new_124mb)')
    args = ap.parse_args()

    # Compile and run C invariant table under the shipping folders_on profile (=1)
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        bin_path = Path(tmp) / 'check_folders_on'
        subprocess.run([
            'cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g',
            '-DBB_NEW_GAME_FOLDERS=1',
            '-I' + str(ROOT / 'tests/memory_budgets'),
            '-I' + str(ROOT / 'include/breadbox'),
            str(ROOT / 'tests/memory_budgets/check.c'),
            '-o', str(bin_path),
        ], check=True)
        subprocess.run([str(bin_path)], check=True)

    budgets, limits = parse_budgets_header()
    failures = []
    failures.extend(audit_reserve_pool())
    failures.extend(audit_system_descriptors(budgets))

    # Always validate the checked-in measured baseline JSON (Old 80 + New 124 + busy C2D peaks)
    assert BASELINE_JSON.is_file(), f'missing {BASELINE_JSON}'
    base = json.loads(BASELINE_JSON.read_text())
    failures.extend(audit_c2d_capacities(base))
    for model_key, summary in base.get('models', {}).items():
        failures.extend(check_summary_dict(summary, model_key, budgets, limits))
    if 'c2d_busy' in base:
        failures.extend(check_c2d_busy_dict(base['c2d_busy'], limits))
    else:
        failures.append('measured-baseline.json missing c2d_busy section')

    for model_key, jpath in (args.check_summary or []):
        failures.extend(check_summary_dict(json.loads(Path(jpath).read_text()), model_key, budgets, limits))

    if failures:
        print('FAIL memory-budgets:\n  ' + '\n  '.join(failures), file=sys.stderr)
        sys.exit(1)
    print('memory budgets audit: PASS (derived reserve + negative 11 MiB control, descriptors, measured baseline + C2D peaks)')


if __name__ == '__main__':
    main()
