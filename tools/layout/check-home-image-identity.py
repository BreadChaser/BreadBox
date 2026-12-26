#!/usr/bin/env python3
"""Compare two BreadBox.elf binaries for core/frame-loop identity and section diffs.

Usage:
  python3 tools/layout/check-home-image-identity.py BASE.elf CAND.elf [--strict-app]
  python3 tools/layout/check-home-image-identity.py --write-digest APP.elf DIGEST.json [--systems "..."]
  python3 tools/layout/check-home-image-identity.py --check-digest DIGEST.json APP.elf [--systems "..."]
  python3 tools/layout/check-home-image-identity.py --report-relink DIGEST.json APP.elf [--systems "..."]

Reports:
  1. Every SHF_ALLOC section of BASE vs CAND (identical vs differing, size delta, reason).
  2. All 41 pinned hot code blocks (tools/layout/data-pins.json) and all gpSP/JIT/arena
     addresses via check-menu-overlays.py helpers.
  3. With --strict-app (for menu-image-only changes): fails if ANY byte of CAND.elf differs
     from BASE.elf outside the 16-byte bb_core_app_id identity stamp.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]


def load_mod(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def section_reason(sec_name, only_stamp):
    if only_stamp:
        return 'bb_core_app_id 16-byte identity stamp only'
    reasons = {
        '.text': 'frontend/gap window slack after moving Settings out (core & pinned frame code checked separately)',
        '.rodata': 'library/core rodata padding or gap contents',
        '.rodata.frontend': 'frontend string/constant pool slack after moving Settings out',
        '.rodata.gba_picture': 'GBA picture label pointers into frontend pool (checked by rodata_reloc_identical)',
        '.rodata.whatsnew': 'menu/late constants in alignment gaps',
        '.rodata.window_end': 'fixed rodata window padding to maintain segment end address',
        '.data': 'bb_core_app_id stamp and menu data gap contents',
        '.data.window_end': 'fixed data window padding to maintain segment end address',
    }
    return reasons.get(sec_name, 'section bytes differ')


def diff_ignoring_stamp(b1, b2, sec_addr, stamp_addr, stamp_len):
    if len(b1) != len(b2):
        return False, False
    if b1 == b2:
        return True, False
    if not (sec_addr <= stamp_addr and stamp_addr + stamp_len <= sec_addr + len(b1)):
        return False, False
    rel = stamp_addr - sec_addr
    same_outside = (b1[:rel] == b2[:rel]) and (b1[rel + stamp_len:] == b2[rel + stamp_len:])
    return False, same_outside


def compute_elf_digest(elf_path, cl, cmo, systems=None):
    """Compute a compact SHA-256 digest of every SHF_ALLOC section (exact + stamp-masked)."""
    data, secs, _ = cl.elf_layout(elf_path)
    syms = cmo.symbols(elf_path)
    stamp_addr = syms.get('bb_core_app_id', [0])[0]
    stamp_len = cl.ID_BYTES
    sec_digests = {}
    for name in sorted(k for k, v in secs.items() if v[4] & 2):
        addr, off, size, stype, _ = secs[name]
        if stype == 8:
            sec_digests[name] = {'addr': addr, 'size': size, 'type': stype}
            continue
        raw = data[off:off + size]
        exact_sha = hashlib.sha256(raw).hexdigest()
        masked_sha = exact_sha
        if stamp_addr and addr <= stamp_addr and stamp_addr + stamp_len <= addr + size:
            rel = stamp_addr - addr
            masked = raw[:rel] + (b'\0' * stamp_len) + raw[rel + stamp_len:]
            masked_sha = hashlib.sha256(masked).hexdigest()
        sec_digests[name] = {
            'addr': addr,
            'size': size,
            'type': stype,
            'sha256': exact_sha,
            'masked_sha256': masked_sha,
        }
    out = {
        'format': 1,
        'stamp_addr': stamp_addr,
        'sections': sec_digests,
    }
    if systems is not None:
        out['systems'] = ' '.join(systems.split())
    return out


def check_elf_against_digest(digest_path, elf_path, cl, cmo, systems=None):
    saved = json.loads(Path(digest_path).read_text())
    current = compute_elf_digest(elf_path, cl, cmo, systems=systems)
    bad = []
    if systems is not None and 'systems' in saved:
        want_sys = ' '.join(systems.split())
        if saved['systems'] != want_sys:
            bad.append(f'systems ({saved["systems"]} -> {want_sys})')
    saved_secs = saved.get('sections', {})
    cur_secs = current.get('sections', {})
    stamp_only = False
    for name in sorted(set(saved_secs) | set(cur_secs)):
        s1 = saved_secs.get(name)
        s2 = cur_secs.get(name)
        if s1 is None or s2 is None:
            bad.append(f'{name} (missing on one side)')
            continue
        if s1['addr'] != s2['addr'] or s1['size'] != s2['size'] or s1['type'] != s2['type']:
            bad.append(f'{name} (layout {s1["addr"]:#x}/{s1["size"]} -> {s2["addr"]:#x}/{s2["size"]})')
            continue
        if s1['type'] == 8:
            continue
        if s1['sha256'] == s2['sha256']:
            continue
        if s1.get('masked_sha256') == s2.get('masked_sha256'):
            stamp_only = True
            continue
        bad.append(f'{name} ({s1["sha256"][:12]} -> {s2["sha256"][:12]})')
    return bad, stamp_only


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('base', nargs='?', help='Base/reference BreadBox.elf')
    ap.add_argument('cand', nargs='?', help='Candidate BreadBox.elf')
    ap.add_argument('--strict-app', action='store_true',
                    help='Fail if any section differs outside the 16-byte bb_core_app_id stamp')
    ap.add_argument('--write-digest', nargs=2, metavar=('ELF', 'DIGEST_JSON'),
                    help='Write compact SHF_ALLOC section digest of ELF to DIGEST_JSON')
    ap.add_argument('--check-digest', nargs=2, metavar=('DIGEST_JSON', 'ELF'),
                    help='Verify ELF matches DIGEST_JSON across all SHF_ALLOC sections outside bb_core_app_id')
    ap.add_argument('--report-relink', nargs=2, metavar=('DIGEST_JSON', 'ELF'),
                    help='Compare a newly relinked ELF against the previous DIGEST_JSON and report whether app bytes changed')
    ap.add_argument('--systems', default=None,
                    help='Optional SYSTEMS build string recorded in / checked against DIGEST_JSON')
    args = ap.parse_args()

    cl = load_mod('core_loadable', ROOT / 'tools/build/core-loadable.py')
    cmo = load_mod('check_menu_overlays', ROOT / 'tools/layout/check-menu-overlays.py')

    if args.write_digest:
        elf_p, out_p = Path(args.write_digest[0]), Path(args.write_digest[1])
        digest = compute_elf_digest(str(elf_p), cl, cmo, systems=args.systems)
        out_p.parent.mkdir(parents=True, exist_ok=True)
        out_p.write_text(json.dumps(digest, indent=2, sort_keys=True) + '\n')
        return

    if args.check_digest:
        dig_p, elf_p = Path(args.check_digest[0]), Path(args.check_digest[1])
        bad, stamp_only = check_elf_against_digest(dig_p, str(elf_p), cl, cmo, systems=args.systems)
        if bad:
            print(f'FAIL app-unchanged: sections changed outside bb_core_app_id: {", ".join(bad)}', file=sys.stderr)
            sys.exit(1)
        note = '0 B diff outside 16 B bb_core_app_id stamp' if stamp_only else '0 B diff across all loaded sections'
        print(f'PASS app-unchanged: {elf_p.name} {note}')
        return

    if args.report_relink:
        dig_p, elf_p = Path(args.report_relink[0]), Path(args.report_relink[1])
        bad, stamp_only = check_elf_against_digest(dig_p, str(elf_p), cl, cmo, systems=args.systems)
        if bad:
            print(f'NOTICE app-changed: {elf_p.name} changed vs previous link ({", ".join(bad)}) — full layout checks required')
        else:
            note = 'outside 16 B bb_core_app_id stamp' if stamp_only else '0 B diff across all loaded sections'
            print(f'NOTE app-relinked: {elf_p.name} unchanged vs previous link ({note})')
        return

    if not args.base or not args.cand:
        ap.error('BASE and CAND ELFs are required unless --write-digest or --check-digest is given')

    base_data, base_secs, _ = cl.elf_layout(args.base)
    cand_data, cand_secs, _ = cl.elf_layout(args.cand)
    base_syms = cmo.symbols(args.base)
    cand_syms = cmo.symbols(args.cand)

    stamp_addr = base_syms.get('bb_core_app_id', [0])[0]
    stamp_len = cl.ID_BYTES

    all_secs = sorted(
        {k for k, v in base_secs.items() if v[4] & 2} | {k for k, v in cand_secs.items() if v[4] & 2},
        key=lambda n: (base_secs.get(n, cand_secs[n])[0], n),
    )

    strict_bad = []
    differing = 0
    print(f'Comparing {args.base} -> {args.cand}')
    for name in all_secs:
        bs = base_secs.get(name)
        cs = cand_secs.get(name)
        if bs is None or cs is None:
            print(f'  DIFF  {name:<22s} missing on one side')
            differing += 1
            strict_bad.append(name)
            continue
        baddr, boff, bsz, btype, _ = bs
        caddr, coff, csz, ctype, _ = cs
        if btype == 8 and ctype == 8:
            if baddr == caddr and bsz == csz:
                continue
            print(f'  DIFF  {name:<22s} NOBITS addr {baddr:#x}->{caddr:#x} size {bsz}->{csz}')
            differing += 1
            strict_bad.append(name)
            continue
        bb = base_data[boff:boff + bsz]
        cb = cand_data[coff:coff + csz]
        exact, only_stamp = diff_ignoring_stamp(bb, cb, baddr, stamp_addr, stamp_len)
        if exact and baddr == caddr:
            continue
        differing += 1
        reason = section_reason(name, only_stamp and baddr == caddr)
        bh = hashlib.sha256(bb).hexdigest()[:12]
        ch = hashlib.sha256(cb).hexdigest()[:12]
        print(f'  DIFF  {name:<22s} addr {baddr:#x}->{caddr:#x} size {bsz}->{csz} ({bh}->{ch}): {reason}')
        if not (only_stamp and baddr == caddr):
            strict_bad.append(name)

    if differing == 0:
        print('  ALL SHF_ALLOC sections are 100% byte-identical (0 differing bytes).')

    pins = json.loads((ROOT / 'tools/layout/data-pins.json').read_text())
    hot_n, reloc_n, hot_errs = cmo.check_hot_bytes(args.base, args.cand, pins, cl, base_syms, cand_syms)
    tracked_n, sym_errs = cmo.check_gpsp_jit_addresses(args.base, args.cand)

    # Check PS1 core C+asm text, core rodata, core strings, and core data ranges verbatim
    for label, lo_sym, hi_sym in (
        ('PS1 core text', '__psx3d_core_text_start', '__psx3d_core_text_end'),
        ('PS1 core rodata', '__psx3d_core_rodata_start', '__psx3d_core_strings_start'),
        ('PS1 core strings', '__psx3d_core_strings_start', '__psx3d_core_rodata_end'),
        ('PS1 core data', '__psx3d_core_data_start', '__psx3d_core_data_end'),
    ):
        lo = base_syms.get(lo_sym, [0])[0]
        hi = base_syms.get(hi_sym, [0])[0]
        clo = cand_syms.get(lo_sym, [0])[0]
        chi = cand_syms.get(hi_sym, [0])[0]
        if lo and hi > lo:
            breg = cmo.read_vaddr_bytes(base_data, base_secs, lo, hi - lo)
            creg = cmo.read_vaddr_bytes(cand_data, cand_secs, clo, chi - clo) if (clo and chi > clo) else None
            same = (lo == clo and hi == chi and breg is not None and breg == creg)
            bh = hashlib.sha256(breg).hexdigest()[:12] if breg else 'missing'
            ch = hashlib.sha256(creg).hexdigest()[:12] if creg else 'missing'
            print(f'  {label:<16s} [{lo:#x}, {hi:#x}) ({hi - lo} B, {bh}->{ch}): '
                  f'{"BYTE-IDENTICAL" if same else "DIFFERS (check compare.py for relocated calls)"}')

    for e in hot_errs + sym_errs:
        print('  FAIL:', e, file=sys.stderr)
    if hot_errs or sym_errs:
        sys.exit(1)

    print(f'  Pinned hot blocks: {hot_n} identical ({reloc_n} relocated same-symbol refs); '
          f'{tracked_n} gpSP/JIT/arena symbols exact.')

    if args.strict_app and strict_bad:
        print(f'FAIL --strict-app: sections changed outside bb_core_app_id: {", ".join(strict_bad)}', file=sys.stderr)
        sys.exit(1)

    print('PASS check-home-image-identity')


if __name__ == '__main__':
    main()
