#!/usr/bin/env python3
"""Host tests for tools/build/menu-overlay.py (resident modules + menu overlays),
VA-disjointness gate, and tools/build/symbolize-crash.py."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def load_mod(name, rel):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


MOD = load_mod('menu_overlay_tool', 'tools/build/menu-overlay.py')
SYM = load_mod('symbolize_crash', 'tools/build/symbolize-crash.py')


# A debug offset is never an allocatable or absolute symbol of the same name.
debug_header = '[ 6] .debug_info PROGBITS 00000000 06add0 14e57d 00 0 0 1'
unit = '5220: 001306d8 0 NOTYPE WEAK HIDDEN 6 file.c.be42654f'
assert MOD.lto_debug_offsets(debug_header, unit) == {('file.c.be42654f', 0x1306d8)}
for other in ('ABS', 'UND', '2'):
    assert not MOD.lto_debug_offsets(debug_header, unit.replace(' 6 ', f' {other} '))


def make_sealed(app_id, tag=1, abi=1, import_bytes=20, base=MOD.OVERLAY_BASE, payload=b'\x1e\xff\x2f\xe1' * 8):
    file_bytes = MOD.HEADER_BYTES + len(payload)
    mem_bytes = file_bytes
    entry = base + MOD.HEADER_BYTES
    text_end = base + file_bytes
    raw = bytearray(struct.pack(
        '<IIIIII16sIIIIII', MOD.MAGIC, MOD.FORMAT, 0, abi, import_bytes, tag,
        app_id, base, file_bytes, mem_bytes, entry, text_end, 0,
    ) + payload)
    return MOD.seal(raw)


def expect_fail(fn, fragment):
    try:
        fn()
    except SystemExit as exc:
        assert fragment in str(exc), f'expected {fragment!r} in {exc!r}'
        return
    raise AssertionError(f'expected SystemExit containing {fragment!r}')


def test_manifests_and_sealing():
    manifests = MOD.discover_manifests(tree=ROOT)
    by_name = {m['name']: m for m in manifests}
    assert 'credits' in by_name, f'expected credits overlay manifest, got {list(by_name)}'
    assert 'resident' in by_name, f'expected resident module manifest, got {list(by_name)}'

    credits = by_name['credits']
    assert credits['kind'] == 'overlay'
    assert credits['tag'] == 1 and credits['abi'] == 1 and credits['import_bytes'] == 20
    assert credits['entry'] == 'bb_credits_overlay_entry'
    assert not credits.get('allowed_app_imports')

    resident = by_name['resident']
    assert resident['kind'] == 'resident'
    assert int(resident['base'], 0) == MOD.RESIDENT_BASE
    assert resident['max_bytes'] == 256 * 1024
    # A folder build's app (it has bb_folders_bind) loads a larger window; the tool follows the app it builds for.
    assert resident['feature_max_bytes'] == {'bb_folders_bind': MOD.RESIDENT_SLOT_LIMIT}
    plain, folders = dict(resident), dict(resident)
    MOD.resolve_feature_windows([plain], {'bb_resident_module_boot': (0, 'T')})
    MOD.resolve_feature_windows([folders], {'bb_folders_bind': (0, 'T')})
    assert plain['max_bytes'] == 256 * 1024 and folders['max_bytes'] == MOD.RESIDENT_SLOT_LIMIT
    import re
    hdr_txt = (ROOT / 'include/breadbox/resident_module.h').read_text()
    m_imp = re.search(r'_Static_assert\(sizeof\(bb_resident_imports\)\s*==\s*(\d+)u', hdr_txt)
    assert m_imp, 'missing ARM32 bb_resident_imports static assert'
    res_imp_bytes = int(m_imp.group(1))
    assert resident['tag'] == 0x52455331 and resident['abi'] == 1 and resident['import_bytes'] == res_imp_bytes
    assert resident['entry'] == 'bb_resident_module_entry'
    assert not resident.get('allowed_app_imports')

    expect_fail(lambda: MOD.reject_app_imports_manifest(dict(credits, allowed_app_imports=['snprintf'])), 'forbidden')
    expect_fail(lambda: MOD.reject_app_imports_manifest(dict(resident, allowed_app_imports=['malloc'])), 'forbidden')

    app_id = bytes(range(1, 17))
    other_id = bytes(range(17, 33))

    # Credits overlay sealing & tamper matrix
    good_ov = make_sealed(app_id, tag=1, abi=1, import_bytes=20, base=MOD.OVERLAY_BASE)
    MOD.verify_blob_bytes(credits, good_ov, app_id, 'good.bbo')
    bad_crc = bytearray(good_ov)
    bad_crc[-1] ^= 1
    expect_fail(lambda: MOD.verify_blob_bytes(credits, bytes(bad_crc), app_id, 'bad.bbo'), 'CRC-32 mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(credits, good_ov, other_id, 'bad.bbo'), 'app_id mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(credits, make_sealed(app_id, tag=2), app_id, 'bad.bbo'), 'tag mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(credits, make_sealed(app_id, abi=2), app_id, 'bad.bbo'), 'ABI mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(credits, good_ov + b'\x00', app_id, 'bad.bbo'), 'bad sizes')

    # Resident module sealing & tamper matrix
    good_res = make_sealed(app_id, tag=0x52455331, abi=1, import_bytes=res_imp_bytes, base=MOD.RESIDENT_BASE)
    MOD.verify_blob_bytes(resident, good_res, app_id, 'resident.bbm')
    over_cap = make_sealed(app_id, tag=0x52455331, abi=1, import_bytes=res_imp_bytes,
                           base=MOD.RESIDENT_BASE, payload=bytes(resident['max_bytes']))
    expect_fail(lambda: MOD.verify_blob_bytes(resident, over_cap, app_id, 'resident.bbm'), 'bad sizes')
    MOD.verify_blob_bytes(folders, over_cap, app_id, 'resident.bbm')   # fits the folder build's window
    over_folders = make_sealed(app_id, tag=0x52455331, abi=1, import_bytes=res_imp_bytes,
                               base=MOD.RESIDENT_BASE, payload=bytes(folders['max_bytes']))
    expect_fail(lambda: MOD.verify_blob_bytes(folders, over_folders, app_id, 'resident.bbm'), 'bad sizes')
    expect_fail(lambda: MOD.verify_blob_bytes(resident, make_sealed(app_id, tag=0x52455331, abi=1, import_bytes=res_imp_bytes, base=MOD.OVERLAY_BASE), app_id, 'resident.bbm'), 'base mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(resident, make_sealed(app_id, tag=0x52455331, abi=1, import_bytes=res_imp_bytes - 4, base=MOD.RESIDENT_BASE), app_id, 'resident.bbm'), 'ABI mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(resident, good_res, other_id, 'resident.bbm'), 'app_id mismatch')


def test_va_disjoint_gate():
    orig_app_range = MOD.app_arena_range
    try:
        manifests = MOD.discover_manifests(tree=ROOT)
        # Valid non-overlapping ranges pass
        MOD.app_arena_range = lambda _elf, _syms=None: (0x00100000, 0x01246000)
        app_r, ov_r = MOD.check_va_disjoint(manifests, 'dummy.elf', {})
        assert app_r == (0x00100000, 0x01246000) and ov_r == (0x0d000000, 0x0d010000)

        # Core arena colliding with overlay slot fails
        MOD.app_arena_range = lambda _elf, _syms=None: (0x00100000, 0x0d001000)
        expect_fail(lambda: MOD.check_va_disjoint(manifests, 'dummy.elf', {}), 'VA overlap gate FAILED')

        # Core arena colliding with resident module fails
        MOD.app_arena_range = lambda _elf, _syms=None: (0x0d110000, 0x0d120000)
        expect_fail(lambda: MOD.check_va_disjoint(manifests, 'dummy.elf', {}), 'VA overlap gate FAILED')

        # Resident module placed on top of overlay slot fails
        MOD.app_arena_range = lambda _elf, _syms=None: (0x00100000, 0x01246000)
        bad_res = [dict(m, base='0x0d008000') if m['kind'] == 'resident' else m for m in manifests]
        expect_fail(lambda: MOD.check_va_disjoint(bad_res, 'dummy.elf', {}), 'resident base')
    finally:
        MOD.app_arena_range = orig_app_range


def test_crash_symbolization():
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        app_elf = tmp / 'BreadBox.elf'
        app_elf.write_bytes(b'')
        (tmp / 'BreadBox.map').write_text(
            ' .text.main\n'
            '                0x00120000                main\n'
            '                0x00120100                bb_resident_module_boot\n'
        )
        res_map = tmp / 'resident.map'
        res_map.write_text(
            ' .text.mod_menu_overlay_call\n'
            '                0x0d100100                mod_menu_overlay_call\n'
            '                0x0d100240                bb_resident_module_entry\n'
        )
        ov_map = tmp / 'credits.map'
        ov_map.write_text(
            ' .text.bb_credits_overlay_entry\n'
            '                0x0d000158                bb_credits_overlay_entry\n'
        )
        mjson = tmp / 'BreadBox.modules.json'
        mjson.write_text(json.dumps({
            'app_elf': str(app_elf),
            'app_id': '00' * 16,
            'app_range': ['0x00100000', '0x01246000'],
            'overlay_slot': ['0x0d000000', '0x0d010000'],
            'images': [
                {'name': 'resident', 'kind': 'resident', 'base': '0x0d100000',
                 'mem_end': '0x0d103000', 'elf': str(tmp / 'no.elf'), 'map': str(res_map)},
                {'name': 'credits', 'kind': 'overlay', 'base': '0x0d000000',
                 'mem_end': '0x0d002000', 'elf': str(tmp / 'no.elf'), 'map': str(ov_map)},
            ],
        }))

        regions = SYM.load_regions(app_elf, mjson)
        assert '[app] main+0x14' in SYM.symbolize_pc(0x00120014, regions, None)
        assert '[resident:resident] mod_menu_overlay_call+0x28' in SYM.symbolize_pc(0x0d100128, regions, None)
        assert '[overlay:credits] bb_credits_overlay_entry+0x10' in SYM.symbolize_pc(0x0d000168, regions, None)
        assert '[unmapped]' in SYM.symbolize_pc(0x20000000, regions, None)

        # Synthetic Luma crash dump with PC in resident module and LR in app
        regs = [0] * 20
        regs[13] = 0x0ffff000
        regs[14] = 0x0012010c
        regs[15] = 0x0d100128
        regs[19] = 0x00000000
        stack = struct.pack('<2I', 0x0d000168, 0xdeadbeef)
        hdr = struct.pack('<9I', 0xDEADC0DE, 0xDEADCAFE, 1, 11, 3, 0, 0, len(stack), 0)
        dmp = tmp / 'crash.dmp'
        dmp.write_bytes(hdr + struct.pack('<20I', *regs) + stack)
        info = SYM.parse_luma_dump(dmp)
        assert info['processor'] == 'ARM11' and info['type'] == 'Data abort'
        assert info['pc'] == 0x0d100128 and info['lr'] == 0x0012010c
        assert 0x0d000168 in info['stack_words']


def test_build_outputs_gitignored():
    manifests = MOD.discover_manifests(tree=ROOT)
    expected = [
        ROOT / 'build/3ds/BreadBox.modules.json',
        *(ROOT / 'build/3ds/generated' / f for f in MOD.GENERATED_RESIDENT_FILES),
    ]
    for spec in manifests:
        _, _, _, _, ext, subdir = MOD.spec_layout(spec)
        name = spec['name']
        expected.extend([
            ROOT / 'assets/romfs' / subdir / f'{name}{ext}',
            ROOT / 'build' / subdir / name / f'{name}{ext}',
            ROOT / 'build' / subdir / name / f'{name}.elf',
            ROOT / 'build' / subdir / name / f'{name}.map',
        ])
        if spec.get('kind') == 'resident':
            expected.extend(ROOT / 'build' / subdir / name / 'gen' / f for f in MOD.GENERATED_RESIDENT_FILES)
    MOD.check_outputs_git_clean(ROOT, expected)

    with tempfile.TemporaryDirectory() as td:
        repo = Path(td)
        subprocess.run(['git', 'init', '-q', str(repo)], check=True)
        out = repo / 'build/3ds/BreadBox.modules.json'
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text('{}\n')
        expect_fail(lambda: MOD.check_outputs_git_clean(repo, [out]), 'visible to git')
        (repo / '.gitignore').write_text('*.modules.json\n')
        MOD.check_outputs_git_clean(repo, [out])


def test_resident_parts_fragments():
    manifests = MOD.discover_manifests(tree=ROOT)
    resident = next(m for m in manifests if m['name'] == 'resident')
    # Real tree fragments merge in stable filename order; check baseline prefix/subset
    # so future lanes adding parts/<feature>.json never need to edit this test.
    part_names = [p['name'] for p in resident['_parts']]
    base_parts = [
        'spine_paper', 'shelf_frame', 'page_turn', 'doodle', 'box_fallback',
        'codebreaker', 'cheat_undo', 'cheatdb', 'cheats',
    ]
    assert part_names[:len(base_parts)] == base_parts, part_names
    base_sources = [
        'menu_runtime.c', 'mod_libc.c', 'spine_paper.c', 'shelf_frame.c',
        'page_turn_model.c', 'page_curl_draw.c', 'doodle_engine.c',
        'box_fallback.c', 'box_fallback_strap.c', 'gba_cheat_code.c',
        'cheat_undo.c', 'bb_cheatdb.c', 'bb_cheats.c',
    ]
    assert resident['sources'][:len(base_sources)] == base_sources, resident['sources']
    base_ofiles = {
        'box_fallback.o', 'spine_paper.o', 'shelf_frame.o', 'page_turn_model.o',
        'page_curl_draw.o', 'doodle_model.o', 'gba_cheat_code.o', 'cheat_undo.o',
        'bb_cheatdb.o', 'bb_cheats.o',
    }
    assert base_ofiles.issubset(resident['trampoline_ofiles']), resident['trampoline_ofiles']

    # Synthetic tree: adding a new feature fragment requires zero edits to shared files
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        inc_dir = tmp / 'include/breadbox'
        mod_dir = tmp / 'modules/resident'
        parts_dir = mod_dir / 'parts'
        inc_dir.mkdir(parents=True)
        parts_dir.mkdir(parents=True)
        (inc_dir / 'shared_alpha.h').write_text('typedef struct { int x; } alpha_arg;\n')
        (mod_dir / 'menu_runtime.c').write_text('')
        (mod_dir / 'mod_libc.c').write_text('')
        (mod_dir / 'alpha.c').write_text('')
        (mod_dir / 'beta.c').write_text('')
        (mod_dir / 'module.json').write_text(json.dumps({
            'name': 'resident', 'kind': 'resident', 'base': '0x0d100000',
            'max_bytes': 131072, 'tag': 1380274993, 'abi': 1, 'import_bytes': 144,
            'entry': 'bb_resident_module_entry',
            'sources': ['menu_runtime.c', 'mod_libc.c'],
            'host_exclude_sources': ['mod_libc.c'],
            'forbid_app_symbols': ['bb_resident_module_entry'],
        }))
        (parts_dir / '01_base.h').write_text('typedef struct { int (*a)(void); } bb_base_api;\n')
        (parts_dir / '01_base_runtime.inc').write_text('extern int mod_a(void);\nstatic const bb_base_api base_api = { .a = mod_a };\n')
        (parts_dir / '01_base_test.inc').write_text('static void test_part_base(const bb_resident_exports *exp) { (void)exp->base->a(); }\n')
        (parts_dir / '01_base.json').write_text(json.dumps({
            'name': 'base', 'headers': ['shared_alpha.h'], 'sources': ['alpha.c'],
            'trampoline_ofiles': ['alpha.o'], 'forbid_app_symbols': ['mod_a'],
            'api_header': '01_base.h',
            'export': {'field': 'base', 'type': 'bb_base_api', 'table': 'base_api', 'methods': ['a']},
            'runtime_inc': '01_base_runtime.inc', 'host_test': '01_base_test.inc',
        }))
        (parts_dir / 'zeta.h').write_text('typedef struct { int (*z)(void); } bb_zeta_api;\n')
        (parts_dir / 'zeta_runtime.inc').write_text('extern int mod_z(void);\nstatic const bb_zeta_api zeta_api = { .z = mod_z };\n')
        (parts_dir / 'zeta_test.inc').write_text('static void test_part_zeta(const bb_resident_exports *exp) { (void)exp->zeta->z(); }\n')
        (parts_dir / 'zeta.json').write_text(json.dumps({
            'name': 'zeta', 'sources': ['beta.c'], 'trampoline_ofiles': ['beta.o'],
            'forbid_app_symbols': ['mod_z'], 'api_header': 'zeta.h',
            'export': {'field': 'zeta', 'type': 'bb_zeta_api', 'table': 'zeta_api', 'methods': ['z']},
            'runtime_inc': 'zeta_runtime.inc', 'host_test': 'zeta_test.inc',
        }))

        spec = MOD.discover_manifests(['resident'], tree=tmp)[0]
        assert [p['name'] for p in spec['_parts']] == ['base', 'zeta']
        assert spec['sources'] == ['menu_runtime.c', 'mod_libc.c', 'alpha.c', 'beta.c']
        gen = MOD.generate_resident_parts(spec, tmp / 'gen')
        for fname in MOD.GENERATED_RESIDENT_FILES:
            assert (gen / fname).is_file(), fname
        exports_txt = (gen / 'resident_parts_exports.h').read_text()
        assert exports_txt.index('bb_base_api *base;') < exports_txt.index('bb_zeta_api *zeta;')
        assert 'RESIDENT_TRAMPOLINE_OFILES := alpha.o beta.o' in (gen / 'resident_parts.mk').read_text()
        assert 'sizeof(bb_zeta_api) == 1u * sizeof(void (*)(void))' in (gen / 'resident_parts_types.h').read_text()
        assert 'check_resident_exports_distinct(exp);' in (gen / 'resident_parts_host_tests.h').read_text()


        (parts_dir / 'storage_test.inc').write_text(
            'static void test_part_storage(const bb_resident_exports *exp) { (void)exp->storage->bind(0); }\n'.replace('\\n', '\n'))
        (parts_dir / 'storage.json').write_text(json.dumps({
            'name': 'storage', 'host_test': 'storage_test.inc',
            'feature_sources': {'app_storage': {'define': 'FOLDERS=1', 'sources': []},
                                'app_only_test': {'define': 'ONLY_TEST=1', 'sources': [], 'host': False}},
            'direct_exports': [{'field': 'storage', 'decl': 'const struct storage *storage;',
                                'impl': 'storage_table', 'when': 'FOLDERS', 'data_bytes': 1}],
        }))
        spec = MOD.discover_manifests(['resident'], tree=tmp)[0]
        assert spec['feature_sources']['app_storage']['define'] == 'FOLDERS=1'
        # A feature marked host: false reaches the 3DS module build (by its app symbol), never the host test's arguments.
        host_args = io.StringIO()
        with contextlib.redirect_stdout(host_args):
            MOD.cmd_host_feature_args('resident', tree=tmp)
        assert '-DFOLDERS=1' in host_args.getvalue() and 'ONLY_TEST' not in host_args.getvalue(), host_args.getvalue()
        gen = MOD.generate_resident_parts(spec, tmp / 'gen')
        assert '#if FOLDERS\n out->storage = &storage_table;\n#endif' in (gen / 'resident_parts_assign.h').read_text()
        assert 'bb_resident_data_in_range(exp->storage, 1u' in (gen / 'resident_parts_valid_tables.h').read_text()
        assert 'exp->storage' not in (gen / 'resident_parts_valid_fns.h').read_text()
        storage_fixture = parts_dir / 'storage_test.inc'
        good_fixture = storage_fixture.read_text()
        storage_fixture.write_text('static void test_part_storage(const bb_resident_exports *exp) { (void)exp->storage; }\n')
        expect_fail(lambda: MOD.discover_manifests(['resident'], tree=tmp), 'a method of exp->storage')
        storage_fixture.write_text(good_fixture)

        # Negative matrix: duplicate name, duplicate field, reserved field, duplicate source,
        # non-shared header, traversal, missing host_test, and uncalled exported method
        (parts_dir / 'empty_test.inc').write_text('/* exp->uncalled->u() in comment does not count */\nstatic void test_part_uncalled(const bb_resident_exports *exp) { (void)exp; }\n')
        bad_path = parts_dir / 'zz_bad.json'
        for payload, want in [
            ({'name': 'zeta'}, 'duplicate part name'),
            ({'name': 'dup_src', 'sources': ['alpha.c']}, 'duplicate source'),
            ({'name': 'dup_fld', 'export': {'field': 'base', 'type': 't', 'table': 't', 'methods': ['a']}}, 'duplicate or reserved'),
            ({'name': 'res_fld', 'export': {'field': 'abi', 'type': 't', 'table': 't', 'methods': ['a']}}, 'duplicate or reserved'),
            ({'name': 'bad_hdr', 'headers': ['missing_shell.h']}, 'missing file'),
            ({'name': 'bad_path', 'api_header': '../escape.h'}, 'unsafe filename'),
            ({'name': 'no_test', 'export': {'field': 'nt', 'type': 't', 'table': 't', 'methods': ['m']}}, 'must declare host_test'),
            ({'name': 'uncalled', 'export': {'field': 'uncalled', 'type': 't', 'table': 't', 'methods': ['u']}, 'host_test': 'empty_test.inc'}, 'missing calls for exported method'),
            ({'name': 'path_exit', 'sources': ['../../../outside.c']}, 'invalid source'),
            ({'name': 'dup_feature', 'feature_sources': {'app_storage': {'sources': []}}}, 'duplicate feature'),
        ]:
            bad_path.write_text(json.dumps(payload))
            expect_fail(lambda: MOD.discover_manifests(['resident'], tree=tmp), want)
        bad_path.unlink()


def test_trampoline_stamp_rebuilds_on_add_and_remove():
    """Verify build/3ds/Makefile's .resident-trampolines stamp forces rebuild on add and remove."""
    mk_src = (ROOT / 'build/3ds/Makefile').read_text()
    assert '.resident-trampolines:' in mk_src and '$(OFILES_SOURCES): .resident-trampolines' in mk_src
    with tempfile.TemporaryDirectory() as td:
        d = Path(td)
        (d / 'foo.c').write_text('int x = 1;\n')
        (d / 'Makefile').write_text(
            'OFILES_SOURCES := foo.o\n'
            '-include resident_parts.mk\n'
            '.PHONY: resident-trampolines-force\n'
            'resident-trampolines-force:\n'
            '.resident-trampolines: resident-trampolines-force\n'
            '\t@printf "%s\\n" "$(RESIDENT_TRAMPOLINE_OFILES)" | cmp -s - $@ || printf "%s\\n" "$(RESIDENT_TRAMPOLINE_OFILES)" > $@\n'
            '$(OFILES_SOURCES): .resident-trampolines\n'
            '$(RESIDENT_TRAMPOLINE_OFILES): CFLAGS += -DBB_USE_RESIDENT_MODULE=1\n'
            'foo.o: foo.c\n'
            '\t@printf "%s\\n" "$(CFLAGS)" > $@\n'
            '\t@echo REBUILT:$(CFLAGS)\n'
        )
        run_mk = lambda: subprocess.check_output(['make', '-s', 'foo.o'], cwd=d, text=True).strip()
        (d / 'resident_parts.mk').write_text('RESIDENT_TRAMPOLINE_OFILES :=\n')
        assert run_mk() == 'REBUILT:'
        assert run_mk() == ''  # unchanged: no spurious rebuild
        # Add foo.o -> must rebuild with -DBB_USE_RESIDENT_MODULE=1
        (d / 'resident_parts.mk').write_text('RESIDENT_TRAMPOLINE_OFILES := foo.o\n')
        assert '-DBB_USE_RESIDENT_MODULE=1' in run_mk()
        assert run_mk() == ''  # unchanged: no spurious rebuild
        # Remove foo.o -> must rebuild WITHOUT -DBB_USE_RESIDENT_MODULE=1
        (d / 'resident_parts.mk').write_text('RESIDENT_TRAMPOLINE_OFILES :=\n')
        out = run_mk()
        assert out.startswith('REBUILT:') and 'BB_USE_RESIDENT_MODULE' not in out


