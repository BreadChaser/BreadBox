#!/usr/bin/env python3
"""menu-overlay.py: build, seal, verify, and clean fixed-address resident modules and menu overlays.

  build APP.elf [NAME...]   compile and link each modules/<name>/module.json (at 0x0d100000,
                            .bbm) and overlays/<name>/overlay.json (at 0x0d000000, .bbo),
                            audit sections, relocations, imports, and VA-disjointness against
                            APP.elf + core arena + overlay slot, seal CRC-32 and APP.elf's
                            16-byte identity, write RomFS images, and emit APP.modules.json
  verify APP.elf [NAME...]  verify every RomFS resident module and overlay matches APP.elf
                            (identity, CRC, bounds, tag, ABI, VA-disjointness, no stray files,
                            no leaked symbols, fresh against inputs, valid APP.modules.json)
  gen-resident OUT [NAME]   generate combined resident-module headers, test glue, and .mk from parts/
  host-sources [NAME]       list host-testable module C sources (excluding freestanding-only files)
  host-feature-args [NAME]  list compiler arguments for the feature-enabled host test
  clean                     remove stale assets/romfs/modules/*.bbm and overlays/*.bbo images
"""
from pathlib import Path
import hashlib
import json
import os
import re
import shlex
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))

ROOT = Path(__file__).resolve().parents[2]
ARM = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin' / 'arm-none-eabi-'
ARCH = ['-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-marm', '-mfpu=vfp', '-mtp=soft']

MAGIC = 0x4f4d4242
FORMAT = 1
PAGE_BYTES = 4096
OVERLAY_BASE = 0x0d000000
OVERLAY_SLOT_LIMIT = 64 * 1024
RESIDENT_BASE = 0x0d100000
RESIDENT_SLOT_LIMIT = 432 * 1024   # the largest resident window (folder builds: include/breadbox/fixed_loader.h)
HOME_BASE = 0x0d200000
HOME_SLOT_LIMIT = 1024 * 1024      # Home-only menu image window (include/breadbox/fixed_loader.h)
INGAME_BASE = 0x0d300000
INGAME_IMAGE_MAX_BYTES = 256 * 1024  # Hard cap for any image loadable during gameplay (Old 3DS PS1 reserve leftover 912 KiB -> 656 KiB margin)
DIRECT_IMPORT_KINDS = frozenset({'home', 'ingame'})
PS1_MMAP_FLOOR = 0x0f000000
HEADER_BYTES = 64
CRC_AT = 60

IMAGE_SECTIONS = frozenset({'.overlay.header', '.text', '.rodata', '.data', '.bss'})
FORBIDDEN_PREFIXES = ('.rel.', '.rela.', '.got', '.plt', '.dynamic', '.interp', '.init_array', '.fini_array')
EXIT_REGISTRATION = frozenset({
    'atexit', 'on_exit', '__cxa_atexit', '__aeabi_atexit',
    '__cxa_thread_atexit', '__cxa_thread_atexit_impl', '__register_exitproc',
})
ALLOWED_LIBGCC_MEMBERS = frozenset({
    '_aeabi_idiv.o', '_aeabi_idivmod.o', '_aeabi_uidiv.o', '_aeabi_uidivmod.o',
    '_udivsi3.o', '_divsi3.o', '_dvmd_tls.o', '_dvmd_lnx.o', '_aeabi_ldivmod.o', '_aeabi_uldivmod.o',
    '_udivmoddi4.o',  # implementation behind the ARM 64-bit divide/modulo entry points
    '_arm_addsubsf3.o', '_arm_addsubdf3.o',  # stateless ARMv6 VFPv2 64-bit int<->float helpers
    '_arm_fixsfsi.o', '_arm_fixdfsi.o', '_arm_fixunssfsi.o', '_arm_fixunsdfsi.o',
    '_fixunssfdi.o',  # stateless ARMv6 float->uint64 conversion helper (__aeabi_f2ulz)
})
ARENA_BOUND_SYMS = (
    '__bb_gba_jit_ram_end', '__bb_gba_bss_end', '__bb_ps1_bss_end',
    '__bb_gba_jit_rom_end', 'ndrc_bss',
)
CORE_EXPORT_FIELDS = frozenset({
    'abi', 'size', 'menu_overlay_available', 'menu_overlay_call',
    'selftest_state', 'ensure_ready',
})
C_IDENT = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')
SAFE_FILE = re.compile(r'^[0-9A-Za-z][0-9A-Za-z._-]*$')
OFILE_RE = re.compile(r'^[A-Za-z0-9_]+\.o$')
GENERATED_RESIDENT_FILES = (
    'resident_parts_types.h',
    'resident_parts_exports.h',
    'resident_parts_valid_tables.h',
    'resident_parts_valid_fns.h',
    'resident_parts_runtime.h',
    'resident_parts_assign.h',
    'resident_parts_host_sim.h',
    'resident_parts_host_tests.h',
    'resident_parts.mk',
)


def _load_core_loadable():
    import importlib.util
    spec = importlib.util.spec_from_file_location('core_loadable', Path(__file__).with_name('core-loadable.py'))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


CL = _load_core_loadable()


def tool(name, *args):
    return subprocess.check_output([str(ARM) + name, *map(str, args)], text=True)


def tree_for(app_elf=None):
    if app_elf:
        p = Path(app_elf).resolve()
        if p.parent.name == '3ds' and p.parent.parent.name == 'build':
            return p.parent.parent.parent
    return ROOT


def parse_int(val, default):
    if val is None:
        return default
    if isinstance(val, int):
        return val
    return int(str(val), 0)


def spec_layout(spec):
    kind = spec.get('kind', 'overlay')
    if kind == 'resident':
        base = parse_int(spec.get('base'), RESIDENT_BASE)
        limit = RESIDENT_SLOT_LIMIT
        max_bytes = parse_int(spec.get('max_bytes'), 128 * 1024)
        ext = '.bbm'
        subdir = 'modules'
    elif kind == 'home':
        base = parse_int(spec.get('base'), HOME_BASE)
        ingame = bool(spec.get('ingame_loadable', False))
        limit = INGAME_IMAGE_MAX_BYTES if ingame else HOME_SLOT_LIMIT
        max_bytes = parse_int(spec.get('max_bytes'), limit)
        if ingame and max_bytes > INGAME_IMAGE_MAX_BYTES:
            sys.exit(f'{kind} {spec.get("name")}: max_bytes {max_bytes} exceeds in-game image cap {INGAME_IMAGE_MAX_BYTES}')
        ext = '.bbh'
        subdir = 'modules'
    elif kind == 'ingame':
        base = parse_int(spec.get('base'), INGAME_BASE)
        if not bool(spec.get('ingame_loadable', True)):
            sys.exit(f'{kind} {spec.get("name")}: ingame image must set ingame_loadable=true')
        limit = INGAME_IMAGE_MAX_BYTES
        max_bytes = parse_int(spec.get('max_bytes'), limit)
        if max_bytes > INGAME_IMAGE_MAX_BYTES:
            sys.exit(f'{kind} {spec.get("name")}: max_bytes {max_bytes} exceeds in-game image cap {INGAME_IMAGE_MAX_BYTES}')
        ext = '.bbp'
        subdir = 'modules'
    elif kind == 'overlay':
        base = parse_int(spec.get('base'), OVERLAY_BASE)
        limit = OVERLAY_SLOT_LIMIT
        max_bytes = parse_int(spec.get('max_bytes'), OVERLAY_SLOT_LIMIT)
        ext = '.bbo'
        subdir = 'overlays'
    else:
        sys.exit(f'menu-overlay: unknown image kind {kind!r} in {spec.get("name")}')
    return kind, base, limit, max_bytes, ext, subdir


def _check_local_file(folder, rel, label):
    if not isinstance(rel, str) or not SAFE_FILE.fullmatch(rel):
        sys.exit(f'{label}: unsafe filename {rel!r}')
    path = folder / rel
    if not path.is_file():
        sys.exit(f'{label}: missing file {path}')
    return path


def _strip_c_comments_and_strings(text):
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        two = text[i:i + 2]
        if two == '//':
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif two == '/*':
            j = text.find('*/', i + 2)
            i = n if j < 0 else j + 2
            out.append(' ')
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c and text[j] != '\n':
                j += 2 if text[j] == '\\' else 1
            i = j + 1
            out.append(' ')
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def _check_host_test_coverage(part, part_path, parts_dir):
    exp = part.get('export')
    direct = part.get('direct_exports', [])
    if exp is None and not direct:
        return
    ht = part.get('host_test')
    if not ht:
        sys.exit(f'{part_path}: parts with exports must declare host_test covering every method')
    code = _strip_c_comments_and_strings((parts_dir / ht).read_text())
    missing = []
    if exp is not None:
        field = exp['field']
        methods = [*exp['methods']]
        for extra in exp.get('conditional_methods', {}).values():
            methods.extend(extra)
        for m in methods:
            if not re.search(rf'\bexp\s*->\s*{re.escape(field)}\s*->\s*{re.escape(m)}\s*\(', code):
                missing.append(f'exp->{field}->{m}()')
    for de in direct:
        field = de['field']
        access = rf'\bexp\s*->\s*{re.escape(field)}'
        if de.get('data_bytes'):
            if not re.search(access + r'\s*->\s*\w+\s*\(', code):
                missing.append(f'a method of exp->{field}')
        elif not re.search(access + r'\s*\(', code):
            missing.append(f'exp->{field}()')
    if missing:
        sys.exit(f'{part_path}: host_test {ht} missing calls for exported method(s): {", ".join(missing)}')


def _part_input(root, directory, rel, part_path):
    path = directory / rel
    if Path(rel).is_absolute() or not path.resolve().is_relative_to(root.resolve()) or not path.is_file():
        sys.exit(f'{part_path}: invalid source or dependency {rel!r}')


def _validate_guard(entry, part_path):
    guard = entry.get('when')
    if guard is not None and (not isinstance(guard, str) or not C_IDENT.fullmatch(guard)):
        sys.exit(f'{part_path}: invalid export guard {guard!r}')


