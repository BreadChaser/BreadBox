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
import sys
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

    # Home-only image manifest (1 MiB, ingame_loadable=false) + In-game image manifest (256 KiB cap, ING1)
    assert 'home' in by_name, f'expected home image manifest, got {list(by_name)}'
    home = by_name['home']
    assert home['kind'] == 'home'
    assert int(home['base'], 0) == MOD.HOME_BASE
    assert home['ingame_loadable'] is False and home['max_bytes'] == MOD.HOME_SLOT_LIMIT
    assert home['tag'] == 0x484f4d31 and home['abi'] == 5 and home['import_bytes'] == 12
    assert home['entry'] == 'bb_home_image_entry'
    hreq, _ = MOD.load_home_exports(home)
    assert 'ui_begin' in hreq
    good_home = make_sealed(app_id, tag=0x484f4d31, abi=5, import_bytes=12, base=MOD.HOME_BASE)
    MOD.verify_blob_bytes(home, good_home, app_id, 'home.bbh')
    expect_fail(lambda: MOD.verify_blob_bytes(home, good_home, other_id, 'home.bbh'), 'app_id mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(home, make_sealed(app_id, tag=0x484f4d31, abi=5, import_bytes=12, base=MOD.RESIDENT_BASE), app_id, 'home.bbh'), 'base mismatch')

    assert 'ingame' in by_name, f'expected ingame image manifest, got {list(by_name)}'
    ingame = by_name['ingame']
    assert ingame['kind'] == 'ingame'
    assert int(ingame['base'], 0) == MOD.INGAME_BASE
    assert ingame['ingame_loadable'] is True and ingame['max_bytes'] == MOD.INGAME_IMAGE_MAX_BYTES
    assert ingame['tag'] == 0x494e4731 and ingame['abi'] == 2 and ingame['import_bytes'] == 12
    assert ingame['entry'] == 'bb_ingame_image_entry'
    req, _ = MOD.load_home_exports(ingame)
    assert 'ui_begin' in req and 'r15_draw_settings_screen' in req
    with tempfile.TemporaryDirectory() as td:
        MOD.generate_home_exports_keep([home, ingame], Path(td))
        gen_c = (Path(td) / 'bb_home_exports_keep.c').read_text()
        assert '.bb_home_exports' in gen_c and 'ui_begin' in gen_c and 'r15_draw_settings_screen' in gen_c
    good_ingame = make_sealed(app_id, tag=0x494e4731, abi=2, import_bytes=12, base=MOD.INGAME_BASE)
    MOD.verify_blob_bytes(ingame, good_ingame, app_id, 'ingame.bbp')
    expect_fail(lambda: MOD.verify_blob_bytes(ingame, good_ingame, other_id, 'ingame.bbp'), 'app_id mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(ingame, make_sealed(app_id, tag=0x494e4731, abi=2, import_bytes=12, base=MOD.HOME_BASE), app_id, 'ingame.bbp'), 'base mismatch')
    expect_fail(lambda: MOD.verify_blob_bytes(ingame, make_sealed(app_id, tag=0x484f4d31, abi=2, import_bytes=12, base=MOD.INGAME_BASE), app_id, 'ingame.bbp'), 'tag mismatch')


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

        # Core arena colliding with Home image fails
        MOD.app_arena_range = lambda _elf, _syms=None: (0x0d210000, 0x0d220000)
        expect_fail(lambda: MOD.check_va_disjoint(manifests, 'dummy.elf', {}), 'VA overlap gate FAILED')
        MOD.app_arena_range = lambda _elf, _syms=None: (0x00100000, 0x01246000)
        bad_home = [dict(m, base='0x0d100000') if m['kind'] == 'home' else m for m in manifests]
        expect_fail(lambda: MOD.check_va_disjoint(bad_home, 'dummy.elf', {}), 'home base')

        # Core arena colliding with in-game image fails; wrong base fails
        MOD.app_arena_range = lambda _elf, _syms=None: (0x0d310000, 0x0d320000)
        expect_fail(lambda: MOD.check_va_disjoint(manifests, 'dummy.elf', {}), 'VA overlap gate FAILED')
        MOD.app_arena_range = lambda _elf, _syms=None: (0x00100000, 0x01246000)
        bad_ingame = [dict(m, base='0x0d200000') if m['kind'] == 'ingame' else m for m in manifests]
        expect_fail(lambda: MOD.check_va_disjoint(bad_ingame, 'dummy.elf', {}), 'ingame base')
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
        home_map = tmp / 'home.map'
        home_map.write_text(
            ' .text.bb_home_image_entry\n'
            '                0x0d200100                bb_home_image_entry\n'
        )
        ingame_map = tmp / 'ingame.map'
        ingame_map.write_text(
            ' .text.bb_settings_run\n'
            '                0x0d300400                bb_settings_run\n'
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
                {'name': 'home', 'kind': 'home', 'base': '0x0d200000',
                 'mem_end': '0x0d210000', 'elf': str(tmp / 'no.elf'), 'map': str(home_map)},
                {'name': 'ingame', 'kind': 'ingame', 'base': '0x0d300000',
                 'mem_end': '0x0d310000', 'elf': str(tmp / 'no.elf'), 'map': str(ingame_map)},
                {'name': 'credits', 'kind': 'overlay', 'base': '0x0d000000',
                 'mem_end': '0x0d002000', 'elf': str(tmp / 'no.elf'), 'map': str(ov_map)},
            ],
        }))

        regions = SYM.load_regions(app_elf, mjson)
        assert '[app] main+0x14' in SYM.symbolize_pc(0x00120014, regions, None)
        assert '[resident:resident] mod_menu_overlay_call+0x28' in SYM.symbolize_pc(0x0d100128, regions, None)
        assert '[home:home] bb_home_image_entry+0x20' in SYM.symbolize_pc(0x0d200120, regions, None)
        assert '[ingame:ingame] bb_settings_run+0x20' in SYM.symbolize_pc(0x0d300420, regions, None)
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