def test_verify_includes_generated_clean_audit():
    """Production cmd_verify must audit generated resident paths with check_outputs_git_clean."""
    with tempfile.TemporaryDirectory() as td:
        repo = Path(td)
        subprocess.run(['git', 'init', '-q', str(repo)], check=True)
        (repo / '.gitignore').write_text('*.modules.json\nassets/romfs/modules/\nbuild/modules/\n')
        gen_file = repo / 'build/3ds/generated/resident_parts.mk'
        gen_file.parent.mkdir(parents=True, exist_ok=True)
        gen_file.write_text('RESIDENT_TRAMPOLINE_OFILES :=\n')
        expect_fail(lambda: MOD.check_outputs_git_clean(repo, [gen_file]), 'visible to git')
        with (repo / '.gitignore').open('a') as f:
            f.write('/build/3ds/generated/\n')
        MOD.check_outputs_git_clean(repo, [gen_file])
    # Also confirm cmd_verify itself wires GENERATED_RESIDENT_FILES into emitted_paths
    src = (ROOT / 'tools/build/menu-overlay.py').read_text()
    assert "emitted_paths.extend(tree / 'build' / '3ds' / 'generated' / f for f in GENERATED_RESIDENT_FILES)" in src
    assert "emitted_paths.extend(out_dir / 'gen' / f for f in GENERATED_RESIDENT_FILES)" in src


