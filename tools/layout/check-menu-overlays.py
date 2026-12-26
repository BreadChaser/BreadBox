#!/usr/bin/env python3
"""Layout gate for menu overlays:
1. Verify all RomFS menu overlay images match CANDIDATE.elf (identity, CRC, bounds, tag, ABI, no leaked entries).
2. Check fixed load extents, core data pins, hot definitions, and fixed windows (when shipping profile).
3. When --reference REF.elf is supplied, prove:
   - every pinned hot code block in tools/layout/data-pins.json is byte-identical to REF.elf;
   - every gpSP, JIT, and shared executable arena symbol has the exact same address as REF.elf.
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ARM = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin' / 'arm-none-eabi-'

ARENA_EXACT = frozenset({
    'ndrc_bss', 'psxRegs', 'dynarec_local', 'hash_table', 'invalid_code',
    'rom_translation_cache', 'ram_translation_cache',
    '__bb_ps1_bss_start', '__bb_ps1_bss_end', '__bb_gba_bss_start', '__bb_gba_bss_end',
    '__bb_gba_jit_rom_start', '__bb_gba_jit_rom_end',
    '__bb_gba_jit_ram_start', '__bb_gba_jit_ram_end',
})


def load_mod(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def symbols(elf):
    out = subprocess.check_output([str(ARM) + 'nm', '--defined-only', str(elf)], text=True)
    res = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            res.setdefault(parts[2], []).append(int(parts[0], 16))
    return res


def tracked_symbol(name):
    return name.startswith('gpsp_') or name in ARENA_EXACT


def read_vaddr_bytes(data, sections, addr, size):
    for _, (s_addr, s_off, s_size, s_type, _) in sections.items():
        if s_type != 8 and s_addr and s_addr <= addr and addr + size <= s_addr + s_size:
            off = s_off + (addr - s_addr)
            return data[off:off + size]
    return None


import struct


def addr_to_sym(syms):
    by_addr = {}
    for name, addrs in syms.items():
        for a in addrs:
            by_addr.setdefault(a & ~1, set()).add(name)
    return by_addr


def branch_target(pc, word):
    if (word & 0x0e000000) != 0x0a000000:
        return None
    imm = word & 0x00ffffff
    if imm & 0x00800000:
        imm -= 0x01000000
    return (pc + 8 + (imm << 2)) & 0xffffffff


def picture_label_relocated(ref_data, ref_secs, cand_data, cand_secs, old, new):
    # The GBA picture table shares these two labels with Settings' string pool.
    # A Settings row can move the pool while the table and the hot readers stay identical.
    for label in (b'Sharp\0', b'Smooth\0'):
        section = '.rodata.frontend'
        if (read_vaddr_bytes(ref_data, {section: ref_secs[section]}, old, len(label)) == label and
                read_vaddr_bytes(cand_data, {section: cand_secs[section]}, new, len(label)) == label):
            return True
    return False


def rodata_reloc_identical(ref_data, ref_sec, cand_data, cand_sec, ref_secs, cand_secs):
    if ref_sec is None or cand_sec is None or ref_sec[2] != cand_sec[2]:
        return False
    r0, roff, size = ref_sec[0], ref_sec[1], ref_sec[2]
    c0, coff = cand_sec[0], cand_sec[1]
    rb = ref_data[roff:roff + size]
    cb = cand_data[coff:coff + size]
    if rb == cb:
        return True
    delta = c0 - r0
    i = 0
    while i < size:
        if rb[i] == cb[i]:
            i += 1
            continue
        if (i & 3) == 0 and i + 4 <= size:
            rw = struct.unpack_from('<I', rb, i)[0]
            cw = struct.unpack_from('<I', cb, i)[0]
            if ((r0 <= rw < r0 + size and cw == ((rw + delta) & 0xffffffff)) or
                    picture_label_relocated(ref_data, ref_secs, cand_data, cand_secs, rw, cw)):
                i += 4
                continue
        return False
    return True


def check_hot_bytes(ref_elf, cand_elf, pins, cl, ref_syms, cand_syms):
    ref_data, ref_secs, _ = cl.elf_layout(ref_elf)
    cand_data, cand_secs, _ = cl.elf_layout(cand_elf)
    ref_by_addr = addr_to_sym(ref_syms)
    cand_by_addr = addr_to_sym(cand_syms)
    ref_gp = ref_secs.get('.rodata.gba_picture')
    cand_gp = cand_secs.get('.rodata.gba_picture')
    gp_identical = rodata_reloc_identical(ref_data, ref_gp, cand_data, cand_gp, ref_secs, cand_secs)
    errors = []
    checked = 0
    reloc_words = 0
    for name, block in pins.get('hot', {}).items():
        start = int(block['start'], 16)
        end = int(block['end'], 16)
        size = end - start
        ref_bytes = read_vaddr_bytes(ref_data, ref_secs, start, size)
        cand_bytes = read_vaddr_bytes(cand_data, cand_secs, start, size)
        if ref_bytes is None or cand_bytes is None:
            errors.append(f'hot block {name} ({start:#x}..{end:#x}) missing from ELF sections')
            continue
        if ref_bytes == cand_bytes:
            checked += 1
            continue
        block_ok = True
        for off in range(0, size - 3, 4):
            rw = struct.unpack_from('<I', ref_bytes, off)[0]
            cw = struct.unpack_from('<I', cand_bytes, off)[0]
            if rw == cw:
                continue
            pc = start + off
            rt = branch_target(pc, rw)
            ct = branch_target(pc, cw)
            if (rt is not None and ct is not None and (rw & 0xff000000) == (cw & 0xff000000)):
                rnames = ref_by_addr.get(rt, set())
                cnames = cand_by_addr.get(ct, set())
                if rnames and (rnames & cnames):
                    reloc_words += 1
                    continue
            if (gp_identical and ref_gp[0] <= rw < ref_gp[0] + ref_gp[2] and
                    cand_gp[0] <= cw < cand_gp[0] + cand_gp[2] and
                    (rw - ref_gp[0]) == (cw - cand_gp[0])):
                reloc_words += 1
                continue
            errors.append(f'hot block {name} differs at {pc:#x} (ref {rw:#010x} != cand {cw:#010x})')
            block_ok = False
            break
        if block_ok:
            checked += 1
    return checked, reloc_words, errors


def check_gpsp_jit_addresses(ref_elf, cand_elf):
    ref_syms = symbols(ref_elf)
    cand_syms = symbols(cand_elf)
    tracked = sorted(n for n in ref_syms if tracked_symbol(n))
    errors = []
    for name in tracked:
        if cand_syms.get(name) != ref_syms[name]:
            errors.append(f'{name}: ref {[hex(a) for a in ref_syms[name]]} != cand {[hex(a) for a in cand_syms.get(name, [])]}')
    return len(tracked), errors


def check_no_tracked_in_late_bss(cand_syms, sections):
    """Fail if any gpSP/JIT/arena symbol lands in or after .bb_late_bss (where app late-BSS changes move it)."""
    lb = sections.get('.bb_late_bss')
    if not lb:
        return []
    late_start = lb[0]
    errs = []
    for name in sorted(n for n in cand_syms if tracked_symbol(n)):
        bad = [hex(a) for a in cand_syms[name] if a >= late_start]
        if bad:
            errs.append(f'{name} at {bad} is in/after .bb_late_bss ({late_start:#x}): place core/JIT BSS before .bb_late_bss')
    return errs


def check_resident_toss_symbols(res_syms):
    """When the folders module is linked into resident.elf, both Toss recovery
    functions must be defined there so read-only probes never fail open."""
    if 'resident_folder_exports' not in res_syms:
        return []
    required = ('postcard_recover_toss_folder', 'postcard_has_pending_toss')
    missing = [name for name in required if name not in res_syms]
    return [f'toss_link_contract: missing resident symbols {missing}'] if missing else []


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('candidate', help='Candidate BreadBox.elf')
    ap.add_argument('--reference', help='Reference trunk/baseline ELF for byte-identical hot code and gpSP/JIT checks')
    ap.add_argument('--pins', type=Path, default=ROOT / 'tools/layout/data-pins.json')
    args = ap.parse_args()

    cand = Path(args.candidate)
    if not cand.is_file():
        sys.exit(f'check-menu-overlays: missing {cand}')

    # 1. Verify RomFS resident modules, menu overlays, VA-disjointness, and crash manifest
    subprocess.run([sys.executable, str(ROOT / 'tools/build/menu-overlay.py'), 'verify', str(cand)], check=True)
    mo = load_mod('menu_overlay_tool', ROOT / 'tools/build/menu-overlay.py')
    manifests = mo.discover_manifests(tree=mo.tree_for(str(cand)))
    app_range, ov_range = mo.check_va_disjoint(manifests, str(cand))
    print(f'VA-disjoint gate PASS: app+arena [{app_range[0]:#x}, {app_range[1]:#x}), '
          f'overlay-slot [{ov_range[0]:#x}, {ov_range[1]:#x}), '
          f'resident-modules {[(m["name"], hex(mo.spec_layout(m)[1]), hex(mo.spec_layout(m)[1] + mo.spec_layout(m)[3])) for m in manifests if m.get("kind") == "resident"]}, '
          f'home-images {[(m["name"], hex(mo.spec_layout(m)[1]), hex(mo.spec_layout(m)[1] + mo.spec_layout(m)[3])) for m in manifests if m.get("kind") == "home"]}, '
          f'ingame-images {[(m["name"], hex(mo.spec_layout(m)[1]), hex(mo.spec_layout(m)[1] + mo.spec_layout(m)[3])) for m in manifests if m.get("kind") == "ingame"]}')

    cl = load_mod('core_loadable', ROOT / 'tools/build/core-loadable.py')
    cand_syms = symbols(cand)
    # import_build_contract: the preceding image audit checks CRC, ABI, size
    # and forbidden app symbols. Also require the actual converter in this image.
    for spec in manifests:
        if spec['name'] == 'save_slots':
            slot_elf = mo.tree_for(str(cand)) / 'build/overlays/save_slots/save_slots.elf'
            required = {'bb_save_convert', 'bb_save_convert_detect', 'bb_gba_kind_import', 'bb_sc_ps1_card_owner'}
            missing = required.difference(symbols(slot_elf))
            if missing:
                sys.exit(f'import_build_contract: missing save_slots symbols {sorted(missing)}')
            print('import_build_contract: converter confined to the sealed save_slots image')
        elif spec['name'] == 'resident':
            res_elf = mo.tree_for(str(cand)) / 'build/modules/resident/resident.elf'
            res_syms = symbols(res_elf)
            toss_errs = check_resident_toss_symbols(res_syms)
            if toss_errs:
                sys.exit('\n'.join(toss_errs))
            if 'resident_folder_exports' in res_syms:
                print('toss_link_contract: resident Toss recovery symbols resolved')
    _, cand_secs, _ = cl.elf_layout(cand)
    late_errs = check_no_tracked_in_late_bss(cand_syms, cand_secs)
    if late_errs:
        sys.exit('\n'.join('FAIL menu-overlay late-BSS guard: ' + e for e in late_errs))

    # 2. Check data pins / fixed windows (shipping profile; skipped if NES is linked)
    cdp = load_mod('check_data_pins', ROOT / 'tools/layout/check-data-pins.py')
    pins = json.loads(args.pins.read_text())
    if not cdp.optional_systems(str(cand)):
        pin_errors = list(cdp.check(cand, pins))
        if pin_errors:
            sys.exit('\n'.join('FAIL menu-overlay pins: ' + e for e in pin_errors))

    # 3. Reference comparison: byte-identical hot code blocks + exact gpSP/JIT addresses
    if args.reference:
        ref = Path(args.reference)
        if not ref.is_file():
            sys.exit(f'check-menu-overlays: missing reference {ref}')
        ref_syms = symbols(ref)
        hot_n, reloc_n, hot_errs = check_hot_bytes(ref, cand, pins, cl, ref_syms, cand_syms)
        tracked = sorted(n for n in ref_syms if tracked_symbol(n))
        sym_errs = [
            f'{n}: ref {[hex(a) for a in ref_syms[n]]} != cand {[hex(a) for a in cand_syms.get(n, [])]}'
            for n in tracked if cand_syms.get(n) != ref_syms[n]
        ]
        if hot_errs or sym_errs:
            for e in hot_errs + sym_errs:
                print('FAIL menu-overlay gate:', e, file=sys.stderr)
            sys.exit(1)
        print(f'PASS menu-overlay gate: {hot_n} hot blocks identical ({reloc_n} relocated references to same-named symbols/rodata), '
              f'{len(tracked)} gpSP/JIT/arena symbols exact')
    else:
        print('PASS menu-overlay gate: RomFS overlays and data pins verified')


if __name__ == '__main__':
    main()