SKIPPED_ARM_TESTS = []


def test_odd_rodata_image_keeps_declared_size():
    """Regression (2026-12-10): an image whose read-only data ends off a 4-byte boundary and has no data after it
    was cut short by objcopy (21,114 B) while it declared ALIGN(4) of that end (21,116 B), and verify refused it."""
    gcc, ld, objcopy = (Path(str(MOD.ARM) + t) for t in ('gcc', 'ld', 'objcopy'))
    if not gcc.is_file():
        SKIPPED_ARM_TESTS.append('test_odd_rodata_image_keeps_declared_size')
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


def test_home_allowlist_audit():
    """Home image audit accepts allowlisted exports and their __wrap_ targets, and rejects unallowlisted imports."""
    gcc, ld, objcopy = (Path(str(MOD.ARM) + t) for t in ('gcc', 'ld', 'objcopy'))
    if not gcc.is_file():
        SKIPPED_ARM_TESTS.append('test_home_allowlist_audit')
        return
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        (t / 'exports.txt').write_text('allowed_fn\n')
        (t / 'm.c').write_text(
            'extern int allowed_fn(void); extern int __wrap_allowed_fn(void);\n'
            '__attribute__((section(".bb_overlay.header"))) const unsigned hdr[16] = {0};\n'
            'unsigned entry(void) { return (unsigned)allowed_fn(); }\n'
        )
        (t / 'm.ld').write_text(MOD.linker_script(MOD.HOME_BASE, 65536, home=True))
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', '-fno-common', str(t / 'm.c'), '-o', str(t / 'm.o')], check=True)
        # Build a synthetic app.elf and strip-extract symbols just as build_one does
        (t / 'app.c').write_text('int allowed_fn(void){return 1;} int __wrap_allowed_fn(void){return 2;} int secret_fn(void){return 3;}\n')
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', str(t / 'app.c'), '-o', str(t / 'app.o')], check=True)
        subprocess.run([str(ld), '-e', 'allowed_fn', '-Ttext=0x00100000', str(t / 'app.o'), '-o', str(t / 'app.elf')], check=True)
        (t / 'keep.txt').write_text('allowed_fn\n__wrap_allowed_fn\n')
        subprocess.run([str(objcopy), '--extract-symbol', '--strip-all',
                        f'--keep-symbols={t / "keep.txt"}', str(t / 'app.elf'), str(t / 'imports.elf')], check=True)
        app_syms = {'allowed_fn': (0x100000, 'T'), '__wrap_allowed_fn': (0x100008, 'T'), 'secret_fn': (0x100010, 'T')}
        subprocess.run([str(gcc), *MOD.ARCH, '-nostdlib', '-Wl,--no-warn-rwx-segments', '-T', str(t / 'm.ld'),
                        f'-Wl,-Map,{t / "m.map"}', '-Wl,--cref', '-Wl,--wrap=allowed_fn',
                        f'-Wl,-R,{t / "imports.elf"}', str(t / 'm.o'), '-o', str(t / 'm.elf')], check=True)
        spec = {'name': 'home', 'kind': 'home', 'base': f'{MOD.HOME_BASE:#x}', 'max_bytes': 65536,
                'entry': 'entry', 'exports_file': 'exports.txt', '_dir': t}
        probs = MOD.audit_image_elf(spec, str(t / 'm.elf'), str(t / 'm.map'), app_syms, obj_paths=[t / 'm.o'])
        assert not probs, probs
        # Unallowlisted import must be rejected by audit_image_elf even if present in imports.elf
        (t / 'keep_bad.txt').write_text('allowed_fn\n__wrap_allowed_fn\nsecret_fn\n')
        subprocess.run([str(objcopy), '--extract-symbol', '--strip-all',
                        f'--keep-symbols={t / "keep_bad.txt"}', str(t / 'app.elf'), str(t / 'imports.elf')], check=True)
        (t / 'bad.c').write_text(
            'extern int secret_fn(void);\n'
            '__attribute__((section(".bb_overlay.header"))) const unsigned hdr[16] = {0};\n'
            'unsigned entry(void) { return (unsigned)secret_fn(); }\n'
        )
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', '-fno-common', str(t / 'bad.c'), '-o', str(t / 'bad.o')], check=True)
        subprocess.run([str(gcc), *MOD.ARCH, '-nostdlib', '-Wl,--no-warn-rwx-segments', '-T', str(t / 'm.ld'),
                        f'-Wl,-Map,{t / "bad.map"}', '-Wl,--cref',
                        f'-Wl,-R,{t / "imports.elf"}', str(t / 'bad.o'), '-o', str(t / 'bad.elf')], check=True)
        bad_probs = MOD.audit_image_elf(spec, str(t / 'bad.elf'), str(t / 'bad.map'), app_syms, obj_paths=[t / 'bad.o'])
        assert any('unallowlisted app import secret_fn' in p for p in bad_probs), bad_probs

        # Fix 1 regression: an unlisted weak import resolves to 0 in the static image link and
        # disappears from `nm -u` on the final ELF. audit_image_elf MUST inspect .o inputs and fail.
        (t / 'weak_unlisted.c').write_text(
            'extern int allowed_fn(void);\n'
            'extern int secret_fn(void) __attribute__((weak));\n'
            '__attribute__((section(".bb_overlay.header"))) const unsigned hdr[16] = {0};\n'
            'unsigned entry(void) { return (unsigned)(allowed_fn() + (secret_fn ? secret_fn() : 0)); }\n'
        )
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', '-fno-common',
                        str(t / 'weak_unlisted.c'), '-o', str(t / 'weak_unlisted.o')], check=True)
        (t / 'keep_ok.txt').write_text('allowed_fn\n__wrap_allowed_fn\n')
        subprocess.run([str(objcopy), '--extract-symbol', '--strip-all',
                        f'--keep-symbols={t / "keep_ok.txt"}', str(t / 'app.elf'), str(t / 'imports_ok.elf')], check=True)
        subprocess.run([str(gcc), *MOD.ARCH, '-nostdlib', '-Wl,--no-warn-rwx-segments', '-T', str(t / 'm.ld'),
                        f'-Wl,-Map,{t / "weak_unlisted.map"}', '-Wl,--cref', '-Wl,--wrap=allowed_fn',
                        f'-Wl,-R,{t / "imports_ok.elf"}', str(t / 'weak_unlisted.o'), '-o', str(t / 'weak_unlisted.elf')], check=True)
        weak_probs = MOD.audit_image_elf(spec, str(t / 'weak_unlisted.elf'), str(t / 'weak_unlisted.map'),
                                         app_syms, obj_paths=[t / 'weak_unlisted.o'])
        assert any('unallowlisted weak import secret_fn' in p for p in weak_probs), weak_probs

        # Even if listed as ?secret_fn in exports.txt, if the app defines secret_fn and imports.elf
        # lacked it (resolving to NULL), the audit must fail.
        (t / 'exports_opt.txt').write_text('allowed_fn\n?secret_fn\n?absent_opt_fn\n')
        spec_opt = dict(spec, exports_file='exports_opt.txt')
        null_opt_probs = MOD.audit_image_elf(spec_opt, str(t / 'weak_unlisted.elf'), str(t / 'weak_unlisted.map'),
                                             app_syms, obj_paths=[t / 'weak_unlisted.o'])
        assert any('optional import secret_fn exists in app ELF but resolved to NULL' in p for p in null_opt_probs), null_opt_probs

        # When ?absent_opt_fn is listed and truly absent from app_syms, weak NULL is allowed.
        (t / 'weak_absent.c').write_text(
            'extern int allowed_fn(void);\n'
            'extern int absent_opt_fn(void) __attribute__((weak));\n'
            '__attribute__((section(".bb_overlay.header"))) const unsigned hdr[16] = {0};\n'
            'unsigned entry(void) { return (unsigned)(allowed_fn() + (absent_opt_fn ? absent_opt_fn() : 0)); }\n'
        )
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', '-fno-common',
                        str(t / 'weak_absent.c'), '-o', str(t / 'weak_absent.o')], check=True)
        subprocess.run([str(gcc), *MOD.ARCH, '-nostdlib', '-Wl,--no-warn-rwx-segments', '-T', str(t / 'm.ld'),
                        f'-Wl,-Map,{t / "weak_absent.map"}', '-Wl,--cref', '-Wl,--wrap=allowed_fn',
                        f'-Wl,-R,{t / "imports_ok.elf"}', str(t / 'weak_absent.o'), '-o', str(t / 'weak_absent.elf')], check=True)
        absent_probs = MOD.audit_image_elf(spec_opt, str(t / 'weak_absent.elf'), str(t / 'weak_absent.map'),
                                           app_syms, obj_paths=[t / 'weak_absent.o'])
        assert not absent_probs, absent_probs


