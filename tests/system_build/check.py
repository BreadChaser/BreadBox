#!/usr/bin/env python3
"""Fail-closed linker generation and section isolation contract."""
import importlib.util
import json
import tempfile
import runpy
from pathlib import Path
root = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('linker', root/'tools/build/system-linker.py')
m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
s = (root/'build/3ds/core-first.ld').read_text()
libs = (root/'build/3ds/breadbox-library-text.ld').read_text()
out = m.generate(s, libs)
for kind in ('text','rodata','data'):
    assert f'*(.sys.*.{kind} .sys.*.{kind}.*)' in out
for anchor in ('video.o(.text .text.*)', '__psx3d_frontend_text_end = .;', '*(.roda)', '*(.gnu.linkonce.d*)','__bss_end__ = .;', '/* System frame blocks are inserted here by system-linker.py. */'):
    for changed in (s.replace(anchor, ''), s + '\n' + anchor):
        try: m.generate(changed, libs)
        except ValueError: pass
        else: raise AssertionError(f'template drift accepted: {anchor}')
# the system cores' constants start at their measured page offset, right before their rule
assert '. = . + ((0x9b0 - .) & 0xfff);\n\t\t*(.sys.*.rodata .sys.*.rodata.*)' in out
assert '\n .gba.text ' not in out
assert '.sys.exec.gba ndrc_bss (INFO)' in out
assert 'unregistered system BSS overlay' in out
assert '. = __bb_image_end;' in out
assert '__bb_gba_jit_bytes + 0x2000 <= __bb_exec_size' in out
assert 'SIZEOF(.sys.exec.ps1) + 0 + 0x2000' in out  # PS1 has no core.mk: no borrowed JIT
assert out.count('jit-size.ld') == 1
lone = m.generate(s, libs, ('ps1', 'nes'), ())  # a blob system without a JIT
assert 'jit-size.ld' not in lone and '.sys.exec.nes ndrc_bss (INFO)' in lone
print('system linker section placement + missing/duplicate anchors: PASS')

assert '__bb_gb_data_start' not in out and 'sysdata' not in out  # only opted-in cores get a data bracket
reset = m.generate(s, libs, ('gba', 'gb', 'ps1'), ('gba', 'gb'), ('gb',))
assert reset.count('__bb_gb_data_start = .;') == 1 and '__bb_gba_data_start' not in reset
assert reset.index('*(.sys.*.data .sys.*.data.*)') < reset.index('*(.sysdata.gb .sysdata.gb.*)') < reset.index('__bb_gb_data_end')
print('opted-in cores get a bracketed, reset data section; others keep their layout: PASS')

gba_hot = out[out.index('.bb_hot_gba.text'):out.index('.bb_gba_cold.text')]
gba_frame_rule, = [line.strip() for line in out.splitlines()
                   if line.strip().startswith('INCLUDE ') and line.strip().endswith('/gba/frame-text.ld')]
assert gba_hot.count(gba_frame_rule) == 1
assert 'sys_gba.o(.sys.gba.text .sys.gba.text.*)' in gba_hot
assert not any(rule in lone for rule in (gba_frame_rule, '.bb_hot_gba.text', '.bb_gba_cold.text'))
ps1_hot = out[out.index('.bb_hot_ps1.text'):out.index('.bb_hot_gba.text')]
atlas = ('*(.pica_atlas_victim.text)', '__bb_hot_ps1_atlas_scan_start = ABSOLUTE(.);',
         '*(.bb_hot.text.ps1_atlas_scan)', '__bb_hot_ps1_atlas_scan_end = ABSOLUTE(.);')
assert all(out.count(rule) == 1 and ps1_hot.count(rule) == 1 for rule in atlas)
assert [ps1_hot.index(rule) for rule in atlas] == sorted(ps1_hot.index(rule) for rule in atlas)
print('system-owned frame pins follow selected systems: PASS')

