#!/usr/bin/env python3
"""compare.py BASE.elf NEW.elf [--allow-lib-moves] [--exact-core-data] [--accepted-core] [--frontend-objects DIR]: did the
core (and the libraries) keep their layout in NEW? See build/3ds/core-first.ld and docs/building.md.
--frontend-objects DIR: the frontend's own object files (build/3ds/build-breadbox). A function they define is frontend code,
never a library's, wherever the packer put it: menu code marked for the alignment gaps (cold_code.h) can sit in a gap among the
libraries and move to another gap there when the frontend grows (the growth fixture of check.sh does that).
The verified public baseline check also verifies reviewed core function and
disc-reader fingerprints. The original address checks still run.
If BASE predates core-first.ld (a release up to v0.4.1), it only reports how far each
region moved and how many symbols kept their cache set.

Regions come from the __psx3d_* symbols in BASE. Symbols are matched by name (names that
occur once in both ELFs). Rules:
  core code (assembly, C) ..... every symbol at the same address
  libraries' code ............. same addresses (with --allow-lib-moves: reported only)
  core constants/data/bss ..... one shift per block, a whole number of 4 KiB pages
                                (cache sets unchanged)
Then the core's code words are compared. A word may differ only as a call/branch to, or a
pointer to, the same symbol (or the same place in a core region) that moved.
Prints a report and exits 1 on any failure."""
import bisect, collections, hashlib, re, struct, subprocess, sys
from pathlib import Path

TOOLS = '/opt/devkitpro/devkitARM/bin/arm-none-eabi-'
PAGE = 0x1000


def region_deltas(unique, new_syms, lo, hi, new_lib=None, frontend=frozenset()):
    """How far each symbol of BASE's region [lo, hi) moved in NEW (a Counter of shifts). unique: name -> BASE address.
    new_lib: NEW's library region, for the library rule. Menu code marked for the alignment gaps (cold_code.h) may sit
    in a gap between libraries and move to another gap when the frontend grows; a symbol that leaves the library
    region is that, never library code, and is not counted. Everything else, a library function that moves inside
    the region included, is counted. frontend: names the frontend's own objects define (library rule only): such a
    function is menu code in a gap, wherever it lands, and never counted."""
    return collections.Counter(new_syms[n][0] - ad for n, ad in unique.items() if lo <= ad < hi and
                               (new_lib is None or (n not in frontend and new_lib[0] <= new_syms[n][0] < new_lib[1])))


def frontend_functions(directory):
    """The functions the frontend's object files in directory define (--frontend-objects)."""
    objects = sorted(str(p) for p in Path(directory).rglob('*.o'))
    names = set()
    for start in range(0, len(objects), 100):
        for line in subprocess.check_output([TOOLS + 'nm', '--defined-only', *objects[start:start + 100]], text=True).splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[1] in 'tT':
                names.add(fields[2])
    return names


def load(path):
    syms = collections.defaultdict(list)
    exact = collections.defaultdict(set)  # address -> every name there, linker symbols too
    linker = {}  # linker-defined (absolute) symbols such as __end__
    sized = []  # (addr, name) of functions and objects, for "nearest symbol"
    for line in subprocess.check_output([TOOLS + 'nm', '-n', '-S', path], text=True).splitlines():
        p = line.split()
        if len(p) == 4:
            addr, _, kind, name = p
            sized.append((int(addr, 16), name))
        elif len(p) == 3:
            addr, kind, name = p
        else:
            continue
        if name.startswith('$') or kind in 'aU':
            continue
        if kind == 'A' and name.startswith(('__bb_window_', '__bb_hot_')):
            # Fixed layout window markers (system-linker.py) only measure room; they name no object, so they
            # never change how a pointer or branch target is identified.
            linker[name] = int(addr, 16)
            continue
        exact[int(addr, 16)].add(name)
        if kind == 'A':
            linker[name] = int(addr, 16)
            continue
        syms[name].append(int(addr, 16))
    secs = []
    for line in subprocess.check_output([TOOLS + 'readelf', '-SW', path], text=True).splitlines():
        p = line.replace('[ ', '[').split()
        if len(p) > 7 and p[0].startswith('[') and p[2] == 'PROGBITS' and int(p[3], 16):
            secs.append((int(p[3], 16), int(p[4], 16), int(p[5], 16), p[1]))
    data = open(path, 'rb').read()
    sized.sort()
    return dict(syms=syms, exact=exact, linker=linker, secs=secs, data=data, sized=sized, keys=[a for a, _ in sized])