def test_home_define_parity_seven_profiles():
    """Fix 3 regression: all 6 model/profile builds + 1 hook build produce distinct define hashes
    and verify_blob_bytes accepts only the matching build's define hash."""
    base = ['-D__3DS__', '-DBB_STATE_PREFLIGHT', '-DBB_CHEAT_EXTENDED_KEY=1', '-DBB_NES_RESIDENT_CART=1',
            '-DBB_RETRO_SPEED=1', '-DBB_DESCRIPTOR_GAME_ROWS=1', '-DPSX3D_PS1_OVERCLOCK_PRESETS']
    profiles = {
        'shipping-dev':     base + ['-DBB_NEW_GAME_FOLDERS=1', '-DBB_DEV_REMOTE=1'],
        'shipping-poison':  base + ['-DBB_NEW_GAME_FOLDERS=1', '-DBB_DEV_REMOTE=1', '-DBB_HOME_IMAGE_POISON=1'],
        'release-shipping': base + ['-DBB_NEW_GAME_FOLDERS=1', '-DBB_DEV_REMOTE=0'],
        'loose-dev':        base + ['-DBB_NEW_GAME_FOLDERS=0', '-DBB_DEV_REMOTE=1'],
        'oldmode-dev':      base + ['-DBB_NEW_GAME_FOLDERS=1', '-DBB_DEV_REMOTE=1', '-DBB_OLDMODE'],
        'release-loose':    base + ['-DBB_NEW_GAME_FOLDERS=0', '-DBB_DEV_REMOTE=0'],
        'hooks-fixtures':   base + ['-DBB_NEW_GAME_FOLDERS=1', '-DBB_DEV_REMOTE=1', '-DBB_UI_FIXTURES=1'],
    }
    hashes = {}
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        for name, flags in profiles.items():
            # Noise flags (-O2, -I..., -DBB_SOURCE_REV=...) must not alter the define hash.
            noisy = ['-O2', '-Ifoo', '-DBB_SOURCE_REV="abc123"', *flags]
            _, h1 = MOD.generate_home_defines(t / name, noisy, tree=ROOT)
            _, h2 = MOD.canonicalize_home_defines(list(reversed(flags)), tree=ROOT)
            assert h1 == h2 and h1 != 0, (name, h1, h2)
            assert f'0x{h1:08x}u' in (t / name / 'bb_home_defines.h').read_text()
            hashes[name] = h1
        assert len(set(hashes.values())) == len(profiles), f'define hash collision: {hashes}'

        # Build sealed blobs for each profile and verify 7x7 matrix: accept own, refuse every other.
        aid = bytes(range(1, 17))
        spec = {'name': 'home', 'kind': 'home', 'tag': 0x484f4d31, 'abi': 1, 'import_bytes': 12,
                'base': f'{MOD.HOME_BASE:#x}', 'max_bytes': 65536}
        blobs = {}
        for name, hval in hashes.items():
            raw = bytearray(4096)
            struct.pack_into('<IIIIII', raw, 0, MOD.MAGIC, MOD.FORMAT, hval, 1, 12, 0x484f4d31)
            raw[24:40] = aid
            struct.pack_into('<IIIIII', raw, 40, MOD.HOME_BASE, 4096, 4096,
                             MOD.HOME_BASE + 64, MOD.HOME_BASE + 2048, 0)
            blobs[name] = MOD.seal(raw)
        for app_prof, app_hash in hashes.items():
            for img_prof, blob in blobs.items():
                if app_prof == img_prof:
                    MOD.verify_blob_bytes(spec, blob, aid, img_prof, expected_defines_hash=app_hash)
                else:
                    expect_fail(
                        lambda b=blob, ah=app_hash, ip=img_prof: MOD.verify_blob_bytes(
                            spec, b, aid, ip, expected_defines_hash=ah),
                        'define hash mismatch',
                    )