cold_order = (
    'ui.o(.psx3d_cold.text .psx3d_cold.text.*)',
    '. = . + ((0xf4c - .) & 0xfff);',
    'gba.o(.psx3d_cold.text .psx3d_cold.text.*)',
    '*(EXCLUDE_FILE (*gamecfg.o *app_version.o *whatsnew_seen.o *pcsx_rearmed_libretro_ctr.a:* *gba_core_blob.o) .psx3d_cold.text EXCLUDE_FILE (*pcsx_rearmed_libretro_ctr.a:* *gba_core_blob.o) .psx3d_cold.text.*)',
    '*pcsx_rearmed_libretro_ctr.a:(.psx3d_cold.text .psx3d_cold.text.*)',
    '*gba_core_blob.o(.psx3d_cold.text .psx3d_cold.text.*)',
    '*app_version.o(.psx3d_cold.text .psx3d_cold.text.*)',
    '*whatsnew_seen.o(.psx3d_cold.text .psx3d_cold.text.*)',
    'gamecfg.o(.psx3d_cold.text .psx3d_cold.text.*)',
)
positions = [out.index(part) for part in cold_order]
assert positions == sorted(positions)
assert all(out.count(part) == 1 for part in cold_order)
assert cold_order[0] not in lone
print('GBA save dialogs and settings keep their cold section order: PASS')

# Fixed layout windows: each growing block of the shipping profile ends at its recorded address.
pins = json.loads((root/'tools/layout/data-pins.json').read_text())
windows = pins['windows']
system_data_start = int(pins['symbols']['gpsp_open_gba_bios_rom'], 16)
fixed = m.fix_windows(out, windows, system_data_start=system_data_start)
assert 'fixed layout window sysdata' in fixed
assert f'. = ABSOLUTE({system_data_start:#x});\n\t\t*(.sys.*.data .sys.*.data.*)' in fixed
for name, end in windows.items():
    assert fixed.count(f'__bb_window_{name}_used = ABSOLUTE(.)') == 1, name
    assert f'"fixed layout window {name} (' in fixed and f'ends at {end}' in fixed, name
for name in ('frontend', 'render', 'cold', 'sysconst'):  # page-offset pins became the same absolute address
    assert f'. = ABSOLUTE({windows[name]});' in fixed, name
assert f'. = MAX(ABSOLUTE(.), ABSOLUTE({windows["text"]}));\n' in fixed
# The frontend's cold code ends where the cores' cold code is pinned (a shrink or growth before it never moves it).
assert f'\t\t. = ABSOLUTE({windows["cold"]});\n\t\t*pcsx_rearmed_libretro_ctr.a:(.psx3d_cold.text .psx3d_cold.text.*)\n\t\t*gba_core_blob.o(' in fixed
assert fixed.index('KEEP( *(.fini) )') < fixed.index('__bb_window_text_used') < fixed.index('RODATA section')
assert fixed.index('__exidx_end = .;') < fixed.index('.rodata.window_end') < fixed.index('=========== DATA section')
assert fixed.index('__bss_start__ = .;') < fixed.index('.data.window_end') < fixed.index('\t.bss ALIGN(0x1000) (NOLOAD)')
# The zeroed-state pad sits before the TLS block, so __tls_start/__tls_end stay at the window end when the
# frontend's zeroed state shrinks (an accepted record names __tls_end at track_handle_of's address).
assert (fixed.index('*(COMMON)') < fixed.index('*(.bb_menu_bss)')
        < fixed.index('__bb_window_bss_used = ABSOLUTE(.) + __bb_window_tls_span;')
        < fixed.index(f'. = MAX(ABSOLUTE(.), ABSOLUTE({windows["bss"]}) - __bb_window_tls_span);')
        < fixed.index('__tls_start = .;') < fixed.index('__tls_end = .;')
        < fixed.index(f'ASSERT(ABSOLUTE(__tls_end) == {windows["bss"]} ||') < fixed.index('.pica_rtt_bss'))
for broken in ({**windows, 'frontend': '0x446ea0'}, {k: v for k, v in windows.items() if k != 'cold'}):
    try: m.fix_windows(out, broken)
    except ValueError: pass
    else: raise AssertionError(f'wrong fixed windows accepted: {broken}')
