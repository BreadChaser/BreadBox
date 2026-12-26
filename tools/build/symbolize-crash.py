#!/usr/bin/env python3
"""Symbolize 3DS crash addresses or Luma3DS crash dumps across APP.elf,
boot-loaded resident modules (0x0d100000+), and menu overlays (0x0d000000+).

Usage:
  symbolize-crash.py APP.elf [--modules APP.modules.json] [0x0d100158 ...]
  symbolize-crash.py APP.elf [--modules APP.modules.json] --luma-dump crash.dmp
"""
import argparse
import bisect
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

ADDR2LINE_CANDIDATES = [
    os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM') + '/bin/arm-none-eabi-addr2line',
    'arm-none-eabi-addr2line',
]
LUMA_MAGIC = (0xDEADC0DE, 0xDEADCAFE)
EXC_TYPES = {0: 'FIQ', 1: 'Undefined instruction', 2: 'Prefetch abort', 3: 'Data abort'}


def find_addr2line():
    for cand in ADDR2LINE_CANDIDATES:
        p = Path(cand)
        if p.is_file() or (os.sep not in cand):
            try:
                subprocess.run([cand, '--version'], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, check=True)
                return cand
            except (OSError, subprocess.SubprocessError):
                continue
    return None


def parse_map_symbols(map_path):
    """Parse sorted [(addr, name)] from a GNU ld -Map file for fallback symbolization."""
    syms = []
    if not map_path or not Path(map_path).is_file():
        return syms
    pat = re.compile(r'^\s+0x([0-9a-fA-F]{8,16})\s+([A-Za-z_][A-Za-z0-9_.$]*)\s*$')
    for line in Path(map_path).read_text(errors='replace').splitlines():
        m = pat.match(line)
        if m:
            addr = int(m.group(1), 16)
            name = m.group(2)
            if not name.startswith('__overlay_') and not name.startswith('$'):
                syms.append((addr, name))
    syms.sort()
    return syms


def lookup_map(syms, pc):
    if not syms:
        return None
    addrs = [a for a, _ in syms]
    idx = bisect.bisect_right(addrs, pc) - 1
    if idx < 0:
        return None
    base, name = syms[idx]
    off = pc - base
    if off > 0x10000:
        return None
    return f'{name}+{off:#x}'


def addr2line_one(tool, elf, pc):
    if not tool or not elf or not Path(elf).is_file():
        return None
    try:
        r = subprocess.run([tool, '-f', '-C', '-i', '-e', str(elf), f'0x{pc:x}'],
                           capture_output=True, text=True, timeout=30, check=True)
    except (OSError, subprocess.SubprocessError):
        return None
    lines = r.stdout.splitlines()
    frames = []
    for i in range(0, len(lines) - 1, 2):
        fn, loc = lines[i].strip(), lines[i + 1].strip()
        if fn != '??' or loc != '??:0':
            frames.append(f'{fn} ({loc})')
    return ' <- '.join(frames) if frames else None


def resolve_path(tree, rel_or_abs):
    p = Path(rel_or_abs)
    return p if p.is_absolute() else (tree / p)


def load_regions(app_elf, modules_json=None):
    app_elf = Path(app_elf).resolve()
    mpath = Path(modules_json).resolve() if modules_json else app_elf.with_suffix('.modules.json')
    tree = app_elf.parents[2] if (app_elf.parent.name == '3ds' and app_elf.parent.parent.name == 'build') else app_elf.parent
    regions = []
    app_range = (0x00100000, 0x02000000)
    if mpath.is_file():
        data = json.loads(mpath.read_text())
        if 'app_range' in data and len(data['app_range']) == 2:
            app_range = (int(data['app_range'][0], 0), int(data['app_range'][1], 0))
        for img in data.get('images', []):
            base = int(img['base'], 0)
            end = int(img.get('mem_end') or img.get('max_end'), 0)
            regions.append({
                'label': f'{img.get("kind", "overlay")}:{img["name"]}',
                'base': base,
                'end': end,
                'elf': resolve_path(tree, img['elf']),
                'map': resolve_path(tree, img['map']),
                'rev': img.get('rev'),
                'syms': None,
            })
        app_rev = data.get('app_rev')
    else:
        app_rev = None
    regions.insert(0, {
        'label': 'app',
        'base': app_range[0],
        'end': app_range[1],
        'elf': app_elf,
        'map': app_elf.with_suffix('.map'),
        'rev': app_rev,
        'syms': None,
    })
    return regions