def test_ingame_size_cap():
    """B2 + Fix 4 regression: home.bbh is Home-only (1 MiB, ingame_loadable=false) and
    ingame.bbp is hard-capped at 256 KiB at build and verify time."""
    spec_home = MOD.discover_manifests(['home'], tree=ROOT)[0]
    assert spec_home.get('ingame_loadable') is False, spec_home
    _, _, h_limit, h_max, _, _ = MOD.spec_layout(spec_home)
    assert h_limit == MOD.HOME_SLOT_LIMIT == 1024 * 1024
    assert h_max == MOD.HOME_SLOT_LIMIT

    spec_real = MOD.discover_manifests(['ingame'], tree=ROOT)[0]
    assert spec_real.get('ingame_loadable') is True, spec_real
    _, _, limit, max_bytes, _, _ = MOD.spec_layout(spec_real)
    assert limit == MOD.INGAME_IMAGE_MAX_BYTES == 256 * 1024
    assert max_bytes <= MOD.INGAME_IMAGE_MAX_BYTES

    bad_manifest = dict(spec_real, max_bytes=MOD.INGAME_IMAGE_MAX_BYTES + MOD.PAGE_BYTES)
    expect_fail(lambda: MOD.spec_layout(bad_manifest), 'exceeds in-game image cap')
    bad_home_flag = dict(spec_real, ingame_loadable=False)
    expect_fail(lambda: MOD.spec_layout(bad_home_flag), 'must set ingame_loadable=true')

    aid = bytes(range(1, 17))
    hval = 0x12345678
    # Exact 256 KiB mem_bytes passes; 260 KiB mem_bytes fails verify_blob_bytes.
    raw = bytearray(4096)
    struct.pack_into('<IIIIII', raw, 0, MOD.MAGIC, MOD.FORMAT, hval, spec_real['abi'], 12, 0x494e4731)
    raw[24:40] = aid
    struct.pack_into('<IIIIII', raw, 40, MOD.INGAME_BASE, 4096, MOD.INGAME_IMAGE_MAX_BYTES,
                     MOD.INGAME_BASE + 64, MOD.INGAME_BASE + 2048, 0)
    MOD.verify_blob_bytes(spec_real, MOD.seal(bytearray(raw)), aid, 'at-cap', expected_defines_hash=hval)

    struct.pack_into('<IIIIII', raw, 40, MOD.INGAME_BASE, 4096, MOD.INGAME_IMAGE_MAX_BYTES + MOD.PAGE_BYTES,
                     MOD.INGAME_BASE + 64, MOD.INGAME_BASE + 2048, 0)
    expect_fail(
        lambda: MOD.verify_blob_bytes(spec_real, MOD.seal(bytearray(raw)), aid, 'over-cap', expected_defines_hash=hval),
        'bad sizes',
    )