try: m.fix_windows(out.replace('*pcsx_rearmed_libretro_ctr.a:(.psx3d_cold.text .psx3d_cold.text.*)', ''), windows)
except ValueError: pass
else: raise AssertionError('fixed window anchor drift accepted')
print('fixed layout windows at their recorded addresses; wrong offsets, missing windows and drift refused: PASS')

menu = runpy.run_path(str(root/'tools/build/menu-layout.py'))
# A larger late adapter must leave earlier callees where pinned branches found them.
normal = menu['Input']('model.o', '.bb_menu.text.0', 'text', 12, 4)
late = menu['Input']('panel.o', '.bb_menu.text.tail.0', 'text', 20, 4)
assert menu['pack']([late, normal], [menu['Slot']('text', 0, 32)])[0] == [normal, late]

# The fixed windows keep every alignment slot the packer had: a window that was a page-offset pin is still a
# slot at the same place, and a segment end is none. The probe opens the windows so that it links when one is full.
before, after = menu['padding_slots'](out), menu['padding_slots'](fixed)
kinds = lambda slots: {kind: [k for k, *_ in slots].count(kind) for kind in ('text', 'rodata', 'data')}
# The cold window adds one text slot. The fixed clip block splits its former
# gap into the space before and after the block.
assert ('\t\t. = ABSOLUTE(0x2a7ecc);\n\t\t*(.pica_clip.text)\n'
        '\t\t. = ABSOLUTE(0x2a8318);\n\t\tgpustereo.o(') in fixed
counts = kinds(before)
assert kinds(after) == {**counts, 'text': counts['text'] + 2, 'data': counts['data'] + 1} and len(after) > 100
listed = menu['windows'](fixed)
assert [(name, kind) for name, _, kind, _ in listed] == [
    ('frontend', 'text'), ('render', 'text'), ('cold', 'text'), ('text', 'text'), ('sysconst', 'rodata'),
    ('rodata', 'rodata'), ('sysdata', 'data'), ('data', 'data'), ('bss', 'bss')]
assert {name: limit + (4 if name in ('rodata', 'data') else 0) for name, limit, *_ in listed} == {
    **{name: int(end, 16) for name, end in windows.items()}, 'sysdata': system_data_start}
probe = menu['open_windows'](menu['probe_script'](fixed, after))
# The probe keeps marked code allocated (outside every segment), so what it calls stays in the probe link as in the
# final one; an INFO section let --gc-sections drop it and the final link outgrew the measured windows.
assert '.bb_menu_probe ALIGN(0x1000) (NOLOAD) : { *(.bb_menu.*) } :NONE' in probe and '(INFO) : { *(.bb_menu' not in probe
assert f'. = ABSOLUTE({windows["frontend"]});' in fixed
assert 'fixed layout window' not in probe and f'. = ABSOLUTE({windows["frontend"]});' not in probe
assert f'. = MAX(ABSOLUTE(.), ABSOLUTE({windows["frontend"]}));\n\t\t__bb_menu_limit_' in probe
assert menu['open_windows'](fixed).count('. = MAX(ABSOLUTE(.), ABSOLUTE(') == len(windows) + 1
print('fixed windows keep the packer slots; the probe links past a full window PASS')

# A BB_MENU_OBJECT file: code, constants (strings without SHF_MERGE) and initialized data become menu inputs,
# zeroed variables the late zeroed block; menu inputs, debug and other sections stay as they are.
renames = menu['menu_renames'](['.text', '.text.draw', '.psx3d_cold.text', '.psx3d_cold.text.dialog', '.rodata.str1.4', '.rodata', '.data.count', '.bss.state',
                                '.bss', '.bb_menu.text.3', '.bb_late.bss', '.debug_info', '.ARM.exidx.text.draw',
                                '.bb_menu_object', '.init_array'])