def word(elf, addr):
    for va, off, size, _ in elf['secs']:
        if va <= addr and addr + 4 <= va + size:
            return struct.unpack_from('<I', elf['data'], off + addr - va)[0]
    return None


def code_fingerprint(elf, start, size):
    for va, offset, length, _ in elf['secs']:
        if va <= start and start + size <= va + length:
            first = offset + start - va
            return hashlib.sha256(elf['data'][first:first + size]).hexdigest()
    raise ValueError(f'no complete code range at {start:#x} for {size} bytes')


def accepted_core_words(base_path, new_path, base, new, lo, hi, asm=None):
    """Words of accepted core functions: whole functions in the core C range [lo, hi)
    or in the core assembly range asm = (start, end)."""
    import accepted, hotcode

    errors = []
    records = accepted.load('core', errors)
    if errors:
        raise ValueError('; '.join(errors))
    if not records:
        return set()
    before, after = hotcode.defs(base_path), hotcode.defs(new_path)
    qualified = set()
    for name, record in records.items():
        matches = before.get(name, [])
        if len(matches) != 1 or matches != after.get(name, []):
            raise ValueError(f'{name}: core function must be unique and keep its address and size')
        (address, size), = matches
        inside = lambda a, b: a <= address < address + size <= b
        if not (inside(lo, hi) or (asm and inside(*asm))) or address % 4 or size % 4:
            raise ValueError(f'{name}: not a complete aligned function in the pinned core C or assembly range')
        words = range(address, address + size, 4)
        if qualified.intersection(words):
            raise ValueError(f'{name}: overlaps an already accepted core function')
        # NEW's reviewed relocation slots in core-literal-reference.json count by what they point at.
        import core_literals
        code = core_literals.accepted_bytes(name, new, new_path, address, size, record['new']['fingerprint'])
        identities = [(address, size, code_fingerprint(base, address, size)),
                      (address, size, hashlib.sha256(code).hexdigest())]
        if record.get('change', 'code') != 'code' or 'new_page_offset' in record:
            raise ValueError(f'{name}: core function records cannot accept placement changes')
        error = accepted.judge(name, record, *identities, {address % PAGE})
        if error:
            raise ValueError(error)
        qualified.update(words)
        print(f'ok   accepted core function {name}, {size} bytes at {address:#x}')
    return qualified


def in_rodata(elf, addr):
    return any(va <= addr < va + size and name.startswith('.rodata') for va, _, size, name in elf['secs'])


def nearest(elf, addr):
    i = bisect.bisect_right(elf['keys'], addr) - 1
    return (elf['sized'][i][1], addr - elf['sized'][i][0]) if i >= 0 else None


def one(elf, name):
    v = elf['syms'].get(name)
    return v[0] if v else None


def literal_words(path, lo, hi):
    dump = subprocess.check_output([
        TOOLS + 'objdump', '-d', '-j', '.text', f'--start-address={lo}',
        f'--stop-address={hi}', path,
    ], text=True)
    return {int(addr, 16) for addr in re.findall(r'^\s*([0-9a-f]+):\s+[0-9a-f]+\s+\.word\b', dump, re.M)}