def test_import_table_freestanding_no_libc_collision():
    """Required import table compiles cleanly with libc symbol names (strlen, memcpy, etc.)."""
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        src = t / 'imports_table.c'
        obj = t / 'imports_table.o'
        src.write_text(MOD.import_table_source(['strlen', 'memcpy', 'snprintf', 'allowed_fn']))
        subprocess.run(['gcc', '-Os', '-std=gnu11', '-ffreestanding', '-fno-common',
                        '-Wall', '-Werror', '-c', str(src), '-o', str(obj)], check=True)
        assert obj.is_file()


def test_gen_image_sources():
    """B0-1 regression: HOME_IMAGE_SOURCES is generated from images/*/home.json, never hand-kept in Makefile."""
    mk = (ROOT / 'build/3ds/Makefile').read_text()
    assert 'HOME_IMAGE_SOURCES := settings_ui.c' not in mk, 'hardcoded HOME_IMAGE_SOURCES returned to Makefile'
    assert 'include $(CURDIR)/generated/image_sources.mk' in mk
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        img_dir = t / 'images/home'
        app_dir = t / 'app/ui'
        img_dir.mkdir(parents=True)
        app_dir.mkdir(parents=True)
        (img_dir / 'exports.txt').write_text('ui_text_ex\n')
        (img_dir / 'home_entry.c').write_text('')
        (app_dir / 'extra_screen.c').write_text('')
        (app_dir / 'extra_screen.inc').write_text('')
        (img_dir / 'home.json').write_text(json.dumps({
            'name': 'home', 'kind': 'home', 'tag': 1213156657, 'abi': 1,
            'import_bytes': 12, 'base': '0x0d200000', 'max_bytes': 65536,
            'entry': 'entry', 'exports_file': 'exports.txt',
            'sources': ['home_entry.c', '../../app/ui/extra_screen.c'],
            'dependencies': ['../../app/ui/extra_screen.inc'],
        }))
        settings_dir = t / 'app/settings'
        settings_dir.mkdir(parents=True)
        (img_dir / 'ingame_entry.c').write_text('')
        (settings_dir / 'settings_ui.c').write_text('')
        (img_dir / 'ingame.json').write_text(json.dumps({
            'name': 'ingame', 'kind': 'ingame', 'tag': 1229866801, 'abi': 1,
            'import_bytes': 12, 'base': '0x0d300000', 'ingame_loadable': True, 'max_bytes': 65536,
            'entry': 'entry', 'exports_file': 'exports.txt',
            'sources': ['ingame_entry.c', '../../app/settings/settings_ui.c'],
        }))
        out = MOD.generate_image_sources_mk(t / 'gen', tree=t)
        txt = out.read_text()
        assert 'HOME_IMAGE_SOURCES := extra_screen.c home_entry.c' in txt, txt
        assert 'INGAME_IMAGE_SOURCES := ingame_entry.c settings_ui.c' in txt, txt
        assert '$(TOPDIR)/../../app/ui/extra_screen.c' in txt, txt
        assert '$(TOPDIR)/../../app/ui/extra_screen.inc' in txt, txt
        mtime1 = out.stat().st_mtime_ns
        MOD.generate_image_sources_mk(t / 'gen', tree=t)
        assert out.stat().st_mtime_ns == mtime1, 'image_sources.mk must be write-if-changed'