def test_no_tracked_in_late_bss_guard():
    """check-menu-overlays.py must reject any gpSP/JIT/arena symbol placed in or after .bb_late_bss."""
    gate = load_mod('check_menu_overlays_tool', 'tools/layout/check-menu-overlays.py')
    secs = {'.bb_late_bss': (0x01245140, 0x0, 0xcb8, 8, 3)}
    ok_syms = {'gpsp_gba_smc_stm_count': [0x0124512c], 'gpsp_reg': [0x00928b20], 'app_var': [0x01245200]}
    assert gate.check_no_tracked_in_late_bss(ok_syms, secs) == []
    bad_syms = {'gpsp_gba_smc_stm_count': [0x01245dd0], 'gpsp_reg': [0x00928b20]}
    errs = gate.check_no_tracked_in_late_bss(bad_syms, secs)
    assert len(errs) == 1 and 'gpsp_gba_smc_stm_count' in errs[0], errs


def test_resident_toss_link_guard():
    """check-menu-overlays.py must reject a folders resident.elf missing either Toss recovery symbol."""
    gate = load_mod('check_menu_overlays_tool', 'tools/layout/check-menu-overlays.py')
    assert gate.check_resident_toss_symbols({'other_sym': [0x0d100100]}) == []
    ok = {
        'resident_folder_exports': [0x0d110000],
        'postcard_recover_toss_folder': [0x0d120000],
        'postcard_has_pending_toss': [0x0d120100],
    }
    assert gate.check_resident_toss_symbols(ok) == []
    for drop in ('postcard_recover_toss_folder', 'postcard_has_pending_toss'):
        bad = {k: v for k, v in ok.items() if k != drop}
        errs = gate.check_resident_toss_symbols(bad)
        assert len(errs) == 1 and drop in errs[0], (drop, errs)
    both_missing = gate.check_resident_toss_symbols({'resident_folder_exports': [0x0d110000]})
    assert len(both_missing) == 1 and 'postcard_recover_toss_folder' in both_missing[0] and 'postcard_has_pending_toss' in both_missing[0]