assert renames == [
    '--rename-section=.text=.bb_menu.text.text,alloc,load,readonly,code,contents',
    '--rename-section=.text.draw=.bb_menu.text.draw,alloc,load,readonly,code,contents',
    '--rename-section=.psx3d_cold.text=.bb_menu.text.cold.psx3d_cold.text,alloc,load,readonly,code,contents',
    '--rename-section=.psx3d_cold.text.dialog=.bb_menu.text.cold.dialog,alloc,load,readonly,code,contents',
    '--rename-section=.rodata.str1.4=.bb_menu.rodata.str1.4,alloc,load,readonly,data,contents',
    '--rename-section=.rodata=.bb_menu.rodata.rodata,alloc,load,readonly,data,contents',
    '--rename-section=.data.count=.bb_menu.data.count,alloc,load,data,contents',
    '--rename-section=.bss.state=.bb_late.bss', '--rename-section=.bss=.bb_late.bss'], renames
assert menu['INPUT'].fullmatch('.bb_menu.rodata.str1.4') and menu['INPUT'].fullmatch('.bb_menu.text.12')
assert not menu['INPUT'].fullmatch('.bb_menu_object')
assert menu['menu_renames'](['.rodata.str1.4', '.rodata.table', '.bb_menu_object_text_const']) == [
    '--rename-section=.rodata.str1.4=.bb_menu.text.rodata.str1.4,alloc,load,readonly,data,contents',
    '--rename-section=.rodata.table=.bb_menu.text.rodata.table,alloc,load,readonly,data,contents']
print('menu objects: sections renamed into menu inputs and late zeroed state, strings unmerged: PASS')

# The overflow report reads the probe map: one-line and two-line input entries, archive members by file name.
with tempfile.TemporaryDirectory() as scratch:
    sample = Path(scratch) / 'probe.map'
    sample.write_text(' .text.draw     0x00446000      0x120 ui_draw.o\n'
                      ' .text.a_very_long_section_name_that_wraps\n'
                      '                0x00446120       0x40 /x/libc.a(lib_a-memcpy.o)\n'
                      ' .text.gone     0x00000000       0x10 dropped.o\n')
    assert list(menu['map_inputs'](sample)) == [
        (0x446000, 0x120, '.text.draw', 'ui_draw.o'),
        (0x446120, 0x40, '.text.a_very_long_section_name_that_wraps', 'libc.a')]
print('overflow report map reading: PASS')
rw_start, _, rw_mapped = (int(value, 16) for value in pins['load']['RW'])
image_end = rw_start + rw_mapped
late = m.fix_windows(out, windows, image_end)
assert late.count(f'ASSERT(__bss_end__ <= {image_end:#x} || __bb_window_bss_used > {windows["bss"]}, "late zeroed state') == 1 and '__bss_end__ = .;\n\tASSERT(' in late
assert (late.index('.bb_late_bss ALIGN') < late.index('__bb_late_bss_used = ABSOLUTE(.);')
        < late.index('.bb_bss_padding (NOLOAD)') < late.index('__bss_end__ = .;'))
print('late zeroed state checked against the pinned end of the image: PASS')


# Hot code: the GTE routines' slot, a catch-all that refuses unplaced hot sections, and the hot-pin check itself.
# (The GTE slot itself is proven by the build: check-data-pins.py pins every routine in it.)
assert 'ASSERT(SIZEOF(.bb_hot_unplaced) == 0' in out and '*(.bb_hot.*)' in out
assert '. = MAX(., __psx3d_core_rodata_start + 0x9d0);\n\t\t__bb_hot_gte_table_start' in out
assert menu['PADDING'].search('\t\t. = MAX(., __psx3d_core_rodata_start + 0x9d0);')   # the table's slot stays packable
pins_spec = importlib.util.spec_from_file_location('pins', root/'tools/layout/check-data-pins.py')
import sys
sys.path.insert(0, str(root/'tools/layout'))
pins_mod = importlib.util.module_from_spec(pins_spec); pins_spec.loader.exec_module(pins_mod)
hot = {'gte': {'start': '0x100', 'end': '0x140', 'definitions': {'a': ['0x100', '0x20'], 'b': ['0x120', '0x20']}}}
image = {'linker': {'__bb_hot_gte_start': 0x100, '__bb_hot_gte_end': 0x140}}
assert not list(pins_mod.check_hot(image, hot, [(0x100, 0x20, 'a'), (0x120, 0x20, 'b'), (0x200, 4, 'cold')]))
assert 'not pinned' in next(pins_mod.check_hot(image, hot, [(0x100, 0x20, 'a'), (0x120, 0x10, 'b'), (0x130, 0x10, 'new')]))
assert 'moved' in next(pins_mod.check_hot({'linker': {'__bb_hot_gte_start': 0x104, '__bb_hot_gte_end': 0x144}}, hot, []))
assert 'moved' in next(pins_mod.check_hot({'linker': {}}, hot, []))
print('hot code: pinned GTE slot, unplaced hot sections refused, hot blocks checked definition by definition: PASS')