def test_duplicate_global_rejected():
    """B0-1 regression: a global symbol defined in both app and image fails audit unless listed in trampoline_symbols."""
    gcc, ld, objcopy = (Path(str(MOD.ARM) + t) for t in ('gcc', 'ld', 'objcopy'))
    if not gcc.is_file():
        SKIPPED_ARM_TESTS.append('test_duplicate_global_rejected')
        return
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        (t / 'exports.txt').write_text('allowed_fn\n')
        (t / 'm.c').write_text(
            'extern int allowed_fn(void);\n'
            '__attribute__((section(".bb_overlay.header"))) const unsigned hdr[16] = {0};\n'
            'int dup_global_fn(void) { return allowed_fn(); }\n'
            'unsigned entry(void) { return (unsigned)dup_global_fn(); }\n'
        )
        (t / 'm.ld').write_text(MOD.linker_script(MOD.HOME_BASE, 65536, home=True))
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', '-fno-common', str(t / 'm.c'), '-o', str(t / 'm.o')], check=True)
        (t / 'app.c').write_text('int allowed_fn(void){return 1;} int dup_global_fn(void){return 2;}\n')
        subprocess.run([str(gcc), *MOD.ARCH, '-c', '-Os', str(t / 'app.c'), '-o', str(t / 'app.o')], check=True)
        subprocess.run([str(ld), '-e', 'allowed_fn', '-Ttext=0x00100000', str(t / 'app.o'), '-o', str(t / 'app.elf')], check=True)
        (t / 'keep.txt').write_text('allowed_fn\n')
        subprocess.run([str(objcopy), '--extract-symbol', '--strip-all',
                        f'--keep-symbols={t / "keep.txt"}', str(t / 'app.elf'), str(t / 'imports.elf')], check=True)
        app_syms = {'allowed_fn': (0x100000, 'T'), 'dup_global_fn': (0x100008, 'T')}
        subprocess.run([str(gcc), *MOD.ARCH, '-nostdlib', '-Wl,--no-warn-rwx-segments', '-T', str(t / 'm.ld'),
                        f'-Wl,-Map,{t / "m.map"}', '-Wl,--cref',
                        f'-Wl,-R,{t / "imports.elf"}', str(t / 'm.o'), '-o', str(t / 'm.elf')], check=True)
        spec = {'name': 'home', 'kind': 'home', 'base': f'{MOD.HOME_BASE:#x}', 'max_bytes': 65536,
                'entry': 'entry', 'exports_file': 'exports.txt', '_dir': t}
        probs = MOD.audit_image_elf(spec, str(t / 'm.elf'), str(t / 'm.map'), app_syms, obj_paths=[t / 'm.o'])
        assert any('duplicate global symbol dup_global_fn' in p for p in probs), probs
        spec_ok = dict(spec, trampoline_symbols=['dup_global_fn'])
        assert not MOD.audit_image_elf(spec_ok, str(t / 'm.elf'), str(t / 'm.map'), app_syms, obj_paths=[t / 'm.o'])