def main():
    argv = sys.argv[1:]
    frontend = frozenset()
    if '--frontend-objects' in argv:
        at = argv.index('--frontend-objects')
        frontend = frontend_functions(argv[at + 1])
        del argv[at:at + 2]
    args = [a for a in argv if not a.startswith('--')]
    allow_lib = '--allow-lib-moves' in sys.argv
    exact_data = '--exact-core-data' in sys.argv
    if len(args) != 2:
        sys.exit(__doc__)
    a, b = load(args[0]), load(args[1])
    # BASE from before core-first.ld (e.g. a release): take the regions from NEW and
    # only report how the core moved.
    cross = one(a, '__psx3d_core_text_start') is None
    ref = b if cross else a
    if one(ref, '__psx3d_core_text_start') is None:
        sys.exit('neither ELF was built with build/3ds/core-first.ld')
    def S(name):
        v = one(ref, name)
        if v is None:
            sys.exit(f'{name} missing: build with the current build/3ds/core-first.ld')
        return v
    regions = [  # name, start, end, rule (in ref's addresses)
        ('core code (assembly)', S('__psx3d_core_text_start'), S('__psx3d_core_asm_end'), 'fixed'),
        ('core code (C)', S('psx3d_core_align') + 0x4f0, S('__psx3d_core_text_end'), 'fixed'),
        ('library code', S('__psx3d_libs_text_start'), S('__psx3d_libs_text_end'), 'lib'),
        ('core constants', S('__psx3d_core_rodata_start'), S('__psx3d_core_rodata_plain_end'), 'page'),
        ('core tables', S('__psx3d_core_tables_start'), S('__psx3d_core_tables_end'), 'page'),
        ('core strings', S('__psx3d_core_strings_start'), S('__psx3d_core_rodata_end'), 'page'),
        ('core data', S('__psx3d_core_data_start'), S('__psx3d_core_data_end'), 'page'),
        ('core bss', S('__psx3d_core_bss_start'), S('__psx3d_core_bss_plain_end'), 'page'),
        ('core bss (2)', S('__psx3d_core_bss2_start'), S('__psx3d_core_bss_end'), 'page'),
    ]
    use_records = '--accepted-core' in sys.argv
    if (use_records or '--accepted-disc-reader' in sys.argv) and not cross:
        from core_disc_layout import load_acceptance
        try:
            disc = load_acceptance(args[0], args[1], a, b)
        except (KeyError, OSError, TypeError, ValueError, subprocess.CalledProcessError) as error:
            sys.exit(f'FAIL accepted disc reader: {error}')
    else:
        disc = None
    qualified = set()
    rewind_call = None
    if use_records and not cross:
        lo = disc[0] if disc else S('psx3d_core_align') + 0x4f0
        try:
            qualified = accepted_core_words(args[0], args[1], a, b, lo, S('__psx3d_core_text_end'),
                                            (S('__psx3d_core_text_start'), S('__psx3d_core_asm_end')))
            from core_literals import rewind_readback_call
            rewind_call = rewind_readback_call(args[0], args[1], a, b)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            sys.exit(f'FAIL accepted core function: {error}')

    unique = {n: v[0] for n, v in a['syms'].items() if len(v) == 1 and len(b['syms'].get(n, [])) == 1}
    if cross:  # region bounds in BASE's addresses, by the region's most common shift
        moved_regions = []
        for name, lo, hi, rule in regions:
            d = collections.Counter(b['syms'][n][0] - ad for n, ad in unique.items()
                                    if lo <= b['syms'][n][0] < hi).most_common(1)
            d = d[0][0] if d else 0
            moved_regions.append((name, lo - d, hi - d, rule))
        regions = moved_regions
        print('BASE has the old layout: report only (same cache set = shift is whole pages)')
    fail = False
    shift = {}
    for name, lo, hi, rule in regions:
        lib = None
        if rule == 'lib' and not cross:
            lib = (b['syms']['__psx3d_libs_text_start'][0], b['syms']['__psx3d_libs_text_end'][0])
        deltas = region_deltas(unique, b['syms'], lo, hi, lib, frontend)
        count = sum(deltas.values())
        if not deltas:
            if hi > lo:
                print(f"{'    ' if cross else 'FAIL'} {name:22} {hi - lo:8d} B no symbols to match")
                fail |= not cross
            continue
        d, _ = deltas.most_common(1)[0]
        shift[name] = (lo, hi, d if len(deltas) == 1 else None, d)
        if cross:
            sets = sum(c for x, c in deltas.items() if x % PAGE == 0)
            print(f'     {name:22} {hi - lo:8d} B {count:5d} symbols  main shift {d:+#x}, '
                  f'{sets} in the same cache set, {len(deltas)} distinct shifts')
            continue
        if rule == 'fixed' or (rule == 'page' and exact_data) or (rule == 'lib' and not allow_lib):
            ok = list(deltas) == [0]
        elif rule == 'lib':
            ok = True
        else:
            ok = len(deltas) == 1 and d % PAGE == 0
        moved = count - deltas.get(0, 0)
        detail = 'all at the same address' if list(deltas) == [0] else \
            f'shift {d:+#x} ({d // PAGE:+d} pages)' if len(deltas) == 1 else \
            f'{moved} of {count} moved, shifts {sorted(deltas)[:6]}'
        print(f"{'ok  ' if ok else ('note' if rule == 'lib' else 'FAIL')} {name:22} {hi - lo:8d} B {count:5d} symbols  {detail}")
        fail |= not ok

    # Core code words: identical, or a reference to something that moved.
    def same_place(ta, tb):
        if a['exact'][ta] & b['exact'][tb]:  # e.g. __end__
            return True
        for _, (rlo, rhi, d, _) in shift.items():
            if d is not None and rlo <= ta < rhi:
                return tb - ta == d
        na, nb = nearest(a, ta), nearest(b, tb)
        return na is not None and na == nb

    kinds = collections.Counter()
    bad = []
    for name in ('core code (assembly)', 'core code (C)'):
        lo, hi, _, d = shift[name]
        if disc and name == 'core code (C)':
            lo = disc[0]
        for addr in range(lo, hi, 4):
            wa, wb = word(a, addr), word(b, addr + d)
            if wa is None or wb is None:
                continue
            if wa == wb:
                kinds['identical'] += 1
                continue
            if addr == rewind_call:
                kinds['qualified rewind readback call'] += 1
                continue
            if addr in qualified:
                kinds['qualified core function word'] += 1
                continue
            if (wa >> 25) & 7 == 5 and (wa ^ wb) >> 24 == 0:  # B/BL, same condition and kind
                off = lambda w, at: at + 8 + ((((w & 0xffffff) ^ 0x800000) - 0x800000) << 2)
                if same_place(off(wa, addr), off(wb, addr + d)):
                    kinds['call/branch to a moved symbol'] += 1
                    continue
            elif same_place(wa, wb):
                kinds['pointer to a moved symbol'] += 1
                continue
            # A constant computed from a linker symbol that moved (&__end__ - 0x100000).
            if any(n in b['linker'] and b['linker'][n] - v == wb - wa and abs(wa - v) <= 0x100000
                   for n, v in a['linker'].items()):
                kinds['offset from a moved linker symbol'] += 1
                continue
            if disc and addr in disc[1]:
                kinds['qualified core string relocation'] += 1
                continue
            if cross and in_rodata(a, wa) and in_rodata(b, wb):
                kinds['pointer to a string (the core strings were pooled with the frontend\'s)'] += 1
                continue
            kinds['other'] += 1
            bad.append((addr, d))
    total = sum(kinds.values())
    print(f"{'ok  ' if not bad else 'FAIL'} core code words      {total} compared: " +
          ', '.join(f'{v} {k}' for k, v in kinds.most_common()))
    for addr, d in bad[:10]:
        print(f'     {addr:#x} {nearest(a, addr)} {word(a, addr):#010x} -> {word(b, addr + d):#010x}')
    fail |= bool(bad)
    print('FAIL' if fail else 'PASS')
    sys.exit(1 if fail else 0)


if __name__ == '__main__':
    main()