def test_odd_rodata_image_keeps_declared_size():
    """Regression (2026-12-10): an image whose read-only data ends off a 4-byte boundary and has no data after it
    was cut short by objcopy (21,114 B) while it declared ALIGN(4) of that end (21,116 B), and verify refused it."""
    gcc, ld, objcopy = (Path(str(MOD.ARM) + t) for t in ('gcc', 'ld', 'objcopy'))
    if not gcc.is_file():
        print('odd-rodata image check skipped: no ARM toolchain')
        return
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        (t / 'm.c').write_text('const char odd[] = "abcde"; const char *get(void) { return odd; }\n')
        (t / 'm.ld').write_text(MOD.linker_script(MOD.OVERLAY_BASE, 65536))
        subprocess.run([str(gcc), '-c', '-Os', '-marm', '-fno-common', str(t / 'm.c'), '-o', str(t / 'm.o')], check=True)
        subprocess.run([str(ld), '-T', str(t / 'm.ld'), str(t / 'm.o'), '-o', str(t / 'm.elf')], check=True)
        subprocess.run([str(objcopy), '-O', 'binary', str(t / 'm.elf'), str(t / 'm.bin')], check=True)
        out = subprocess.run([str(MOD.ARM) + 'nm', str(t / 'm.elf')], capture_output=True, text=True, check=True).stdout
        file_bytes = int(next(l.split()[0] for l in out.splitlines() if l.endswith(' __overlay_file_bytes')), 16)
        assert (t / 'm.bin').stat().st_size == file_bytes and file_bytes % 4 == 0, (file_bytes, (t / 'm.bin').stat().st_size)


def main():
    test_odd_rodata_image_keeps_declared_size()
    test_manifests_and_sealing()
    test_va_disjoint_gate()
    test_crash_symbolization()
    test_build_outputs_gitignored()
    test_resident_parts_fragments()
    test_trampoline_stamp_rebuilds_on_add_and_remove()
    test_verify_includes_generated_clean_audit()
    test_no_tracked_in_late_bss_guard()
    test_resident_toss_link_guard()
    print('menu-overlay and resident-module build/VA/symbolize/gitignore checks PASS')


if __name__ == '__main__':
    main()