def test_home_mmd_deps_and_stale_header():
    """B0-2 regression: -MMD depfiles are parsed, merged for Make, and catch stale included headers in check_fresh."""
    import os
    mk = (ROOT / 'build/3ds/Makefile').read_text()
    assert '-include $(TOPDIR)/../modules/home/home.d' in mk
    assert '-include $(TOPDIR)/../modules/ingame/ingame.d' in mk
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        img_dir = t / 'images/home'
        hdr_dir = t / 'include/breadbox'
        out_dir = t / 'build/modules/home'
        gen_dir = t / 'build/3ds/generated'
        romfs_dir = t / 'assets/romfs/modules'
        for d in (img_dir, hdr_dir, out_dir, gen_dir, romfs_dir):
            d.mkdir(parents=True)
        app_elf = t / 'build/3ds/BreadBox.elf'
        app_elf.write_bytes(b'elf')
        (gen_dir / 'home_defines.json').write_text('{"flags":[],"defines_hash":"0x00000001"}\n')
        (img_dir / 'exports.txt').write_text('ui_text_ex\n')
        src = img_dir / 'home_entry.c'
        src.write_text('#include "priv.h"\n')
        priv_h = img_dir / 'priv.h'
        priv_h.write_text('#define PRIV_VER 1\n')
        shared_h = hdr_dir / 'shared.h'
        shared_h.write_text('#define SHARED_VER 1\n')
        manifest = img_dir / 'home.json'
        manifest.write_text(json.dumps({
            'name': 'home', 'kind': 'home', 'tag': 1213156657, 'abi': 1,
            'import_bytes': 12, 'base': '0x0d200000', 'max_bytes': 65536,
            'entry': 'entry', 'exports_file': 'exports.txt',
            'sources': ['home_entry.c'],
        }))
        dest = romfs_dir / 'home.bbh'
        dest.write_bytes(b'blob')
        # Set all inputs older than dest first.
        old = dest.stat().st_mtime - 60.0
        for p in (app_elf, gen_dir / 'home_defines.json', img_dir / 'exports.txt', src, priv_h, shared_h, manifest):
            os.utime(p, (old, old))
        spec = MOD.discover_manifests(['home'], tree=t)[0]
        # Missing .d file must fail check_fresh for home images.
        expect_fail(lambda: MOD.check_fresh(spec, dest, app_elf, t), 'missing compiler depfile')
        # Write a real GCC -MMD style depfile listing shared.h with line continuation.
        dep = out_dir / 'home_entry.o.d'
        dep.write_text(f'{out_dir / "home_entry.o"}: {src} \\\n  {priv_h} \\\n  {shared_h}\n')
        merged = MOD.write_merged_depfile([dep], '$(HOME_IMAGE_BIN)', out_dir / 'home.d', t)
        mtxt = merged.read_text()
        assert '$(HOME_IMAGE_BIN):' in mtxt and '$(TOPDIR)/../../include/breadbox/shared.h' in mtxt, mtxt
        # Make dest newer than tools/build/menu-overlay.py and all inputs -> check_fresh passes.
        future = max(Path(MOD.__file__).stat().st_mtime, dest.stat().st_mtime) + 10.0
        os.utime(dest, (future, future))
        MOD.check_fresh(spec, dest, app_elf, t)
        # Touching shared_h newer than dest -> check_fresh MUST fail as stale!
        newer = future + 5.0
        os.utime(shared_h, (newer, newer))
        expect_fail(lambda: MOD.check_fresh(spec, dest, app_elf, t), 'is stale')