def _validate_part_exports(part, part_path, seen_fields):
    exp = part.get('export')
    if exp is not None:
        if not isinstance(exp, dict):
            sys.exit(f'{part_path}: export must be an object')
        for k in ('field', 'type', 'table'):
            if not isinstance(exp.get(k), str) or not C_IDENT.fullmatch(exp[k]):
                sys.exit(f'{part_path}: invalid export.{k} {exp.get(k)!r}')
        field = exp['field']
        if field in CORE_EXPORT_FIELDS or field in seen_fields:
            sys.exit(f'{part_path}: duplicate or reserved export field {field!r}')
        seen_fields.add(field)
        _validate_guard(exp, part_path)
        methods = exp.get('methods')
        if not isinstance(methods, list) or not methods:
            sys.exit(f'{part_path}: export.methods must be a non-empty list')
        seen_m = set()
        conditional = exp.get('conditional_methods', {})
        if not isinstance(conditional, dict):
            sys.exit(f'{part_path}: conditional_methods must be an object')
        for guard, extra in conditional.items():
            _validate_guard({'when': guard}, part_path)
            if not isinstance(extra, list) or not extra:
                sys.exit(f'{part_path}: conditional methods for {guard!r} must be a non-empty list')
        for group in (methods, *conditional.values()):
            for m in group:
                if not isinstance(m, str) or not C_IDENT.fullmatch(m) or m in seen_m:
                    sys.exit(f'{part_path}: invalid or duplicate export method {m!r}')
                seen_m.add(m)

    for de in part.get('direct_exports', []):
        if not isinstance(de, dict):
            sys.exit(f'{part_path}: direct_exports entries must be objects')
        _validate_guard(de, part_path)
        data_bytes = de.get('data_bytes')
        if data_bytes is not None and (type(data_bytes) is not int or data_bytes <= 0):
            sys.exit(f'{part_path}: invalid direct export data size {data_bytes!r}')
        field, decl, impl = de.get('field'), de.get('decl'), de.get('impl')
        if not isinstance(field, str) or not C_IDENT.fullmatch(field):
            sys.exit(f'{part_path}: invalid direct export field {field!r}')
        if field in CORE_EXPORT_FIELDS or field in seen_fields:
            sys.exit(f'{part_path}: duplicate or reserved export field {field!r}')
        seen_fields.add(field)
        if not isinstance(impl, str) or not C_IDENT.fullmatch(impl):
            sys.exit(f'{part_path}: invalid direct export impl {impl!r}')
        if not isinstance(decl, str) or not decl.strip().endswith(';'):
            sys.exit(f'{part_path}: direct export decl for {field!r} must end with ";"')


def load_resident_parts(spec, root):
    parts_dir = spec['_dir'] / 'parts'
    spec['_parts'] = []
    spec['_part_files'] = []
    spec.setdefault('sources', [])
    spec.setdefault('forbid_app_symbols', [])
    spec.setdefault('include_dirs', [])
    spec.setdefault('trampoline_ofiles', [])
    spec.setdefault('host_exclude_sources', [])
    spec.setdefault('feature_sources', {})
    spec.setdefault('dependencies', [])
    if not parts_dir.is_dir():
        return

    seen_names = set()
    seen_sources = set(spec['sources'])
    seen_fields = set()
    seen_ofiles = set(spec['trampoline_ofiles'])
    seen_incs = set(spec['include_dirs'])
    seen_forbid = set(spec['forbid_app_symbols'])
    seen_excl = set(spec['host_exclude_sources'])
    shared_inc_dir = root / 'include' / 'breadbox'

    for part_path in sorted(parts_dir.glob('*.json')):
        if not re.fullmatch(r'[0-9a-z][a-z0-9_]{0,31}', part_path.stem):
            sys.exit(f'{part_path}: invalid part filename')
        part = json.loads(part_path.read_text())
        pname = part.get('name')
        if not isinstance(pname, str) or not re.fullmatch(r'[a-z][a-z0-9_]{0,31}', pname):
            sys.exit(f'{part_path}: invalid part name {pname!r}')
        if pname in seen_names:
            sys.exit(f'{part_path}: duplicate part name {pname!r}')
        seen_names.add(pname)
        part['_path'] = part_path
        spec['_part_files'].append(part_path)

        for hdr in part.get('headers', []):
            spec['_part_files'].append(_check_local_file(shared_inc_dir, hdr, f'{part_path} header'))
        for key in ('api_header', 'runtime_inc', 'host_test'):
            if part.get(key) is not None:
                spec['_part_files'].append(_check_local_file(parts_dir, part[key], f'{part_path} {key}'))

        for src in part.get('sources', []):
            _part_input(root, spec['_dir'], src, part_path)
            if src in seen_sources:
                sys.exit(f'{part_path}: duplicate source {src!r}')
            seen_sources.add(src)
            spec['sources'].append(src)
        for src in part.get('host_exclude_sources', []):
            if src not in seen_excl:
                seen_excl.add(src)
                spec['host_exclude_sources'].append(src)
        for ofile in part.get('trampoline_ofiles', []):
            if not isinstance(ofile, str) or not OFILE_RE.fullmatch(ofile):
                sys.exit(f'{part_path}: invalid trampoline_ofile {ofile!r}')
            if ofile not in seen_ofiles:
                seen_ofiles.add(ofile)
                spec['trampoline_ofiles'].append(ofile)
        for sym in part.get('forbid_app_symbols', []):
            if sym not in seen_forbid:
                seen_forbid.add(sym)
                spec['forbid_app_symbols'].append(sym)
        for inc_dir in part.get('include_dirs', []):
            if inc_dir not in seen_incs:
                seen_incs.add(inc_dir)
                spec['include_dirs'].append(inc_dir)

        for dep in part.get('dependencies', []):
            _part_input(root, spec['_dir'], dep, part_path)
            spec['dependencies'].append(dep)
        for symbol, feature in part.get('feature_sources', {}).items():
            if not C_IDENT.fullmatch(symbol) or symbol in spec['feature_sources']:
                sys.exit(f'{part_path}: invalid or duplicate feature symbol {symbol!r}')
            if not isinstance(feature.get('host', True), bool):
                sys.exit(f'{part_path}: feature {symbol!r}: host must be true or false')
            for src in feature['sources']:
                _part_input(root, spec['_dir'], src, part_path)
            spec['feature_sources'][symbol] = feature

        _validate_part_exports(part, part_path, seen_fields)
        _check_host_test_coverage(part, part_path, parts_dir)
        spec['_parts'].append(part)