def symbolize_pc(pc, regions, tool):
    hits = []
    for reg in regions:
        if reg['base'] <= pc < reg['end']:
            res = addr2line_one(tool, reg['elf'], pc)
            if not res:
                if reg['syms'] is None:
                    reg['syms'] = parse_map_symbols(reg['map'])
                res = lookup_map(reg['syms'], pc)
            hits.append(f'[{reg["label"]}] {res or "??"}')
    if hits:
        return ' | '.join(hits)
    return '[unmapped] ??'


def parse_luma_dump(path):
    """Parse Luma3DS v1.x crash dump header (regs r0-r15, cpsr, dfsr/ifsr/far, stack words)."""
    blob = Path(path).read_bytes()
    if len(blob) < 0x74:
        raise ValueError(f'{path}: too short for Luma crash dump ({len(blob)} B)')
    m0, m1, ver, proc, exc_type, _, code_sz, stack_sz, extra_sz = struct.unpack_from('<9I', blob, 0)
    if (m0, m1) != LUMA_MAGIC:
        raise ValueError(f'{path}: bad Luma magic {m0:#x} {m1:#x}')
    regs = struct.unpack_from('<20I', blob, 0x24)
    pc = regs[15]
    lr = regs[14]
    sp = regs[13]
    cpsr = regs[16]
    far = regs[19]
    stack_off = 0x24 + 20 * 4 + code_sz
    stack_words = []
    if stack_off + stack_sz <= len(blob):
        for off in range(0, stack_sz - 3, 4):
            stack_words.append(struct.unpack_from('<I', blob, stack_off + off)[0])
    return {
        'version': ver,
        'processor': 'ARM11' if proc == 11 else f'proc-{proc}',
        'type': EXC_TYPES.get(exc_type, f'type-{exc_type}'),
        'pc': pc, 'lr': lr, 'sp': sp, 'cpsr': cpsr, 'far': far,
        'stack_words': stack_words,
    }


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('app_elf', help='Path to BreadBox.elf')
    ap.add_argument('--modules', help='Path to BreadBox.modules.json (defaults to <app_elf>.modules.json)')
    ap.add_argument('--luma-dump', help='Luma3DS crash dump (.dmp) to decode and symbolize')
    ap.add_argument('pcs', nargs='*', help='Hex PC addresses to symbolize (e.g. 0x0d100158)')
    args = ap.parse_args(argv)

    regions = load_regions(args.app_elf, args.modules)
    tool = find_addr2line()

    if args.luma_dump:
        info = parse_luma_dump(args.luma_dump)
        print(f'{info["processor"]} {info["type"]}  PC={info["pc"]:#010x} LR={info["lr"]:#010x} '
              f'SP={info["sp"]:#010x} FAR={info["far"]:#010x}')
        print(f'  PC  {info["pc"]:#010x}  {symbolize_pc(info["pc"], regions, tool)}')
        print(f'  LR  {info["lr"]:#010x}  {symbolize_pc(info["lr"], regions, tool)}')
        seen = set()
        for w in info['stack_words']:
            if w in seen:
                continue
            if any(r['base'] <= w < r['end'] for r in regions):
                seen.add(w)
                print(f'  STK {w:#010x}  {symbolize_pc(w, regions, tool)}')

    for raw in args.pcs:
        pc = int(raw, 16) if not raw.startswith(('0x', '0X')) else int(raw, 16)
        print(f'{pc:#010x}  {symbolize_pc(pc, regions, tool)}')


if __name__ == '__main__':
    main()