# The test-hook step: skipped with one line without BB_TEST_HOOKS; a named directory must hold patches.
import os, subprocess as _sp, tempfile as _tf
_env = {k: v for k, v in os.environ.items() if k != 'BB_TEST_HOOKS'}
_r = _sp.run(['bash', str(root/'tools/build/hooks-link.sh')], env=_env, capture_output=True, text=True)
assert _r.returncode == 0 and _r.stdout.count('\n') == 1 and _r.stdout.startswith('hooks-link: skipped'), _r
with _tf.TemporaryDirectory() as _d:
    for _dir in (_d, _d + '/missing'):
        _r = _sp.run(['bash', str(root/'tools/build/hooks-link.sh')], env=dict(_env, BB_TEST_HOOKS=_dir),
                     capture_output=True, text=True)
        assert _r.returncode == 2 and 'hooks-link:' in _r.stderr, _r
print('test-hook link: skipped with one line without patches, refused for an empty or missing directory: PASS')

# Neither private fixture flags nor RELEASE may change the measured GBA selection.
features = 'SMC GOLF SPARSE IRQ SERIAL ROM_SYNC MIXER MODE4 IMMEDIATES RAM_GROW STABLE_JIT RETAIN'
expected = ['-DBB_GBA_TRIAL_' + key + '=1' for key in features.split()]
for profile in ('RELEASE=1', 'EXTRA_DEFS=-DBB_UI_FIXTURES', 'RELEASE=0'):
    flags = _sp.check_output(
        ['make', '--no-print-directory', '-s', '-f', '-', profile], cwd=root, text=True,
        input='include systems/gba/speed.mk\nall:\n\t@echo $(gba_speed_flags)\n')
    assert flags.split() == expected

assert ps1_hot.index('cards.o(.text.card_saves .text.card_pin_if_emptied)') < ps1_hot.index(atlas[0])
# Link both fixture sizes through the actual generated frame include. In either
# case the cache publisher must start at the measured offset after the SMC code.
frame = os.path.abspath(root/'build/3ds/build-breadbox'/gba_frame_rule.split(maxsplit=1)[1])
with tempfile.TemporaryDirectory() as work:
    here = Path(work)
    script = here/'frame.ld'
    script.write_text(f'SECTIONS {{ .frame 0x100000 : {{\n INCLUDE {frame}\n }} }}')
    def assemble(name, body=''):
        _sp.run(['as', '-o', name + '.o'], input=body + '\n', cwd=here, text=True, check=True)
    for name in ('gba', 'sys_gba', 'gba_phase', 'index_gpu', 'retro_host', 'retro_bindings_gba',
                 'gba_picture', 'gba_color', 'gba_touch', 'gba_frame_upload'):
        assemble(name)
    assemble('gba_core_blob', '.section .gba_sync_trial.text,"ax"\npublish: .byte 0')
    for size in (4, 24):
        assemble('gba_smc', f'.section .gba_smc_trial.text,"ax"\nsmc: .space {size}')
        _sp.run(['ld', '-T', script, 'gba_core_blob.o', '-o', 'test'], cwd=here, check=True)
        symbols = _sp.check_output(['nm', 'test'], cwd=here, text=True)
        addresses = {name: int(addr, 16) for addr, _, name in map(str.split, symbols.splitlines())}
        assert addresses['smc'] + size <= addresses['publish']
        assert addresses['publish'] % 4096 == 0xbf0