def write_if_changed(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_file() and path.read_text() == text:
        return
    path.write_text(text)


def guard_lines(guard, text):
    return f'#if {guard}\n{text}#endif\n' if guard else text


def generate_resident_parts(spec, out_dir):
    parts_dir = spec['_dir'] / 'parts'
    parts = spec.get('_parts', [])
    banner = '/* Generated by tools/build/menu-overlay.py from modules/resident/parts/: do not edit. */\n'

    hdrs = []
    seen_hdrs = set()
    types_out = [banner]
    exports_out = [banner]
    valid_tables = []
    valid_fns = [banner]
    runtime_out = [banner]
    assign_out = [banner]
    sim_out = [banner]
    sim_null_checks = []
    tests_out = [banner]
    test_calls = []

    for part in parts:
        pname = part['name']
        for hdr in part.get('headers', []):
            if hdr not in seen_hdrs:
                seen_hdrs.add(hdr)
                hdrs.append(f'#include "{hdr}"\n')

    if hdrs:
        types_out.extend(hdrs)
        types_out.append('\n')

    for part in parts:
        pname = part['name']
        if part.get('api_header'):
            rel = part['api_header']
            types_out.append(f'/* part: {pname} ({rel}) */\n')
            types_out.append((parts_dir / rel).read_text().rstrip() + '\n')
        exp = part.get('export')
        if exp:
            field, etype, table, methods = exp['field'], exp['type'], exp['table'], exp['methods']
            guard = exp.get('when')
            conditional = exp.get('conditional_methods', {})
            count = f'{len(methods)}u\n' + ''.join(
                guard_lines(condition, f' + {len(extra)}u\n') for condition, extra in conditional.items())
            count = f'({count})' if conditional else f'{len(methods)}u'
            types_out.append(guard_lines(guard,
                f'_Static_assert(sizeof({etype}) == {count} * sizeof(void (*)(void)),\n'
                f'               "{pname}: export.methods count must match {etype}");\n\n'))
            exports_out.append(guard_lines(guard, f' const {etype} *{field};\n'))
            valid_tables.append(guard_lines(guard,
                f' || !bb_resident_data_in_range(exp->{field}, sizeof(*exp->{field}), base, slot_bytes)\n'))
            fns = ''.join(f'  (uintptr_t)exp->{field}->{m},\n' for m in methods)
            for condition, extra in conditional.items():
                fns += guard_lines(condition, ''.join(f'  (uintptr_t)exp->{field}->{m},\n' for m in extra))
            valid_fns.append(guard_lines(guard, fns))
            assign_out.append(guard_lines(guard, f' out->{field} = &{table};\n'))
            sim_out.append(guard_lines(guard,
                f' static {etype} sim_{field};\n'
                f' fill_sim_ptrs(&sim_{field}, sizeof(sim_{field}), &sim_addr);\n'
                f' sim.{field} = &sim_{field};\n'))
            sim_null_checks.append(guard_lines(guard,
                f' {{ bb_resident_exports bad = sim; bad.{field} = NULL;'
                f' assert(!bb_resident_exports_valid(&bad, 0u, 0u, 0u)); }}\n'))
        elif part.get('api_header'):
            types_out.append('\n')

        for de in part.get('direct_exports', []):
            field, decl, impl = de['field'], de['decl'].strip(), de['impl']
            guard, data_bytes = de.get('when'), de.get('data_bytes')
            exports_out.append(guard_lines(guard, f' {decl}\n'))
            if data_bytes:
                valid_tables.append(guard_lines(guard,
                    f' || !bb_resident_data_in_range(exp->{field}, {data_bytes}u, base, slot_bytes)\n'))
                impl = '&' + impl
            else:
                valid_fns.append(guard_lines(guard, f'  (uintptr_t)exp->{field},\n'))
            assign_out.append(guard_lines(guard, f' out->{field} = {impl};\n'))
            sim_out.append(guard_lines(guard, f' fill_sim_ptrs(&sim.{field}, sizeof(sim.{field}), &sim_addr);\n'))
            sim_null_checks.append(guard_lines(guard,
                f' {{ bb_resident_exports bad = sim; bad.{field} = NULL;'
                f' assert(!bb_resident_exports_valid(&bad, 0u, 0u, 0u)); }}\n'))

        if part.get('runtime_inc'):
            rel = part['runtime_inc']
            runtime_out.append(f'/* part: {pname} ({rel}) */\n')
            runtime_out.append((parts_dir / rel).read_text().rstrip() + '\n\n')
        if part.get('host_test'):
            rel = part['host_test']
            tests_out.append(f'/* part: {pname} ({rel}) */\n')
            tests_out.append((parts_dir / rel).read_text().rstrip() + '\n\n')
            test_calls.append(f' test_part_{pname}(exp);\n')

    tests_out.append(
        'static void check_resident_exports_distinct(const bb_resident_exports *exp)\n{\n'
        ' const uintptr_t fns[] = {\n'
        '  (uintptr_t)exp->menu_overlay_available,\n'
        '  (uintptr_t)exp->menu_overlay_call,\n'
        '  (uintptr_t)exp->selftest_state,\n'
        '  (uintptr_t)exp->ensure_ready,\n'
    )
    tests_out.extend(valid_fns[1:])
    tests_out.append(
        ' };\n'
        ' for(size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {\n'
        '  assert(fns[i] != 0u);\n'
        '  for(size_t j = i + 1; j < sizeof(fns) / sizeof(fns[0]); j++)\n'
        '   assert(fns[i] != fns[j]);\n'
        ' }\n}\n\n'
    )
    tests_out.append('static void run_resident_part_tests(const bb_resident_exports *exp)\n{\n')
    tests_out.append(' check_resident_exports_distinct(exp);\n')
    tests_out.extend(test_calls)
    tests_out.append('}\n')

    valid_tables_text = banner + ' false\n' + ''.join(valid_tables)
    mk_text = (
        '# Generated by tools/build/menu-overlay.py from modules/resident/parts/*.json: do not edit.\n'
        'RESIDENT_TRAMPOLINE_OFILES := ' + ' '.join(spec.get('trampoline_ofiles', [])) + '\n'
    )

    out_dir = Path(out_dir)
    files = {
        'resident_parts_types.h': ''.join(types_out),
        'resident_parts_exports.h': ''.join(exports_out),
        'resident_parts_valid_tables.h': valid_tables_text,
        'resident_parts_valid_fns.h': ''.join(valid_fns),
        'resident_parts_runtime.h': ''.join(runtime_out),
        'resident_parts_assign.h': ''.join(assign_out),
        'resident_parts_host_sim.h': ''.join(sim_out + [' assert(bb_resident_exports_valid(&sim, 0u, 0u, 0u));\n'] + sim_null_checks),
        'resident_parts_host_tests.h': ''.join(tests_out),
        'resident_parts.mk': mk_text,
    }
    for fname, content in files.items():
        write_if_changed(out_dir / fname, content)
    return out_dir


def discover_manifests(names=None, tree=None):
    root = tree or ROOT
    found = []
    seen = set()
    sources = [
        ('resident', root / 'modules', 'module.json'),
        ('home', root / 'images', 'home.json'),
        ('ingame', root / 'images', 'ingame.json'),
        ('overlay', root / 'overlays', 'overlay.json'),
    ]
    for default_kind, folder, filename in sources:
        if not folder.is_dir():
            continue
        for path in sorted(folder.glob(f'*/{filename}')):
            spec = json.loads(path.read_text())
            spec['_dir'] = path.parent
            spec['_manifest'] = path
            spec.setdefault('kind', default_kind)
            name = spec['name']
            if not re.fullmatch(r'[a-z][a-z0-9_]{0,23}', name):
                sys.exit(f'{path}: invalid image name {name!r}')
            if name in seen:
                sys.exit(f'{path}: duplicate image name {name!r}')
            seen.add(name)
            if spec['kind'] == 'resident':
                load_resident_parts(spec, root)
            if not names or name in names:
                found.append(spec)
    if names:
        got = {s['name'] for s in found}
        missing = sorted(set(names) - got)
        if missing:
            sys.exit(f'menu-overlay: unknown module/overlay(s): {", ".join(missing)}')
    return found


def app_symbols(app_elf):
    """Map defined symbol name -> (addr, sym_type) in APP.elf."""
    syms = {}
    for line in tool('nm', '--defined-only', app_elf).splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = (int(parts[0], 16), parts[1])
    return syms


def app_arena_range(app_elf, app_syms=None):
    """Return [lo, hi) covering every PT_LOAD segment of APP.elf plus core arena bounds."""
    _, _, loads = CL.elf_layout(app_elf)
    lo = None
    hi = 0
    for _, _, vaddr, memsz in loads:
        if memsz:
            lo = vaddr if lo is None else min(lo, vaddr)
            hi = max(hi, vaddr + memsz)
    if app_syms is None:
        app_syms = app_symbols(app_elf)
    for sym in ARENA_BOUND_SYMS:
        if sym in app_syms:
            hi = max(hi, app_syms[sym][0])
    return (lo or 0, hi)


def resolve_feature_windows(manifests, app_syms):
    """A resident module's window follows the app it is built for: `feature_max_bytes` {app symbol: bytes} gives the
    larger window of a build that has that symbol (folder builds: bb_folders_bind), the same one the app's loader
    was compiled with (include/breadbox/fixed_loader.h)."""
    for spec in manifests:
        for symbol, size in spec.get('feature_max_bytes', {}).items():
            if symbol in app_syms:
                spec['max_bytes'] = size


def check_va_disjoint(manifests, app_elf, app_syms=None):
    """Gate: resident module VA range must never meet the overlay slot or the core arena."""
    if app_syms is None:
        app_syms = app_symbols(app_elf)
    resolve_feature_windows(manifests, app_syms)
    app_lo, app_hi = app_arena_range(app_elf, app_syms)
    overlay_lo, overlay_hi = OVERLAY_BASE, OVERLAY_BASE + OVERLAY_SLOT_LIMIT
    ranges = [
        ('app+core-arena', app_lo, app_hi),
        ('overlay-slot', overlay_lo, overlay_hi),
    ]
    for spec in manifests:
        kind, base, limit, max_bytes, _, _ = spec_layout(spec)
        if (base & (PAGE_BYTES - 1)) != 0 or max_bytes < PAGE_BYTES or max_bytes > limit:
            sys.exit(f'{spec["name"]}: invalid VA window base={base:#x} max_bytes={max_bytes} (limit {limit})')
        if kind == 'resident':
            if base != RESIDENT_BASE:
                sys.exit(f'{spec["name"]}: resident base {base:#x} != {RESIDENT_BASE:#x}')
            if base + max_bytes > PS1_MMAP_FLOOR:
                sys.exit(f'{spec["name"]}: resident end {base + max_bytes:#x} crosses PS1 mmap floor {PS1_MMAP_FLOOR:#x}')
            ranges.append((f'resident:{spec["name"]}', base, base + max_bytes))
        elif kind == 'home':
            if base != HOME_BASE:
                sys.exit(f'{spec["name"]}: home base {base:#x} != {HOME_BASE:#x}')
            if base + max_bytes > PS1_MMAP_FLOOR:
                sys.exit(f'{spec["name"]}: home end {base + max_bytes:#x} crosses PS1 mmap floor {PS1_MMAP_FLOOR:#x}')
            ranges.append((f'home:{spec["name"]}', base, base + max_bytes))
        elif kind == 'ingame':
            if base != INGAME_BASE:
                sys.exit(f'{spec["name"]}: ingame base {base:#x} != {INGAME_BASE:#x}')
            if base + max_bytes > PS1_MMAP_FLOOR:
                sys.exit(f'{spec["name"]}: ingame end {base + max_bytes:#x} crosses PS1 mmap floor {PS1_MMAP_FLOOR:#x}')
            ranges.append((f'ingame:{spec["name"]}', base, base + max_bytes))
        else:
            if base != OVERLAY_BASE or base + max_bytes > overlay_hi:
                sys.exit(f'{spec["name"]}: overlay window [{base:#x}, {base + max_bytes:#x}) outside overlay slot')

    for i in range(len(ranges)):
        n1, lo1, hi1 = ranges[i]
        for j in range(i + 1, len(ranges)):
            n2, lo2, hi2 = ranges[j]
            if lo1 < hi2 and lo2 < hi1:
                sys.exit(
                    f'VA overlap gate FAILED: {n1} [{lo1:#x}, {hi1:#x}) overlaps {n2} [{lo2:#x}, {hi2:#x})'
                )
    return (app_lo, app_hi), (overlay_lo, overlay_hi)


def load_home_exports(spec):
    """Parse images/<name>/exports.txt -> (required_syms, optional_syms)."""
    ef = spec.get('exports_file')
    if not ef:
        sys.exit(f'{spec["name"]}: home image manifest requires exports_file')
    path = spec['_dir'] / ef
    if not path.is_file():
        sys.exit(f'{spec["name"]}: missing exports_file {path}')
    required, optional, seen = [], [], set()
    for lineno, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        opt = line.startswith('?')
        sym = line[1:].strip() if opt else line
        if not C_IDENT.fullmatch(sym):
            sys.exit(f'{path}:{lineno}: invalid export symbol {sym!r}')
        if sym in seen:
            sys.exit(f'{path}:{lineno}: duplicate export symbol {sym!r}')
        seen.add(sym)
        (optional if opt else required).append(sym)
    if not required:
        sys.exit(f'{path}: export allowlist must not be empty')
    return required, optional


def generate_home_exports_keep(spec_or_specs, out_dir):
    """Emit bb_home_exports_keep.c keeping the fixed app export set alive via KEEP(*(.bb_home_exports))."""
    specs = spec_or_specs if isinstance(spec_or_specs, (list, tuple)) else [spec_or_specs]
    req_set, opt_set = set(), set()
    for spec in specs:
        req, opt = load_home_exports(spec)
        req_set.update(req)
        opt_set.update(opt)
    opt_set -= req_set
    required = sorted(req_set)
    optional = sorted(opt_set)
    lines = [
        '/* Generated by tools/build/menu-overlay.py from images/<name>/exports.txt: do not edit. */',
        '#include <stddef.h>',
    ]
    for sym in required:
        lines.append(f'extern char {sym}[];')
    for sym in optional:
        lines.append(f'extern char {sym}[] __attribute__((weak));')
    lines.append('__attribute__((used, section(".bb_home_exports")))')
    lines.append('const void *const bb_home_exports_keep[] = {')
    for sym in required + optional:
        lines.append(f' (const void *){sym},')
    lines.append(' NULL,')
    lines.append('};')
    lines.append('')
    out_dir = Path(out_dir)
    write_if_changed(out_dir / 'bb_home_exports_keep.c', '\n'.join(lines))
    return out_dir


def canonicalize_home_defines(raw_flags, tree=None):
    """Extract and canonicalize app -D/-U/-include flags into (flags_list, uint32 defines_hash)."""
    root = (tree or ROOT).resolve()
    defs = set()
    includes = set()
    i = 0
    while i < len(raw_flags):
        tok = raw_flags[i]
        if tok == '-include' and i + 1 < len(raw_flags):
            inc = Path(raw_flags[i + 1])
            try:
                rel = inc.resolve().relative_to(root).as_posix()
            except ValueError:
                rel = inc.as_posix()
            includes.add(rel)
            i += 2
            continue
        if tok.startswith(('-D', '-U')):
            body = tok[2:]
            if not body and i + 1 < len(raw_flags):
                tok = tok + raw_flags[i + 1]
                body = raw_flags[i + 1]
                i += 1
            name = body.split('=', 1)[0]
            if name not in ('BB_SOURCE_REV', 'BB_HOME_IMAGE_BUILD'):
                defs.add(tok)
        i += 1
    flags = sorted(defs)
    for rel in sorted(includes):
        flags.extend(['-include', rel])
    payload = json.dumps(flags, separators=(',', ':')).encode('utf-8')
    digest = hashlib.sha256(payload).digest()
    defines_hash = int.from_bytes(digest[:4], 'little') or 1
    return flags, defines_hash


def generate_home_defines(out_dir, raw_flags, tree=None):
    """Write home_defines.json and bb_home_defines.h (write-if-changed) from the app's exact flags."""
    flags, defines_hash = canonicalize_home_defines(raw_flags, tree=tree)
    out_dir = Path(out_dir)
    meta = json.dumps({'flags': flags, 'defines_hash': f'{defines_hash:#010x}'}, indent=2) + '\n'
    hdr = (
        '/* Generated by tools/build/menu-overlay.py from the app build flags: do not edit. */\n'
        '#ifndef BB_HOME_DEFINES_H\n'
        '#define BB_HOME_DEFINES_H\n'
        f'#define BB_HOME_DEFINES_HASH 0x{defines_hash:08x}u\n'
        '#endif\n'
    )
    write_if_changed(out_dir / 'home_defines.json', meta)
    write_if_changed(out_dir / 'bb_home_defines.h', hdr)
    return flags, defines_hash


def load_home_defines(tree):
    path = Path(tree) / 'build' / '3ds' / 'generated' / 'home_defines.json'
    if not path.is_file():
        sys.exit(f'home image: missing generated app define set {path} (run gen-home-defines via make)')
    data = json.loads(path.read_text())
    flags = data.get('flags')
    hval = parse_int(data.get('defines_hash'), 0)
    if not isinstance(flags, list) or hval == 0:
        sys.exit(f'home image: invalid define metadata in {path}')
    return flags, hval


def parse_depfile(path):
    """Parse a GCC -MMD .d file into a list of prerequisite Path objects."""
    text = Path(path).read_text(errors='replace')
    joined = re.sub(r'\\\r?\n', ' ', text)
    prereqs = []
    seen = set()
    for line in joined.splitlines():
        if line.lstrip().startswith('#') or ':' not in line:
            continue
        _, rhs = line.split(':', 1)
        # Unescape GNU Make '\ ' escaped spaces inside tokens.
        toks = re.findall(r'(?:\\ |[^\s])+', rhs)
        for tok in toks:
            clean = tok.replace('\\ ', ' ').strip()
            if clean and clean not in seen:
                seen.add(clean)
                prereqs.append(Path(clean))
    return prereqs


def write_merged_depfile(dep_paths, target_var, out_path, tree):
    """Merge compiler .d files into one Make depfile for the built image (write-if-changed)."""
    root = Path(tree).resolve()
    rels = []
    seen = set()
    for dp in dep_paths:
        if not Path(dp).is_file():
            continue
        for p in parse_depfile(dp):
            try:
                rel = p.resolve().relative_to(root).as_posix()
            except ValueError:
                continue
            if rel not in seen:
                seen.add(rel)
                rels.append(rel)
    rels.sort()
    lines = ['# Generated by tools/build/menu-overlay.py from -MMD compiler deps: do not edit.']
    if rels:
        lines.append(f'{target_var}: ' + ' '.join(f'$(TOPDIR)/../../{r}' for r in rels))
        for r in rels:
            lines.append(f'$(TOPDIR)/../../{r}:')
    lines.append('')
    write_if_changed(Path(out_path), '\n'.join(lines))
    return Path(out_path)


def write_build_rev(tree, rev):
    """Write assets/romfs/build-rev.txt for dev builds, or remove it when rev is empty (RELEASE=1)."""
    out = Path(tree) / 'assets' / 'romfs' / 'build-rev.txt'
    val = (rev or '').strip()
    if not val:
        if out.exists():
            out.unlink()
        return None
    write_if_changed(out, val + '\n')
    return out


def is_release_defines(flags):
    """Return True when the build's define set is a release build (BB_DEV_REMOTE=0)."""
    return '-DBB_DEV_REMOTE=0' in flags


def check_release_build_rev(tree, defines_flags):
    """Enforce that release builds never ship assets/romfs/build-rev.txt and dev builds provide it."""
    build_rev_file = Path(tree) / 'assets' / 'romfs' / 'build-rev.txt'
    if is_release_defines(defines_flags):
        if build_rev_file.exists():
            sys.exit(f'release build must not ship {build_rev_file}: remove stale build-rev.txt')
        return None
    if '-DBB_DEV_REMOTE=1' in defines_flags and not build_rev_file.is_file():
        sys.exit(f'dev build missing {build_rev_file}: run make')
    return build_rev_file if build_rev_file.is_file() else None


def read_build_rev(tree):
    p = Path(tree) / 'assets' / 'romfs' / 'build-rev.txt'
    if p.is_file():
        val = p.read_text(errors='replace').strip()
        if val:
            return val
    return None


def _collect_image_sources(specs, root):
    src_basenames, dep_rels = [], []
    for spec in specs:
        sdir = spec['_dir'].resolve()
        dep_rels.append(spec['_manifest'].resolve().relative_to(root).as_posix())
        if spec.get('exports_file'):
            dep_rels.append((sdir / spec['exports_file']).resolve().relative_to(root).as_posix())
        for rel in spec.get('sources', []):
            p = (sdir / rel).resolve()
            src_basenames.append(p.name)
            dep_rels.append(p.relative_to(root).as_posix())
        for rel in spec.get('dependencies', []):
            dep_rels.append((sdir / rel).resolve().relative_to(root).as_posix())
    return sorted(set(src_basenames)), sorted(set(dep_rels))


def generate_image_sources_mk(out_dir, tree=None):
    """Generate image_sources.mk (write-if-changed) listing app-excluded sources and Make deps from manifests."""
    root = (tree or ROOT).resolve()
    all_specs = discover_manifests(tree=root)
    home_srcs, home_deps = _collect_image_sources([s for s in all_specs if s.get('kind') == 'home'], root)
    ingame_srcs, ingame_deps = _collect_image_sources([s for s in all_specs if s.get('kind') == 'ingame'], root)
    lines = [
        '# Generated by tools/build/menu-overlay.py from images/*/{home,ingame}.json: do not edit.',
        'HOME_IMAGE_SOURCES := ' + ' '.join(home_srcs),
        'HOME_IMAGE_MANIFEST_DEPS := ' + ' '.join(f'$(TOPDIR)/../../{r}' for r in home_deps),
        'INGAME_IMAGE_SOURCES := ' + ' '.join(ingame_srcs),
        'INGAME_IMAGE_MANIFEST_DEPS := ' + ' '.join(f'$(TOPDIR)/../../{r}' for r in ingame_deps),
        '',
    ]
    out_dir = Path(out_dir)
    write_if_changed(out_dir / 'image_sources.mk', '\n'.join(lines))
    return out_dir / 'image_sources.mk'


def reject_app_imports_manifest(spec):
    if spec.get('kind') in DIRECT_IMPORT_KINDS:
        load_home_exports(spec)
        return
    if spec.get('allowed_app_imports'):
        sys.exit(f'{spec["name"]}: absolute app imports are forbidden '
                 f'(pass {spec["allowed_app_imports"]} through the typed import table instead)')


def header_source(spec, app_id_bytes, defines_hash=0):
    entry = spec['entry']
    return '\n'.join([
        '/* Generated by menu-overlay.py. */',
        '#include "menu_overlay.h"',
        'extern char __overlay_base[], __overlay_file_bytes[], __overlay_mem_bytes[], __overlay_text_end[];',
        f'extern unsigned {entry}(const bb_overlay_imports *, void *);',
        f'_Static_assert(sizeof(bb_overlay_header) == {HEADER_BYTES} && '
        f'__builtin_offsetof(bb_overlay_header, crc) == {CRC_AT}, "menu_overlay.h mismatch");',
        '__attribute__((used, section(".bb_overlay.header"))) const bb_overlay_header bb_overlay_hdr = {',
        ' .magic = BB_OVERLAY_MAGIC,',
        ' .format = BB_OVERLAY_FORMAT,',
        f' .flags = 0x{int(defines_hash):08x}u,',
        f' .abi = {int(spec["abi"])}u,',
        f' .import_bytes = {int(spec["import_bytes"])}u,',
        f' .tag = {int(spec["tag"])}u,',
        ' .app_id = {' + ','.join(f'0x{b:02x}' for b in app_id_bytes) + '},',
        ' .base = (uint32_t)__overlay_base,',
        ' .file_bytes = (uint32_t)__overlay_file_bytes,',
        ' .mem_bytes = (uint32_t)__overlay_mem_bytes,',
        f' .entry = (uint32_t){entry},',
        ' .text_end = (uint32_t)__overlay_text_end,',
        ' .crc = 0,',
        '};',
        '',
    ])


def import_table_source(req_imports, prefix='bb_home'):
    """Emit a freestanding table of required import addresses (no libc headers to collide with)."""
    lines = [
        '/* Generated by menu-overlay.py. */',
        '#include <stdint.h>',
    ]
    for sym in req_imports:
        lines.append(f'extern char {sym}[];')
    lines.append(f'const void *const {prefix}_import_table[] = {{')
    for sym in req_imports:
        lines.append(f' (const void *){sym},')
    lines.append('};')
    lines.append(f'const uint32_t {prefix}_import_count = {len(req_imports)}u;')
    lines.append('')
    return '\n'.join(lines)


def collect_object_refs(obj_paths):
    """Collect (defined, strong_undef, weak_undef) symbol sets across image .o inputs."""
    defined, strong_undef, weak_undef = set(), set(), set()
    for obj in obj_paths:
        for line in tool('nm', obj).splitlines():
            parts = line.split()
            if len(parts) == 2:
                if parts[0] == 'U':
                    strong_undef.add(parts[1])
                elif parts[0] == 'w':
                    weak_undef.add(parts[1])
            elif len(parts) == 3 and parts[1] not in ('U', 'w'):
                defined.add(parts[2])
    return defined, strong_undef - defined, weak_undef - defined


def collect_object_globals(obj_paths):
    """Collect global defined symbols across image .o inputs (excludes static locals and libgcc)."""
    globals_def = set()
    for obj in obj_paths:
        for line in tool('nm', '-g', '--defined-only', obj).splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[1].isupper() and parts[1] not in ('U', 'A') and not parts[2].startswith('$'):
                globals_def.add(parts[2])
    return globals_def


def linker_script(base, max_bytes, home=False):
    extra_text = ' .bb_menu.text .bb_menu.text.* .psx3d_cold.* .bb_late_cold.* .glue_7 .glue_7t .vfp11_veneer .v4_bx' if home else ''
    extra_rodata = ' .bb_menu.rodata .bb_menu.rodata.* .bb_late.const .data.rel.ro .data.rel.ro.*' if home else ''
    extra_data = ' .bb_menu.data .bb_menu.data.*' if home else ''
    extra_bss = ' .bb_menu_bss .bb_late.bss .bb_session.bss' if home else ''
    return f'''OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
SECTIONS
{{
  . = {base:#x};
  __overlay_base = ABSOLUTE(.);
  .overlay.header : {{ KEEP(*(.bb_overlay.header)) }}
  .text ALIGN(4) : {{
    *(.text .text.*{extra_text})
    __overlay_text_end = ALIGN(4);
    . = ALIGN({PAGE_BYTES});
  }}
  .rodata ALIGN(4) : {{ *(.rodata .rodata.*{extra_rodata}) . = ALIGN(4); }}   /* the file ends whole even without .data */
  .data ALIGN(4) : {{ *(.data .data.*{extra_data}) . = ALIGN(4); }}
  __overlay_file_end = ALIGN(4);
  __overlay_file_bytes = ABSOLUTE(__overlay_file_end - __overlay_base);
  .bss ALIGN(4) (NOLOAD) : {{ *(.bss .bss.*{extra_bss}) *(COMMON) }}
  __overlay_mem_end = ALIGN(4);
  __overlay_mem_bytes = ABSOLUTE(__overlay_mem_end - __overlay_base);
  ASSERT(__overlay_mem_bytes <= {max_bytes}, "fixed-VA image outgrew its max_bytes budget")
  /DISCARD/ : {{ *(.comment) *(.note*) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) }}
}}
'''


def seal(blob):
    if len(blob) < HEADER_BYTES:
        sys.exit('menu-overlay: blob shorter than header')
    blob[CRC_AT:CRC_AT + 4] = bytes(4)
    struct.pack_into('<I', blob, CRC_AT, zlib.crc32(bytes(blob)) & 0xffffffff)
    return bytes(blob)


def lto_debug_offsets(headers, symbols):
    """GCC emits weak, hidden unit offsets in non-allocated DWARF with -flto -g."""
    info = re.search(r'\[\s*(\d+)\]\s+\.debug_info\s+PROGBITS\s+', headers)
    if not info:
        return set()
    offsets = set()
    for line in symbols.splitlines():
        fields = line.split()
        if (len(fields) == 8 and fields[2:7] == ['0', 'NOTYPE', 'WEAK', 'HIDDEN', info[1]]
                and re.fullmatch(r'[\w.-]+\.c\.[0-9a-f]+', fields[7])):
            offsets.add((fields[7], int(fields[1], 16)))
    return offsets


def audit_image_elf(spec, elf, mapfile, app_syms, obj_paths=None):
    problems = []
    _, base, limit, max_bytes, _, _ = spec_layout(spec)
    _, sections, _ = CL.elf_layout(elf)
    for sec_name, (addr, off, size, stype, flags) in sections.items():
        if any(sec_name.startswith(p) for p in FORBIDDEN_PREFIXES):
            if size:
                problems.append(f'forbidden section {sec_name} ({size} B)')
        elif (flags & 2) and size and sec_name not in IMAGE_SECTIONS:
            problems.append(f'unexpected SHF_ALLOC section {sec_name} ({size} B)')

    relocs = tool('readelf', '-rW', elf)
    if 'There are no relocations in this file.' not in relocs:
        problems.append('image ELF contains runtime relocations')

    syms = {}
    undef = []
    weak_undef_elf = []
    for line in tool('nm', elf).splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undef.append(parts[1])
        elif len(parts) == 2 and parts[0] == 'w':
            weak_undef_elf.append(parts[1])
        elif len(parts) == 3:
            syms[parts[2]] = (int(parts[0], 16), parts[1])
    for u in sorted(undef):
        problems.append(f'undefined external symbol {u} in image ELF')
    for bad in sorted(EXIT_REGISTRATION.intersection(syms)):
        problems.append(f'exit registration {bad} linked into image')

    if max_bytes > limit:
        problems.append(f'max_bytes {max_bytes} exceeds slot limit {limit}')
    base_val = syms.get('__overlay_base', (None, None))[0]
    if base_val != base:
        problems.append(f'__overlay_base {base_val} != {base:#x}')
    mem_bytes = syms.get('__overlay_mem_bytes', (max_bytes + 1, None))[0]
    if mem_bytes > max_bytes:
        problems.append(f'mem_bytes {mem_bytes} exceeds max_bytes {max_bytes}')

    req_set, opt_set, allowed_imports = set(), set(), set()
    if spec.get('kind') in DIRECT_IMPORT_KINDS:
        req, opt = load_home_exports(spec)
        req_set, opt_set = set(req), set(opt)
        base_allowed = req_set | opt_set
        allowed_imports = set(base_allowed)
        for s in base_allowed:
            w = f'__wrap_{s}'
            if w in app_syms:
                allowed_imports.add(w)

    size_syms = {'__overlay_file_bytes', '__overlay_mem_bytes'}
    offsets = set()
    if '.debug_info' in sections and not sections['.debug_info'][4] & 2:
        offsets = lto_debug_offsets(tool('readelf', '-SW', elf), tool('readelf', '-sW', elf))
    for sname, (saddr, stype) in sorted(syms.items()):
        if stype == 'W' and (sname, saddr) in offsets:
            continue
        if sname in size_syms or sname.startswith('$'):
            continue
        # Local assembler .equ constants (e.g. libgcc's `00000000 a shift`) are not addresses.
        if stype == 'a' and saddr < PAGE_BYTES:
            continue
        if sname in allowed_imports:
            continue
        if not (base <= saddr <= base + mem_bytes):
            problems.append(f'absolute external/app symbol {sname} ({stype}) at {saddr:#x} outside image slot')

    map_text = Path(mapfile).read_text(errors='replace')
    for archive, member in sorted(CL.archive_members(map_text)):
        if not (archive == 'libgcc.a' and member in ALLOWED_LIBGCC_MEMBERS):
            problems.append(f'unexpected library member {archive}({member}) linked into image')

    if spec.get('kind') in DIRECT_IMPORT_KINDS:
        for sym in sorted(CL.cref_imports(map_text, 'imports.elf')):
            if sym not in allowed_imports:
                problems.append(f'unallowlisted app import {sym} (add to {spec["exports_file"]} only after review)')
        # Audit input .o files so unresolved weak references (which resolve to 0 and vanish
        # from `nm -u` on the final static ELF) cannot silently bypass the allowlist.
        if obj_paths is None:
            out_dir = Path(elf).parent
            if spec.get('sources'):
                obj_paths = [out_dir / (Path(s).stem + '.o') for s in spec['sources']]
                obj_paths = [p for p in obj_paths if p.is_file()]
            else:
                obj_paths = [p for p in sorted(out_dir.glob('*.o'))
                             if p.name not in ('header.o', 'imports_table.o')]
        if obj_paths:
            own_def, o_undef, o_weak = collect_object_refs(obj_paths)
            internal_syms = {
                'bb_home_import_table', 'bb_home_import_count',
                'bb_ingame_import_table', 'bb_ingame_import_count',
            }
            for sym in sorted((o_undef | o_weak) - internal_syms):
                if sym.startswith('__overlay_'):
                    continue
                # Symbols resolved inside the image itself (e.g. allowed libgcc helpers) are local.
                info = syms.get(sym)
                if info is not None and base <= info[0] <= base + mem_bytes:
                    continue
                if sym not in allowed_imports:
                    kind_label = 'weak' if sym in o_weak else 'undefined'
                    problems.append(
                        f'unallowlisted {kind_label} import {sym} '
                        f'(add to {spec["exports_file"]} only after review)'
                    )
                    continue
                resolved = syms.get(f'__wrap_{sym}') if f'__wrap_{sym}' in app_syms else syms.get(sym)
                app_has = (sym in app_syms) or (f'__wrap_{sym}' in app_syms)
                if sym in req_set and (resolved is None or resolved[0] == 0):
                    problems.append(f'required import {sym} resolved to NULL in image ELF')
                elif sym in opt_set and app_has and (resolved is None or resolved[0] == 0):
                    problems.append(f'optional import {sym} exists in app ELF but resolved to NULL in image ELF')
            # Reject any global defined in both the image and the app unless declared as a trampoline.
            trampolines = set(spec.get('trampoline_symbols', ()))
            for gsym in sorted(collect_object_globals(obj_paths) - internal_syms):
                if gsym == spec['entry']:
                    continue
                app_info = app_syms.get(gsym)
                if app_info is not None and app_info[1].isupper() and app_info[1] != 'A' and gsym not in trampolines:
                    problems.append(
                        f'duplicate global symbol {gsym} defined in both image and app '
                        f'(remove from app via manifest sources or declare in trampoline_symbols)'
                    )
        for wsym in sorted(weak_undef_elf):
            if wsym not in opt_set or wsym in app_syms or f'__wrap_{wsym}' in app_syms:
                problems.append(f'unresolved weak symbol {wsym} in image ELF')
    else:
        if spec.get('allowed_app_imports'):
            problems.append(f'absolute app imports forbidden: {spec["allowed_app_imports"]}')
        for sym in sorted(CL.cref_imports(map_text)):
            problems.append(f'absolute app import {sym} forbidden (pass through typed import table)')
        for wsym in sorted(weak_undef_elf):
            problems.append(f'unresolved weak symbol {wsym} in image ELF')

    forbid = [spec['entry'], *spec.get('forbid_app_symbols', [])]
    for leaked in sorted(set(forbid)):
        if leaked in app_syms:
            problems.append(f'module/overlay symbol {leaked} is still linked in resident app ELF')
    return problems


def unpack_header(blob):
    if len(blob) < HEADER_BYTES:
        sys.exit(f'fixed-VA image too short ({len(blob)} B)')
    magic, fmt, flags, abi, import_bytes, tag = struct.unpack_from('<IIIIII', blob, 0)
    aid = blob[24:40]
    base, file_bytes, mem_bytes, entry, text_end, crc = struct.unpack_from('<IIIIII', blob, 40)
    return magic, fmt, flags, abi, import_bytes, tag, aid, base, file_bytes, mem_bytes, entry, text_end, crc


def verify_blob_bytes(spec, blob, expected_app_id, label, expected_defines_hash=0):
    magic, fmt, flags, abi, import_bytes, tag, aid, base, file_bytes, mem_bytes, entry, text_end, crc = unpack_header(blob)
    _, want_base, _, max_bytes, _, _ = spec_layout(spec)
    if magic != MAGIC or fmt != FORMAT:
        sys.exit(f'{label}: bad header magic/format ({magic:#x}, {fmt})')
    if flags != int(expected_defines_hash):
        sys.exit(f'{label}: define hash mismatch ({flags:#010x} != {int(expected_defines_hash):#010x})')
    if abi != int(spec['abi']) or import_bytes != int(spec['import_bytes']):
        sys.exit(f'{label}: ABI mismatch ({abi}/{import_bytes} != {spec["abi"]}/{spec["import_bytes"]})')
    if tag != int(spec['tag']):
        sys.exit(f'{label}: tag mismatch ({tag} != {spec["tag"]})')
    if aid != expected_app_id:
        sys.exit(f'{label}: app_id mismatch ({aid.hex()} != {expected_app_id.hex()})')
    if base != want_base:
        sys.exit(f'{label}: base mismatch ({base:#x} != {want_base:#x})')
    if len(blob) != file_bytes or file_bytes <= HEADER_BYTES or file_bytes > mem_bytes or mem_bytes > max_bytes:
        sys.exit(f'{label}: bad sizes (len={len(blob)}, file={file_bytes}, mem={mem_bytes}, max={max_bytes})')
    if text_end <= base + HEADER_BYTES or text_end > base + file_bytes:
        sys.exit(f'{label}: text_end {text_end:#x} out of range')
    if not (base + HEADER_BYTES <= (entry & ~1) < text_end):
        sys.exit(f'{label}: entry {entry:#x} out of range [{base + HEADER_BYTES:#x}, {text_end:#x})')
    if seal(bytearray(blob)) != blob:
        sys.exit(f'{label}: CRC-32 mismatch ({crc:#x})')


def build_one(spec, app_elf, app_id_bytes, app_syms, tree):
    reject_app_imports_manifest(spec)
    name = spec['name']
    src_dir = spec['_dir']
    kind, base, limit, max_bytes, ext, subdir = spec_layout(spec)
    out = tree / 'build' / subdir / name
    out.mkdir(parents=True, exist_ok=True)

    if max_bytes < PAGE_BYTES or max_bytes > limit:
        sys.exit(f'{kind} {name}: max_bytes {max_bytes} outside [{PAGE_BYTES}, {limit}]')

    inc_flags = [f'-I{tree / "include" / "breadbox"}', f'-I{src_dir}']
    if kind == 'resident' and spec.get('_parts'):
        gen_dir = generate_resident_parts(spec, out / 'gen')
        inc_flags.append(f'-I{gen_dir}')
    for extra_inc in spec.get('include_dirs', []):
        inc_flags.append(f'-I{tree / extra_inc}')
    # Compile with -g so <name>.elf carries file:line info for crash symbolization;
    # objcopy extracts only alloc sections into .bbm/.bbh/.bbo (0 extra bytes in RomFS).
    is_direct = kind in DIRECT_IMPORT_KINDS
    defines_hash = 0
    if is_direct:
        home_flags, defines_hash = load_home_defines(tree)
        resolved_flags = []
        idx = 0
        while idx < len(home_flags):
            if home_flags[idx] == '-include' and idx + 1 < len(home_flags):
                resolved_flags.extend(['-include', str(tree / home_flags[idx + 1])])
                idx += 2
            else:
                resolved_flags.append(home_flags[idx])
                idx += 1
        cflags = [*ARCH, '-Os', '-g', '-std=gnu11', '-fno-pic', '-fno-pie', '-fno-common',
                  '-ffunction-sections', '-fdata-sections', '-Wall', '-Werror',
                  '-Wno-unused-function', '-Wno-format-truncation',
                  *resolved_flags, '-DBB_HOME_IMAGE_BUILD=1', *inc_flags]
    else:
        cflags = [*ARCH, '-Os', '-g', '-std=gnu11', '-ffreestanding', '-fno-pic', '-fno-pie', '-fno-common',
                  '-ffunction-sections', '-fdata-sections', '-Wall', '-Werror', *inc_flags]
    defines = spec.get('defines', [])
    if not isinstance(defines, list) or any(not isinstance(d, str) or not C_IDENT.fullmatch(d) for d in defines):
        sys.exit(f'{name}: defines must be a list of C identifiers')
    cflags.extend(f'-D{define}=1' for define in defines)
    if kind == 'resident':
        cflags.append('-DBB_RESIDENT_MODULE_BUILD=1')
    for cond_sym, extra_defs in spec.get('feature_defines', {}).items():
        neg = cond_sym.startswith('!')
        key_sym = cond_sym[1:] if neg else cond_sym
        present = key_sym in app_syms
        if (not present) if neg else present:
            for d in extra_defs:
                cflags.append(f'-D{d}')

    if spec.get('sdk_headers'):
        devkitpro = ARM.parents[2]
        cflags.extend((f'-I{devkitpro / "libctru/include"}',
                       f'-I{devkitpro / "portlibs/3ds/include"}'))

    sources = list(spec['sources'])
    for symbol, feature in spec.get('feature_sources', {}).items():
        if symbol in app_syms:
            cflags.append('-D' + feature['define'])
            if feature.get('sdk_headers'):
                devkitpro = ARM.parents[2]
                cflags.extend((f'-I{devkitpro / "libctru/include"}',
                               f'-I{devkitpro / "portlibs/3ds/include"}'))
            sources.extend(feature['sources'])

    # Optimize the folders service as a unit within its fixed resident window.
    # Keep the module entry, imports and unrelated parts as ordinary objects.
    storage = set(spec.get('feature_sources', {}).get('bb_folders_bind', {}).get('sources', []))
    objs = []
    dep_paths = []
    for src_rel in sources:
        src = src_dir / src_rel
        obj = out / (Path(src_rel).stem + '.o')
        dep = out / (Path(src_rel).stem + '.o.d')
        flags = ['-flto', '-Oz'] if src_rel in storage else []
        subprocess.run([str(ARM) + 'gcc', *cflags, *flags, '-MMD', '-MP', '-MF', str(dep),
                        '-c', str(src), '-o', str(obj)], check=True)
        objs.append(obj)
        dep_paths.append(dep)
    if is_direct:
        write_merged_depfile(dep_paths, f'$({name.upper()}_IMAGE_BIN)', out / f'{name}.d', tree)

    req_import_table = None
    if is_direct:
        req, opt = load_home_exports(spec)
        missing_req = [s for s in req if s not in app_syms]
        if missing_req:
            sys.exit(f'{kind} {name}: required app export(s) missing from {app_elf}: {", ".join(missing_req)}')
        own_def, o_undef, o_weak = collect_object_refs(objs)
        used_req = sorted(s for s in req if s in (o_undef | o_weak) and s not in own_def)
        req_import_table = used_req if used_req else sorted(req)

    hdr_c = out / 'header.c'
    hdr_o = out / 'header.o'
    hdr_c.write_text(header_source(spec, app_id_bytes, defines_hash=defines_hash))
    subprocess.run([str(ARM) + 'gcc', *cflags, '-c', str(hdr_c), '-o', str(hdr_o)], check=True)

    extra_objs = []
    if req_import_table is not None:
        imp_c = out / 'imports_table.c'
        imp_o = out / 'imports_table.o'
        imp_prefix = 'bb_ingame' if kind == 'ingame' else 'bb_home'
        imp_c.write_text(import_table_source(req_import_table, prefix=imp_prefix))
        subprocess.run([str(ARM) + 'gcc', *ARCH, '-Os', '-g', '-std=gnu11', '-ffreestanding',
                        '-fno-pic', '-fno-pie', '-fno-common', '-Wall', '-Werror',
                        '-c', str(imp_c), '-o', str(imp_o)], check=True)
        extra_objs.append(imp_o)

    ld_script = out / f'{name}.ld'
    ld_script.write_text(linker_script(base, max_bytes, home=is_direct))

    elf = out / f'{name}.elf'
    mapfile = out / f'{name}.map'
    extra_link = []
    if is_direct:
        own = set()
        for o in (hdr_o, *extra_objs, *objs):
            own |= {f[-1] for f in (l.split() for l in tool('nm', '-g', '--defined-only', o).splitlines()) if f}
        wrapped = sorted(s for s in (set(req) | set(opt))
                         if s not in own and f'__wrap_{s}' in app_syms)
        keep_set = {s for s in (set(req) | set(opt)) if s in app_syms and s not in own}
        keep_set |= {f'__wrap_{s}' for s in wrapped}
        keep_syms = sorted(keep_set)
        keep_file = out / 'imports.keep'
        keep_file.write_text(''.join(s + '\n' for s in keep_syms))
        imports_elf = out / 'imports.elf'
        subprocess.run([str(ARM) + 'objcopy', '--extract-symbol', '--strip-all',
                        '--keep-symbols=' + str(keep_file), str(app_elf), str(imports_elf)], check=True)
        wrap_flags = [f'-Wl,--wrap={s}' for s in wrapped]
        extra_link = ['-Wl,--use-blx,--no-demangle,--no-warn-rwx-segments',
                      *wrap_flags, '-Wl,-R,' + str(imports_elf)]

    link_args = [str(ARM) + 'gcc', *ARCH, '-nostdlib', '-Wl,--gc-sections', '-Wl,--no-dynamic-linker',
                 '-T', str(ld_script), f'-Wl,-Map,{mapfile}', '-Wl,--cref',
                 *extra_link, str(hdr_o), *map(str, extra_objs), *map(str, objs), '-lgcc', '-o', str(elf)]
    subprocess.run(link_args, check=True)

    problems = audit_image_elf(spec, elf, mapfile, app_syms, obj_paths=objs)
    if problems:
        sys.exit(f'{kind} {name}: build audit failed:\n  ' + '\n  '.join(problems))

    image = out / f'{name}{ext}'
    subprocess.run([str(ARM) + 'objcopy', '-O', 'binary',
                    '--only-section=.overlay.header', '--only-section=.text',
                    '--only-section=.rodata', '--only-section=.data',
                    str(elf), str(image)], check=True)
    blob = seal(bytearray(image.read_bytes()))
    verify_blob_bytes(spec, blob, app_id_bytes, str(image), expected_defines_hash=defines_hash)
    image.write_bytes(blob)

    dest = tree / 'assets' / 'romfs' / subdir / f'{name}{ext}'
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(blob)
    _, _, _, _, _, _, _, _, file_bytes, mem_bytes, entry, text_end, _ = unpack_header(blob)
    label = ('resident module' if kind == 'resident' else
             ('home image' if kind == 'home' else
              ('in-game image' if kind == 'ingame' else 'menu overlay')))
    print(f'{label} {name}: {file_bytes} B file, {mem_bytes} B mem '
          f'(text_end {text_end:#x}, entry {entry:#x}) at {base:#x}; app {app_id_bytes.hex()}')
    rev = read_build_rev(tree)
    entry_out = {
        'name': name,
        'kind': kind,
        'base': f'{base:#010x}',
        'text_end': f'{text_end:#010x}',
        'mem_end': f'{base + mem_bytes:#010x}',
        'max_end': f'{base + max_bytes:#010x}',
        'entry': f'{entry:#010x}',
        'elf': str(elf.relative_to(tree)),
        'map': str(mapfile.relative_to(tree)),
        'image': str(dest.relative_to(tree)),
    }
    if rev:
        entry_out['rev'] = rev
    if is_direct:
        entry_out['defines_hash'] = f'{defines_hash:#010x}'
    return entry_out


def modules_manifest_path(app_elf):
    p = Path(app_elf).resolve()
    return p.with_suffix('.modules.json')


def check_outputs_git_clean(tree, paths):
    """Fail if any build output emitted inside a git tree is tracked or unignored."""
    tree = Path(tree).resolve()
    if not (tree / '.git').exists():
        return
    rels = []
    for p in paths:
        rp = Path(p).resolve()
        if rp.is_relative_to(tree):
            rels.append(str(rp.relative_to(tree)))
    if not rels:
        return
    git_base = ['git', '-c', 'safe.directory=*', '-C', str(tree)]
    tracked = subprocess.check_output(git_base + ['ls-files', '--', *rels], text=True).strip()
    if tracked:
        sys.exit(f'menu-overlay build outputs must never be tracked by git:\n  {tracked}')
    status = subprocess.check_output(git_base + ['status', '--porcelain', '--', *rels], text=True).strip()
    if status:
        sys.exit(f'menu-overlay build outputs visible to git (add to .gitignore):\n  {status}')
    # Also verify non-existent future output paths are ignored by .gitignore.
    missing = [r for r in rels if not (tree / r).exists()]
    if missing:
        res = subprocess.run(git_base + ['check-ignore', '--', *missing], capture_output=True, text=True)
        ignored = set(res.stdout.splitlines())
        unignored = [r for r in missing if r not in ignored]
        if unignored:
            sys.exit(f'menu-overlay build outputs not gitignored (add to .gitignore): {unignored}')


def cmd_build(app_elf, names):
    tree = tree_for(app_elf)
    manifests = discover_manifests(names, tree)
    if not manifests:
        print('menu overlays/modules: none in this build')
        return
    aid = CL.app_id(app_elf)
    syms = app_symbols(app_elf)
    app_range, overlay_range = check_va_disjoint(manifests, app_elf, syms)
    entries = []
    for spec in manifests:
        entries.append(build_one(spec, app_elf, aid, syms, tree))
    mpath = modules_manifest_path(app_elf)
    app_rev = read_build_rev(tree)
    if names and mpath.is_file():
        prev = json.loads(mpath.read_text())
        if prev.get('app_id') == aid.hex():
            if prev.get('app_rev'):
                app_rev = prev['app_rev']
            by_name = {e['name']: e for e in prev.get('images', [])}
            for e in entries:
                by_name[e['name']] = e
            entries = list(by_name.values())
    manifest_out = {
        'app_elf': str(Path(app_elf).resolve().relative_to(tree)) if Path(app_elf).resolve().is_relative_to(tree) else str(app_elf),
        'app_id': aid.hex(),
        'app_range': [f'{app_range[0]:#010x}', f'{app_range[1]:#010x}'],
        'overlay_slot': [f'{overlay_range[0]:#010x}', f'{overlay_range[1]:#010x}'],
        'images': entries,
    }
    if app_rev:
        manifest_out['app_rev'] = app_rev
    mpath.write_text(json.dumps(manifest_out, indent=2) + '\n')


def check_fresh(spec, dest, app_elf, tree):
    """Fail if any input, manifest, header, tool script, or APP.elf is newer than dest."""
    dest_mtime = dest.stat().st_mtime
    inputs = [Path(app_elf), Path(__file__), spec['_manifest']]
    inputs.extend(spec.get('_part_files', []))
    for src_rel in spec['sources']:
        inputs.append(spec['_dir'] / src_rel)
    for feature in spec.get('feature_sources', {}).values():
        inputs.extend(spec['_dir'] / src for src in feature['sources'])
    inputs.extend(spec['_dir'] / dep for dep in spec.get('dependencies', ()))
    if spec.get('exports_file'):
        inputs.append(spec['_dir'] / spec['exports_file'])
    is_direct = spec.get('kind') in DIRECT_IMPORT_KINDS
    if is_direct:
        inputs.append(tree / 'build' / '3ds' / 'generated' / 'home_defines.json')
    out_dir = tree / 'build' / ('modules' if spec.get('kind') in ('resident', *DIRECT_IMPORT_KINDS) else 'overlays') / spec['name']
    for src_rel in spec['sources']:
        dep_file = out_dir / (Path(src_rel).stem + '.o.d')
        if dep_file.is_file():
            inputs.extend(parse_depfile(dep_file))
        elif is_direct:
            sys.exit(f'{spec["name"]}: missing compiler depfile {dep_file} (rebuild image with make)')
    inputs.extend(sorted(spec['_dir'].glob('*.h')))
    for inc in ('fixed_loader.h', 'menu_overlay.h', 'resident_module.h', 'home_image.h', 'ingame_image.h', 'credits_overlay.h'):
        p = tree / 'include' / 'breadbox' / inc
        if p.exists():
            inputs.append(p)
    for inp in inputs:
        if not inp.exists():
            sys.exit(f'{spec["name"]}: missing input {inp}')
        if inp.stat().st_mtime > dest_mtime:
            sys.exit(f'{spec["name"]}: {dest} is stale (older than {inp}): relink the app (make)')


def cmd_verify(app_elf, names):
    tree = tree_for(app_elf)
    manifests = discover_manifests(names, tree)
    expected_by_subdir = {'modules': set(), 'overlays': set()}
    aid = CL.app_id(app_elf)
    syms = app_symbols(app_elf)
    check_va_disjoint(manifests, app_elf, syms)
    emitted_paths = []

    home_flags = None
    for spec in manifests:
        reject_app_imports_manifest(spec)
        name = spec['name']
        kind, _, _, _, ext, subdir = spec_layout(spec)
        expected_by_subdir[subdir].add(f'{name}{ext}')
        forbid = [spec['entry'], *spec.get('forbid_app_symbols', [])]
        for sym in sorted(set(forbid)):
            if sym in syms:
                sys.exit(f'{kind} {name}: forbidden symbol {sym} leaked into resident {app_elf}')
        dest = tree / 'assets' / 'romfs' / subdir / f'{name}{ext}'
        out_dir = tree / 'build' / subdir / name
        linked = out_dir / f'{name}{ext}'
        linked_elf = out_dir / f'{name}.elf'
        linked_map = out_dir / f'{name}.map'
        emitted_paths.extend([dest, linked, linked_elf, linked_map])
        if kind == 'resident' and spec.get('_parts'):
            emitted_paths.extend(tree / 'build' / '3ds' / 'generated' / f for f in GENERATED_RESIDENT_FILES)
            emitted_paths.extend(out_dir / 'gen' / f for f in GENERATED_RESIDENT_FILES)
        if kind in DIRECT_IMPORT_KINDS:
            emitted_paths.extend([
                tree / 'build' / '3ds' / 'generated' / 'bb_home_exports_keep.c',
                tree / 'build' / '3ds' / 'generated' / 'bb_home_defines.h',
                tree / 'build' / '3ds' / 'generated' / 'home_defines.json',
                tree / 'build' / '3ds' / 'generated' / 'image_sources.mk',
                tree / 'build' / '3ds' / 'generated' / 'app-elf-digest.json',
                out_dir / f'{name}.d',
                out_dir / 'imports.keep',
                out_dir / 'imports.elf',
            ])
        if not dest.exists() or not linked.exists() or not linked_elf.exists() or not linked_map.exists():
            sys.exit(f'{kind} {name}: missing RomFS or built image/map: relink the app (make)')
        check_fresh(spec, dest, app_elf, tree)
        problems = audit_image_elf(spec, linked_elf, linked_map, syms)
        if problems:
            sys.exit(f'{kind} {name}: ELF audit failed:\n  ' + '\n  '.join(problems))
        blob = dest.read_bytes()
        if blob != linked.read_bytes():
            sys.exit(f'{kind} {name}: RomFS image differs from last build: relink the app (make)')
        if kind in DIRECT_IMPORT_KINDS:
            home_flags, expected_hash = load_home_defines(tree)
        else:
            expected_hash = 0
        verify_blob_bytes(spec, blob, aid, str(dest), expected_defines_hash=expected_hash)

    for subdir, expected_names in expected_by_subdir.items():
        folder = tree / 'assets' / 'romfs' / subdir
        stray = sorted(p.name for p in folder.iterdir() if p.name not in expected_names) if folder.is_dir() else []
        if stray:
            sys.exit(f'RomFS {subdir}/ holds unexpected files: {stray}')

    if manifests and not names:
        mpath = modules_manifest_path(app_elf)
        emitted_paths.append(mpath)
        if not mpath.is_file():
            sys.exit(f'missing crash symbolization manifest {mpath}: relink the app (make)')
        mdata = json.loads(mpath.read_text())
        if mdata.get('app_id') != aid.hex():
            sys.exit(f'{mpath}: app_id mismatch ({mdata.get("app_id")} != {aid.hex()})')
        got_names = {e['name'] for e in mdata.get('images', [])}
        want_names = {s['name'] for s in manifests}
        if got_names != want_names:
            sys.exit(f'{mpath}: image list {sorted(got_names)} != {sorted(want_names)}')

    if home_flags is not None:
        build_rev_file = check_release_build_rev(tree, home_flags)
    else:
        cand = tree / 'assets' / 'romfs' / 'build-rev.txt'
        build_rev_file = cand if cand.is_file() else None
    if build_rev_file is not None:
        emitted_paths.append(build_rev_file)
    check_outputs_git_clean(tree, emitted_paths)

    res_names = [s['name'] for s in manifests if s.get('kind') == 'resident']
    home_names = [s['name'] for s in manifests if s.get('kind') == 'home']
    ingame_names = [s['name'] for s in manifests if s.get('kind') == 'ingame']
    ov_names = [s['name'] for s in manifests if s.get('kind') == 'overlay']
    print('resident modules verified: ' + (' '.join(res_names) or 'none') +
          '; home images verified: ' + (' '.join(home_names) or 'none') +
          '; ingame images verified: ' + (' '.join(ingame_names) or 'none') +
          '; menu overlays verified: ' + (' '.join(ov_names) or 'none'))


def cmd_clean():
    manifests = discover_manifests(tree=ROOT)
    keep = {'modules': set(), 'overlays': set()}
    for spec in manifests:
        _, _, _, _, ext, subdir = spec_layout(spec)
        keep[subdir].add(f'{spec["name"]}{ext}')
    for subdir in ('modules', 'overlays'):
        folder = ROOT / 'assets' / 'romfs' / subdir
        if folder.is_dir():
            for stale in sorted(folder.iterdir()):
                if stale.is_file() and stale.name not in keep[subdir]:
                    stale.unlink()
                    print(f'menu-overlay: removed stale {stale.relative_to(ROOT)}')
            if not any(folder.iterdir()):
                folder.rmdir()


def cmd_gen_resident(out_dir, name='resident', tree=None):
    manifests = discover_manifests([name], tree=tree or ROOT)
    spec = manifests[0]
    if spec.get('kind') != 'resident':
        sys.exit(f'menu-overlay: {name} is not a resident module')
    generate_resident_parts(spec, Path(out_dir))
    print('ok')


def cmd_host_sources(name='resident', tree=None):
    manifests = discover_manifests([name], tree=tree or ROOT)
    spec = manifests[0]
    excluded = set(spec.get('host_exclude_sources', []))
    for src_rel in spec['sources']:
        if src_rel not in excluded:
            print(str(spec['_dir'] / src_rel))


def cmd_host_feature_args(name='resident', tree=None):
    tree = tree or ROOT
    spec = discover_manifests([name], tree=tree)[0]
    # "host": false keeps a feature out of the host test: a define only some 3DS builds pass on to the module (one app
    # symbol turns it on there), whose code the host test does not build.
    features = {symbol: f for symbol, f in spec.get('feature_sources', {}).items() if f.get('host', True)}
    if not features:
        return
    for value in dict.fromkeys(feature['define'] for feature in features.values()):
        print(f'-D{value}')
    for directory in spec['include_dirs']:
        print(f'-I{tree / directory}')
    print(f'-I{spec["_dir"]}')
    sources = dict.fromkeys(src for feature in features.values() for src in feature['sources'])
    for src in sources:
        print(spec['_dir'] / src)


def cmd_gen_home_exports(out_dir, name=None, tree=None):
    root = tree or ROOT
    if name:
        manifests = discover_manifests([name], tree=root)
        if manifests[0].get('kind') not in DIRECT_IMPORT_KINDS:
            sys.exit(f'menu-overlay: {name} is not a home/ingame image')
    else:
        manifests = [s for s in discover_manifests(tree=root) if s.get('kind') in DIRECT_IMPORT_KINDS]
    generate_home_exports_keep(manifests, Path(out_dir))
    print('ok')


def cmd_gen_home_defines(out_dir, cli_flags, tree=None):
    raw = list(cli_flags)
    env_raw = os.environ.get('BB_HOME_CFLAGS_RAW', '')
    if env_raw:
        raw = shlex.split(env_raw) + raw
    generate_home_defines(Path(out_dir), raw, tree=tree or ROOT)
    print('ok')


def cmd_gen_image_sources(out_dir, tree=None):
    generate_image_sources_mk(Path(out_dir), tree=tree or ROOT)
    print('ok')


def cmd_gen_home_all(out_dir, cli_flags, name=None, tree=None):
    root = tree or ROOT
    out = Path(out_dir)
    if name:
        specs = discover_manifests([name], tree=root)
        if specs[0].get('kind') not in DIRECT_IMPORT_KINDS:
            sys.exit(f'menu-overlay: {name} is not a home/ingame image')
    else:
        specs = [s for s in discover_manifests(tree=root) if s.get('kind') in DIRECT_IMPORT_KINDS]
    generate_home_exports_keep(specs, out)
    raw = list(cli_flags)
    env_raw = os.environ.get('BB_HOME_CFLAGS_RAW', '')
    if env_raw:
        raw = shlex.split(env_raw) + raw
    generate_home_defines(out, raw, tree=root)
    generate_image_sources_mk(out, tree=root)
    rev = os.environ.get('BB_BUILD_REV_VAL')
    if rev is not None:
        write_build_rev(root, rev)
    print('ok')


def main():
    if sys.argv[1:2] == ['build'] and len(sys.argv) >= 3:
        cmd_build(sys.argv[2], sys.argv[3:])
    elif sys.argv[1:2] == ['verify'] and len(sys.argv) >= 3:
        cmd_verify(sys.argv[2], sys.argv[3:])
    elif sys.argv[1:2] == ['gen-resident'] and len(sys.argv) in (3, 4):
        cmd_gen_resident(sys.argv[2], sys.argv[3] if len(sys.argv) == 4 else 'resident')
    elif sys.argv[1:2] == ['gen-home-exports'] and len(sys.argv) in (3, 4):
        cmd_gen_home_exports(sys.argv[2], sys.argv[3] if len(sys.argv) == 4 else None)
    elif sys.argv[1:2] == ['gen-home-defines'] and len(sys.argv) >= 3:
        extra = sys.argv[3:]
        if extra[:1] == ['--']:
            extra = extra[1:]
        cmd_gen_home_defines(sys.argv[2], extra)
    elif sys.argv[1:2] == ['gen-image-sources'] and len(sys.argv) == 3:
        cmd_gen_image_sources(sys.argv[2])
    elif sys.argv[1:2] == ['gen-home-all'] and len(sys.argv) >= 3:
        extra = sys.argv[3:]
        if extra[:1] == ['--']:
            extra = extra[1:]
        cmd_gen_home_all(sys.argv[2], extra)
    elif sys.argv[1:2] == ['host-sources'] and len(sys.argv) in (2, 3):
        cmd_host_sources(sys.argv[2] if len(sys.argv) == 3 else 'resident')
    elif sys.argv[1:2] == ['host-feature-args'] and len(sys.argv) in (2, 3):
        cmd_host_feature_args(sys.argv[2] if len(sys.argv) == 3 else 'resident')
    elif sys.argv[1:2] == ['clean'] and len(sys.argv) == 2:
        cmd_clean()
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