def test_build_rev_in_romfs_not_elf():
    """B0-3 + re-check Fix 5 regression: dev builds write assets/romfs/build-rev.txt (gitignored);
    release builds (BB_DEV_REMOTE=0) never write or package build-rev.txt and remove any stale copy."""
    mk = (ROOT / 'build/3ds/Makefile').read_text()
    assert 'devcontrol.o: CFLAGS += -DBB_SOURCE_REV' not in mk, 'BB_SOURCE_REV still compiled into devcontrol.o'
    assert 'devcontrol.o: .source-rev' not in mk
    assert 'BB_SOURCE_REV_VAL := $(if $(filter 1,$(BB_DEV_REMOTE))' in mk
    assert 'export BUILD_REV_FILE := $(if $(filter 1,$(BB_DEV_REMOTE))' in mk
    gi = (ROOT / '.gitignore').read_text()
    assert 'assets/romfs/build-rev.txt' in gi, 'assets/romfs/build-rev.txt must be gitignored'
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        out = MOD.write_build_rev(t, 'abc123456789-dirty')
        assert out == t / 'assets/romfs/build-rev.txt'
        assert out.read_text() == 'abc123456789-dirty\n'
        assert MOD.read_build_rev(t) == 'abc123456789-dirty'
        mtime1 = out.stat().st_mtime_ns
        MOD.write_build_rev(t, 'abc123456789-dirty')
        assert out.stat().st_mtime_ns == mtime1, 'build-rev.txt must be write-if-changed'
        # Dev build accepts present build-rev.txt; release build rejects it.
        assert MOD.check_release_build_rev(t, ['-DBB_DEV_REMOTE=1']) == out
        expect_fail(lambda: MOD.check_release_build_rev(t, ['-DBB_DEV_REMOTE=0']), 'release build must not ship')
        # Empty rev (RELEASE=1) deletes any stale build-rev.txt and passes release check.
        assert MOD.write_build_rev(t, '') is None
        assert not out.exists(), 'stale build-rev.txt must be deleted on RELEASE=1'
        assert MOD.read_build_rev(t) is None
        assert MOD.check_release_build_rev(t, ['-DBB_DEV_REMOTE=0']) is None
        expect_fail(lambda: MOD.check_release_build_rev(t, ['-DBB_DEV_REMOTE=1']), 'dev build missing')


def test_auto_identity_wired_in_makefile():
    """B0-4 + re-check Fix 1 regression: build/3ds/Makefile enforces IMAGE_ONLY=1 no-relink + prior-digest check,
    reports relink changes before updating app-elf-digest.json, and cleans the digest on make clean."""
    mk = (ROOT / 'build/3ds/Makefile').read_text()
    root_mk = (ROOT / 'Makefile').read_text()
    assert 'image-only:' in root_mk and 'image-only:' in mk
    assert 'ifeq ($(IMAGE_ONLY),1)' in mk
    assert 'FAIL image-only:' in mk
    assert '--report-relink $(APP_DIGEST) $@' in mk
    assert '--write-digest $@ $(APP_DIGEST)' in mk
    assert '--check-digest $(APP_DIGEST) $(OUTPUT).elf' in mk
    assert 'generated/app-elf-digest.json' in mk.split('clean:', 1)[1].split('\n\n', 1)[0]


def main():
    test_odd_rodata_image_keeps_declared_size()
    test_import_table_freestanding_no_libc_collision()
    test_gen_image_sources()
    test_duplicate_global_rejected()
    test_home_mmd_deps_and_stale_header()
    test_build_rev_in_romfs_not_elf()
    test_auto_identity_wired_in_makefile()
    test_home_allowlist_audit()
    test_home_define_parity_seven_profiles()
    test_ingame_size_cap()
    test_manifests_and_sealing()
    test_va_disjoint_gate()
    test_crash_symbolization()
    test_build_outputs_gitignored()
    test_resident_parts_fragments()
    test_trampoline_stamp_rebuilds_on_add_and_remove()
    test_verify_includes_generated_clean_audit()
    test_no_tracked_in_late_bss_guard()
    test_resident_toss_link_guard()
    if SKIPPED_ARM_TESTS:
        print(f'SKIPPED ({len(SKIPPED_ARM_TESTS)} ARM toolchain tests require devkitARM): {", ".join(SKIPPED_ARM_TESTS)}')
        sys.exit(77)
    print('menu-overlay and resident-module build/VA/symbolize/gitignore checks PASS')


if __name__ == '__main__':
    main()
