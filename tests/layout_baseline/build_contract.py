#!/usr/bin/env python3
"""The real build driver must retain caller job tokens and remove owned system products."""
import os
import re
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tools/build'))
from jobs import make_parallelism

assert make_parallelism({'BB_BUILD_JOBS': '2'}) == (['-j2'], ())
assert make_parallelism({'MAKELEVEL': '1', 'MAKEFLAGS': ''}) == ([], ())
assert make_parallelism({'MAKEFLAGS': '--jobserver-auth=fifo:/tmp/test'}) == ([], ())
for invalid in ('0', '-1', 'all', '2;false'):
    try:
        make_parallelism({'BB_BUILD_JOBS': invalid})
        raise AssertionError('invalid jobs accepted')
    except ValueError:
        pass
# Actual recursive make invocation through the Python production driver helper.
# GNU make rejects unavailable descriptors; preserving a flag alone is insufficient.
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    child = td / 'child.mk'
    child.write_text('all:\n\t@echo "$(MAKEFLAGS)"\n')
    runner = td / 'run.py'
    runner.write_text('import os,sys,subprocess\nsys.path.insert(0,sys.argv[1])\n'
                      'from jobs import make_parallelism\n'
                      'args,fds=make_parallelism(os.environ)\n'
                      'assert not args\n'
                      'subprocess.run(["make","-f",sys.argv[2],*args],pass_fds=fds,check=True)\n')
    parent = td / 'parent.mk'
    parent.write_text(f'all:\n\t+{sys.executable} {runner} {ROOT / "tools/build"} {child}\n')
    result = subprocess.run(['make', '-j2', '-f', str(parent)], capture_output=True, text=True)
    assert result.returncode == 0, result.stdout + result.stderr
    assert '-j2' in result.stdout and 'jobserver' in result.stdout, result.stdout
    assert 'jobserver unavailable' not in result.stderr and 'resetting jobserver' not in result.stderr, result.stderr
    assert "'-j4'" not in (ROOT / 'tools/build/core-blob.py').read_text()
# Dry run the real clean target; execution/identity is separately checked after a
# complete target build, so a host test cannot delete another test's build inputs.
result = subprocess.run(['make', '-n', 'clean'], cwd=ROOT, capture_output=True, text=True)
assert result.returncode == 0, result.stdout + result.stderr
assert 'rm -rf build/systems' in result.stdout, result.stdout
ci = (ROOT / 'tools/build/ci.sh').read_text()
assert '$(nproc)' not in ci and 'BB_BUILD_JOBS' in ci
assert 'HOST_TEST_JOBS=${HOST_TEST_JOBS:-}' in ci
host = (ROOT / 'tools/build/host-tests.sh').read_text()
assert 'jobs=${HOST_TEST_JOBS:-$default_jobs}' in host
assert 'HOST_TEST_ALLOW_SKIPS' not in host
assert 'run baseline-gate' not in host and 'run build-contract' in host
assert 'tests/layout_baseline/check.py' in ci
assert 'bash tests/forwarder/template-repro.sh' in ci
# The growth fixture copies include/, which holds the title-version contract Share uses.
layout = (ROOT / 'tools/layout/check.sh').read_text()
with tempfile.TemporaryDirectory() as td:
    fixture = Path(td)
    subprocess.run(['bash', 'tools/layout/check.sh', '--copy-inputs', str(fixture)],
                   cwd=ROOT, check=True)
    # Follow repo-local paths referenced by the participating Makefiles, including
    # paths assigned to variables before their use in a prerequisite list.
    for makefile in ('Makefile', 'build/3ds/Makefile', 'apps/forwarder/Makefile'):
        text = (ROOT / makefile).read_text()
        text = text.replace('$(ART)/', 'apps/breadbox/')
        text = '\n'.join(line.split('#', 1)[0] for line in text.splitlines())
        paths = re.findall(r'\b(?:tools|apps|tests/forwarder)/[\w./-]+', text)
        for path in set(paths):
            if (ROOT / path).is_file():
                assert (fixture / path).is_file(), f'{makefile}: layout fixture omitted {path}'
    for path in ('apps/forwarder/main.c', 'apps/forwarder/app.rsf',
                 'app/services/bb_forwarder_arg.c', 'include/breadbox/bb_forwarder_arg.h',
                 'apps/breadbox/icon.png', 'apps/breadbox/banner.png', 'apps/breadbox/banner.wav',
                 'tools/build/forwarder-template.py', 'tests/forwarder/stub_acl.py'):
        assert (fixture / path).is_file(), f'layout fixture omitted {path}'
assert (ROOT / 'include/breadbox/title_version.h').is_file()
assert '#include "title_version.h"' in (ROOT / 'app/services/share.c').read_text()
print('caller jobserver/standalone limits and complete clean contract PASS')

# Exercise the application makefile without the SDK. Each synthetic object
# target prints the effective optimization, after its target-specific flags.
with tempfile.TemporaryDirectory() as td:
    sdk = Path(td)
    (sdk / '3ds_rules').touch()
    build = sdk / 'build-breadbox'
    build.mkdir()
    app = ROOT / 'build/3ds'
    menu = ['bb_cheatdb.o', 'bb_cheats.o', 'boxart.o', 'browser.o', 'doodle.o', 'gba_save_scan.o', 'ui_questions.o', 'bb_feature_ui.o', 'bb_profile.o', 'breadbox_import.o', 'cheat_undo.o',
            'cheats.o', 'config.o', 'covers.o', 'covers_disk.o', 'covers_worker_bridge.o', 'covers_jobs.o', 'covers_fill.o', 'covers_match.o', 'covers_png.o',
            'covers_spine.o', 'devupdate.o', 'gba_cheat_code.o', 'gba_cheats.o', 'gba_library.o', 'gba_saveid.o',
            'gba_settings.o', 'gba_state_bios.o', 'history.o', 'playlog.o', 'postcard_files.o', 'ps1_library_import.o',
            'ps1_settings_ui.o', 'safefile.o', 'savestates.o', 'settings_home_stub.o', 'bb_home_image.o', 'shelf_frame.o', 'shelf_scene.o', 'shelf_scene_spines.o', 'shelf_scene_title.o',
            'spine_caps.o', 'spine_finish.o', 'spine_kept.o', 'spine_logo.o', 'spine_paper.o', 'statefile.o',
            'update_model.o', 'bb_index.o', 'bb_platform_saves.o', 'breadbox_credits.o', 'gba_legacy.o', 'library.o',
            'share.o', 'bb_save.o', 'bb_storage.o', 'home_continue_worker.o', 'bb_continue_read.o', 'gba_folder_proof.o',
            'bb_final.o', 'dspdump.o', 'gba_boxart.o', 'gba_cart_launch.o',
            'gba_launch_progress.o', 'sys_gba_scan.o', 'bb_disc.o', 'bb_dns.o', 'bb_launch_wait.o',
            'bb_menu_release.o', 'bb_settings_exit.o', 'benchstate.o', 'config_recovery.o', 'config_scope.o', 'config_customize.o',
            'covers_pack.o', 'devswitch.o', 'folder_peek.o', 'gb_blob.o', 'gb_cart.o',
            'saveid.o', 'sd_bench.o', 'update_phase.o', 'whatsnew_asset.o',
            'bb_fixed_loader.o', 'bb_menu_overlay.o', 'menu_overlay_image.o', 'menu_overlay_run.o',
            'nes_blob.o', 'nes_progress.o', 'nes_cart.o',
            'shelf.o', 'shelf_colors.o', 'bb_pause.o', 'page_turn.o', 'notice_bar.o', 'ui_card.o', 'shelf_card.o',
            'retro_bindings_nes.o', 'retro_bindings_gb.o', 'gba_settings_model.o', 'controls_diagram_port.o',
            'theme_pack.o', 'theme_assets.o', 'r15_chrome.o', 'r15_screens.o', 'bb_slot_ui.o',
            'question_press.o', 'doodle_model.o', 'bb_text.o', 'app_version.o', 'first_run.o', 'whatsnew_ui.o',
            'whatsnew_seen.o', 'ui_prose.o', 'look_theme.o', 'library_touch.o', 'library_letters.o',
            'home_empty.o', 'home_model.o', 'home_presentation.o', 'pause_panel.o', 'place_cards.o', 'ui_mark.o',
            'bb_card_postcards.o', 'postcard_fill.o', 'covers_fetch.o', 'bb_forwarder_arg.o', 'cover_wait.o', 'home_helpers.o']
    fixtures = ['devcontrol.o', 'devnet.o', 'fixture_lifecycle.o', 'input_fixture.o', 'ui_fixture.o',
                'ui_trace.o', 'ui_trace_views.o', 'list_look.o', 'ui_fixture_question.o', 'home.o']
    # Both layouts ship Continue and Backups and need the cold helpers compact for fixture links.
    shared_cold = ['bb_session.o', 'bb_slot_look.o', 'bb_progress_owner.o', 'bb_gen_io.o',
                   'bb_move_tx.o', 'bb_later.o', 'older_points.o', 'breadbox_import_ui.o', 'welcome.o', 'forwarder_wait.o', 'menu_look.o', 'ps1_disc_groups.o',
               'bb_launch_budget.o', 'bb_memory_mode.o', 'bb_slot_overlay.o', 'breadbox_formats.o',
               'breadbox_handoff.o', 'breadbox_picture.o', 'covers_wait.o', 'gb_boxart.o', 'gba_cart.o',
               'ps1_folder_calls.o', 'ps1_slot_ports.o',
               'bb_after_game.o', 'room_board.o']
    targets = menu + fixtures + shared_cold + ['qrcode.o', 'ui.o', 'video.o', 'input.o', 'emu.o', 'gba.o', 'gb_retro.o', 'retro_ctr.o',
                                 'page_curl_draw.o', 'play_panel.o', 'battery_pin.o', 'room_scene.o',
                                 'cards.o', 'icons.o', 'options.o', 'update.o', 'gba_settings_ui.o',
                                 'postcards.o', 'save_writer.o', 'sys_ps1_scan.o', 'sys_nes.o']
    probes = ' '.join(targets)
    recipe = f'.PHONY: {probes}\n{probes}:\n\t@echo $@ $(lastword $(filter -O%,$(CFLAGS))) $(if $(filter -DBB_NEW_GAME_FOLDERS=1,$(CFLAGS)),1,0)\n'
    for defines, fixture_build, switch in (
            ('', False, None), ('-DBB_UI_FIXTURES', True, None), ('-DBB_UI_FIXTURES=1', True, None),
            ('-DBB_UI_FIXTURES_OTHER', False, None), ('', False, 1),
            ('', False, 0), ('-DBB_UI_FIXTURES', True, 0)):
        folder_build = switch != 0
        options = [] if switch is None else [f'BB_NEW_GAME_FOLDERS={switch}']
        output = subprocess.check_output(
            ['make', '-s', '-f', str(app / 'Makefile'), '-f', '-', f'TOPDIR={app}', f'DEVKITARM={sdk}',
             f'EXTRA_DEFS={defines}', *options, *targets], input=recipe, cwd=build, text=True)
        actual = {}
        for line in output.splitlines():
            target, optimization, enabled = line.split()
            assert enabled == str(int(folder_build)), (defines, switch, line)
            actual[target] = optimization
        compact_targets = menu + shared_cold + (fixtures if fixture_build else [])
        if folder_build:
            compact_targets += ['devcontrol.o', 'devnet.o', 'sys_nes.o']
        expected = {target: '-Oz' if target in compact_targets else '-O2' for target in targets}
        assert actual == expected, (defines, actual, expected)
print('menu and fixture size optimization leave frame object flags intact PASS')
# bb_save.o is built for size, but a game calls bb_save_runnable and bb_save_failed every frame: both keep -O2.
save = (ROOT / 'app/ui/bb_save.c').read_text()
assert re.search(r'^#define BB_SAVE_FRAME __attribute__\(\(optimize\("O2"\)\)\)$', save, re.M), 'BB_SAVE_FRAME must be optimize("O2")'
for name in ('bb_save_runnable', 'bb_save_failed'):
    definitions = re.findall(r'^(.*)\bbool ' + name + r'\(void\)\s*\{', save, re.M)
    assert definitions == ['BB_SAVE_FRAME '], (name, definitions)
print('the two per-frame save calls keep -O2 in the size-built save service PASS')

# Size-optimized objects must preserve the per-frame dispatchers and bulk checks.
fast = {
    'app/ui/bb_session.c': 'bb_session_tick bb_session_active bb_session_system bb_session_title',
    'app/services/bb_slot_look.c': 'bb_save_slots_row bb_save_slots_epoch',
    'app/ui/bb_later.c': 'bb_later_idle bb_later_state bb_later_epoch bb_later_done bb_later_continue_idle bb_later_settings_idle bb_later_try_task bb_save_writers_busy bb_save_background_idle later_idle_of',
    'app/ui/older_points.c': 'history_stream raw_file_crc erased history_protect_erase',
}
assert '#define BB_FRAME_SPEED __attribute__((optimize("O2")))' in (ROOT / 'include/breadbox/cold_code.h').read_text()
for file, names in fast.items():
    source = (ROOT / file).read_text()
    for name in names.split():
        assert re.search(r'^(?:static )?BB_FRAME_SPEED [^;{]*?\b' + name + r'\(', source, re.M), name

# Only the Room asset constructors (the one-time load and the style switch's loader) can opt out of the frame object's -O2.
room = (ROOT / 'app/ui/room_scene.c').read_text()
assert re.findall(r'optimize\("Oz"\)\)\) bool (\w+)\(', room) == ['style_load', 'styles_make', 'sprites_make', 'load', 'style_switch']

# Tightest-fit placement respects both the segment kind and input alignment.
menu_layout = runpy.run_path(str(ROOT / 'tools/build/menu-layout.py'))
rename = menu_layout['menu_renames']
sections = ['.bb_menu_object', '.rodata.str1.4', '.rodata.string_table']
default, table = rename(sections)
moved, same_table = rename(sections + ['.bb_menu_text_strings'])
assert '.bb_menu.rodata.str1.4,' in default
assert '.bb_menu.text.str1.4,' in moved and 'readonly,data,contents' in moved
assert table == same_table and '.bb_menu.rodata.string_table,' in table
all_const = ['.bb_menu_object_text_const', *sections[1:]]
moved_strings, moved_table = rename(all_const)
assert '.bb_menu.text.rodata.str1.4,' in moved_strings
assert '.bb_menu.text.rodata.string_table,' in moved_table
assert rename(all_const + ['.bb_menu_text_strings']) == [moved_strings, moved_table]
Input, Slot, pack = (menu_layout[name] for name in ('Input', 'Slot', 'pack'))
small = Input('menu.o', '.bb_menu.text.0', 'text', 12, 8)
large = Input('menu.o', '.bb_menu.text.1', 'text', 24, 4)
slots = [Slot('text', 2, 20), Slot('text', 48, 80), Slot('rodata', 0, 100)]
assert pack([small, large], slots) == {0: [small], 1: [large]}
script = '  . = 0x14;'
packed = menu_layout['packed_script'](script, [('text', 0, len(script))], slots[:1], {0: [small]})
assert packed == '\t\t[m]enu.o(.bb_menu.text.0)\n\t\t. = ABSOLUTE(0x14);'
try:
    pack([Input('menu.o', '.bb_menu.text.2', 'text', 33, 4)], slots)
except ValueError as error:
    assert 'largest remaining text slot is 32' in str(error), error
else:
    raise AssertionError('oversized text escaped into another segment')
# The discarded section can influence the slot order but may not consume room.
dead = Input('old.o', '.bb_menu.text.dead', 'text', 28, 4)
live = Input('menu.o', '.bb_menu.text.live', 'text', 20, 4)
slots_with_dead = [Slot('text', 0, 32), Slot('text', 48, 100)]
discarded = ('Discarded input sections\n .bb_menu.text.dead\n'
             '                0x00000000      0x1c old.o\nLinker script and memory map\n')
pack_live = menu_layout['pack_live_inputs']
assert pack_live([dead, live], slots_with_dead, discarded) == (
    {0: [dead], 1: [live]}, [slots_with_dead[0], Slot('text', 68, 100)], [live])
# If the old layout runs out of room, retry placement with just the live section.
assert pack_live([dead, live], slots_with_dead[:1], discarded) == (
    {0: [live]}, [Slot('text', 20, 32)], [live])
def expect_layout_error(message, action, *args):
    try:
        action(*args)
    except ValueError as error:
        assert message in str(error), error
    else:
        raise AssertionError(f'{action.__name__} should fail: {message}')


empty_probe = 'Discarded input sections\nLinker script and memory map\n'
# Once the formerly dead input is live, its real size makes the same slot overflow.
expect_layout_error('largest remaining text slot is 4',
                    pack_live, [dead, live], slots_with_dead[:1], empty_probe)
# Total spare room cannot fit an input larger than every individual slot.
_, remaining, _ = pack_live([live], slots_with_dead, empty_probe)
assert sum(slot.limit - slot.begin for slot in remaining) == 64
need_contiguous = Input('wide.o', '.bb_menu.text.wide', 'text', 56, 4)
expect_layout_error('largest remaining text slot is 52',
                    pack_live, [need_contiguous, live], slots_with_dead, empty_probe)
# A surviving input may need extra alignment when its preceding selector is discarded.
aligned_live = Input('menu.o', '.bb_menu.text.live', 'text', 20, 8)
shared_slot = [Slot('text', 4, 64)]
assert pack_live([dead, aligned_live], shared_slot, discarded) == (
    {0: [dead, aligned_live]}, [Slot('text', 28, 64)], [aligned_live])
expect_layout_error('link map is missing "Linker script and memory map"',
                    pack_live, [dead, live], slots_with_dead, 'Discarded input sections\n')
# Placements are patterns, never plain file names: ld loads a named file early, reordering the constants after it.
import fnmatch
packed_script, file_pattern = menu_layout['packed_script'], menu_layout['file_pattern']
padding = '. = . + ((0x9b0 - .) & 0xfff);'
script = 'A ' + padding + ' B'
gap = (2, 2 + len(padding))
line = packed_script(script, [('rodata', *gap)], [Slot('rodata', 0x10, 0x9b0)], {0: [Input('gba_cart.o', '.bb_menu.rodata.0', 'rodata', 8, 4)]})
assert '[g]ba_cart.o(.bb_menu.rodata.0)' in line and 'gba_cart.o(' not in line.replace('[g]ba_cart.o(', ''), line
assert fnmatch.fnmatchcase('gba_cart.o', file_pattern('gba_cart.o')) and not fnmatch.fnmatchcase('xgba_cart.o', file_pattern('gba_cart.o'))
# A suffix wildcard took same-numbered sections from every object ending alike (ui.o and whatsnew_ui.o).
assert not fnmatch.fnmatchcase('whatsnew_ui.o', file_pattern('ui.o'))
# A whole-file menu object is linked from its renamed copy in the layout's temporary folder.
copy = file_pattern('ui_fixture.o', True)
assert fnmatch.fnmatchcase('/work/build/menu-layout-x/ui_fixture.o', copy) and not fnmatch.fnmatchcase('/work/build/menu-layout-x/xui_fixture.o', copy)
line = packed_script(script, [('rodata', *gap)], [Slot('rodata', 0x10, 0x9b0)], {0: [Input('ui_fixture.o', '.bb_menu.rodata.0', 'rodata', 8, 4)]}, frozenset({'ui_fixture.o'}))
assert '*/ui_fixture.o(.bb_menu.rodata.0)' in line, line
print('menu padding placement, alignment, and overflow PASS')
# After the link every packed input must sit in its gap, and no unpacked menu input may be linked
# (a core archive missing from the packer's inputs, or a member renamed, fails the link loudly).
core = Input('libcore.a:core.o', '.bb_menu.text.1', 'text', 0x20, 4)
# A core's blob is linked from its build folder: its sections are placed with a */name pattern, a bare one would not find it.
located = menu_layout['located_objects'](['gba_cart.o', '/work/build/3ds/../../build/systems/gba/gba_core_blob.o', 'menu-layout-x/ui_fixture.o'])
assert located == {'gba_core_blob.o', 'ui_fixture.o'}, located
assert fnmatch.fnmatchcase('/work/build/3ds/../../build/systems/gba/gba_core_blob.o', file_pattern('gba_core_blob.o', True))
assert not fnmatch.fnmatchcase('/work/build/3ds/../../build/systems/gba/gba_core_blob.o', file_pattern('gba_core_blob.o'))
check_placement = menu_layout['check_placement']
def link_map(*lines):
    return 'Discarded input sections\n .bb_menu.text.1 0x0 0x20 old.o\nLinker script and memory map\n' + ''.join(lines)
good = link_map(' .bb_menu.text.0\n                0x00000004       0xc menu.o\n',
                ' .bb_menu.text.1\n                0x00000030      0x20 /work/core/libcore.a(core.o)\n')
check_placement(good, {0: [small], 1: [core]}, slots)
probe_discarded = frozenset({(dead.file, dead.section)})
unexpected = link_map(' .bb_menu.text.dead 0x4 0x1c old.o\n')
expect_layout_error('was discarded in the probe link but retained in the final link',
                    check_placement, unexpected, {}, slots_with_dead, probe_discarded)
expect_layout_error('link map is missing "Linker script and memory map"',
                    check_placement, ' .bb_menu.text.0 0x4 0xc menu.o\n', {0: [small]}, slots)
for broken, reason in (
        (good, 'was not given to the menu layout'),                                   # archive left off the packer
        (good.replace('(core.o)', '(renamed.o)'), 'missing or renamed'),               # member renamed
        (good.replace('0x00000030', '0x00000070'), 'not linked into its gap')):        # outside its gap
    try:
        check_placement(broken, {0: [small], 1: [core]} if 'given' not in reason else {0: [small]}, slots)
    except ValueError as error:
        assert reason in str(error), error
    else:
        raise AssertionError(f'placement check missed: {reason}')
# A core archive member is placed with its folder, like a menu object's copy: exactly one archive.
assert menu_layout['file_pattern']('libcore.a:core.o') == '*/libcore.a:core.o'
print('menu inputs checked against the final link map PASS')
# Public notices keep their authors/licenses while naming real current paths.
building = (ROOT / 'docs/building.md').read_text()
assert 'each patch release is 64 above the previous one' in building and 'tools/build/title-version.py' in building
assert 'Settings > About > Welcome' in (ROOT / 'docs/dev/code-map.md').read_text()
room = (ROOT / 'assets/romfs/room/CREDITS.md').read_text()
assert 'tools/room/lamplight/' in room and (ROOT / 'tools/room/lamplight').is_dir()
assert 'room3d/blender/' not in room and 'see build.py' not in room
assert 'scribbletoad' in room and 'CC BY 4.0' in room and 'Changes made' in room
art = (ROOT / 'tools/art/CREDITS.md').read_text()
assert 'not for reuse outside PSX3D' not in art
assert 'Dreamstale' in art and 'Flaticon license terms' in art and 'not** covered by BreadBox' in art
history = (ROOT / 'tools/layout/accepted-2650.json').read_text()  # Private evidence links are checked by tests/repo_hygiene.
assert '627-case probe' in history and 'no state format change' in history
print('current version/build/navigation paths and retained asset/qualification notices PASS')

# Extraction must work in the pinned Python too, without newer tar filter APIs.
import io, tarfile
sys.path.insert(0, str(ROOT / 'tools/layout'))
import reference
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    for name, kind in [('source/file', tarfile.REGTYPE), ('source/../escape', tarfile.REGTYPE),
                       ('/absolute', tarfile.REGTYPE), ('source/link', tarfile.SYMTYPE)]:
        archive = td / 'source.tar'
        with tarfile.open(archive, 'w') as tar:
            item = tarfile.TarInfo(name); item.type = kind
            item.size = 1 if kind == tarfile.REGTYPE else 0
            tar.addfile(item, io.BytesIO(b'x') if item.size else None)
        if name == 'source/file':
            target = td / 'out'; target.mkdir()
            reference.unpack(archive, target)
            assert (target / 'file').read_bytes() == b'x'
        else:
            try:
                reference.unpack(archive, td / 'out')
                raise AssertionError('unsafe archive member accepted')
            except ValueError:
                pass
print('pinned-Python public archive extraction and unsafe-member controls PASS')

# The public recipe asks Git at the archive root, where a discovery ceiling
# alone does not prevent inheriting the containing clone's version string.
with tempfile.TemporaryDirectory() as td:
    parent = Path(td)
    subprocess.run(['git', 'init', '-q', str(parent)], check=True)
    subprocess.run(['git', '-C', str(parent), '-c', 'user.name=Fixture',
                    '-c', 'user.email=fixture@example.invalid', 'commit', '-q',
                    '--allow-empty', '-m', 'Parent repository'], check=True)
    target = parent / 'reference'
    (target / 'build/3ds').mkdir(parents=True)
    command = ['git', '-C', str(target / 'build/3ds/../..'), 'describe', '--always']
    old_env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(target))
    old_env.pop('GIT_DIR', None)
    inherited = subprocess.run(command, env=old_env, capture_output=True, text=True)
    assert inherited.returncode == 0, inherited.stderr
    meta = {'source_date_epoch': 123, 'commit': '39148a3c0e2a84ec82ce4ff95a14e9369c1162bd'}
    env = reference.build_environment(meta, target)
    isolated = subprocess.run(command, env=env, capture_output=True, text=True)
    assert isolated.returncode != 0, isolated.stdout
    assert env['PSX3D_DESCRIBE'] == meta['commit'][:12]
    assert env['SOURCE_DATE_EPOCH'] == '123'
    assert env['LC_ALL'] == 'C'
print('public reference ignores containing clone metadata; old ceiling control reproduces leak PASS')

# Run production setup with a read-only empty home and no cache, as on a fresh
# runner: groups use the runner's own TMPDIR/XDG_CACHE_HOME and leave nothing behind.
# Exercises the IM6 dispatcher where installed, the GNU strcasestr fixture and
# the suites that once wrote temp folders under ~/.cache.
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    home = td / 'home'
    home.mkdir(mode=0o500)
    env = {k: v for k, v in os.environ.items() if k not in ('XDG_CACHE_HOME', 'TMPDIR')}
    env.update(HOME=str(home), HOST_TEST_OUT=str(td / 'logs'))
    try:
        for suite in ('art-smdh24', 'welcome', 'ui-strings', 'ps1-back'):
            result = subprocess.run(['bash', 'tools/build/host-tests.sh', suite], cwd=ROOT,
                                    env=env, capture_output=True, text=True)
            assert result.returncode == 0, result.stdout + result.stderr
            assert '1 passed, 0 failed' in result.stdout, result.stdout
            parallel = subprocess.run(['bash', 'tools/build/host-tests.sh', 'art-smdh24'], cwd=ROOT,
                                      env=dict(env, HOST_TEST_JOBS='2'), capture_output=True, text=True)
            assert parallel.returncode == 0, parallel.stdout + parallel.stderr
            assert '1 passed, 0 failed, 0 skipped' in parallel.stdout, parallel.stdout
        assert not list(home.iterdir())
        assert not (td / 'logs' / 'scratch').exists() or not any((td / 'logs' / 'scratch').iterdir())
    finally:
        home.chmod(0o700)
    none = subprocess.run(['bash', 'tools/build/host-tests.sh', 'no-such-group'], cwd=ROOT, env=env,
                          capture_output=True, text=True)
    assert none.returncode == 2 and 'no host test group matches' in none.stderr, none.stdout + none.stderr
# A failed suite whose temp folder was removed while it ran says so in its log (2026-11-20: four suites lost
# theirs in the same second; six traced runs could not reproduce it, so the next one must name itself).
note = re.search(r'^scratch_note\(\) \{.*?^\}\n', host, re.S | re.M).group(0)
with tempfile.TemporaryDirectory() as td:
    for kept in (True, False):
        scratch, log = Path(td, f'scratch-{kept}'), Path(td, f'log-{kept}')
        (scratch / 'tmp').mkdir(parents=True) if kept else scratch.mkdir()
        log.write_text('')
        subprocess.run(['bash', '-c', note + 'scratch_note "$1" "$2"', '_', str(scratch), str(log)], check=True)
        assert ('vanished while the suite ran' in log.read_text()) != kept, (kept, log.read_text())
print('a failed suite whose temp folder vanished names the outside deletion PASS')
# Host tests keep temp files under the group's TMPDIR: no fixed /tmp paths.
needles = ('"' + '/tmp/', 'mktemp ' + '/tmp')   # split so this file does not match itself
fixed_tmp = sorted(str(f.relative_to(ROOT)) for f in (ROOT / 'tests').rglob('*')
                   if f.suffix in ('.c', '.cc', '.h', '.sh', '.py') and f.is_file()
                   and any(n in f.read_text(errors='replace') for n in needles))
assert fixed_tmp == ['tests/gpu_thread_sim.py'], fixed_tmp   # a manual tool, not a host-tests group
container = (ROOT / 'tools/build/container.sh').read_text()
assert 'for var in BB_BUILD_JOBS BASELINE_BUILD_REFERENCE BASELINE_JOBS HOST_TEST_JOBS' in container
assert '"${passenv[@]/#/--env=}"' in container and '--setenv "$var" "${!var}"' in container
print('read-only empty-home host setup, ImageMagick compatibility and GNU fixture declarations PASS')

meta = {'build_root': '/work/artifacts/layout-reference/ref'}
reference.require_build_root(meta, Path(meta['build_root']))
try:
    reference.require_build_root(meta, Path('/foreign/reference'))
    raise AssertionError('unqualified assertion-string paths accepted')
except ValueError as error:
    assert 'pinned container' in str(error)
print('reference rebuild path is explicit; relocated prebuilt artifacts remain valid PASS')

# DEVKITARM selects both tools, even if its directory itself contains "nm".
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    sdk = td / 'nm-toolchain'
    (sdk / 'bin').mkdir(parents=True)
    tools = [
        ('nm', '00000000 T hot\n00000000 t cold\n00000000 T gap_helper'),
        ('objdump', '00000000 g F .text.hot 00000004 hot\n'
                    '00000000 l F .psx3d_cold.text 00000004 cold\n'
                    '00000000 g F .bb_menu.text.0 00000004 gap_helper'),
    ]
    for tool, output in tools:
        path = sdk / ('bin/arm-none-eabi-' + tool)
        path.write_text('#!/bin/sh\necho "' + output + '"\n')
        path.chmod(0o755)
    (td / 'audio.o').touch()
    command = ('import sys; sys.path.insert(0,sys.argv[1]); from pin_contract import frontend_names; '
               'assert frontend_names(sys.argv[2],"audio","")=={"hot"}')
    subprocess.run([sys.executable, '-c', command, str(ROOT / 'tools/layout'), str(td)],
                   env=dict(os.environ, DEVKITARM=str(sdk)), check=True)
print('frontend pin discovery uses the selected SDK and excludes cold and gap sections PASS')

# Equal-address nm rows are locale-sensitive; identity must canonicalize their
# order without dropping any symbol, byte, size or address. Use a minimal real
# ELF32 image so this regression remains independent of target build products.
import struct
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    sdk = td / 'sdk/bin'; sdk.mkdir(parents=True)
    nm = sdk / 'arm-none-eabi-nm'
    nm.write_text('#!/bin/sh\nif [ "$LC_ALL" = C ]; then\n'
                  'printf "00100000 T _a\\n00100000 T b\\n"\nelse\n'
                  'printf "00100000 T b\\n00100000 T _a\\n"\nfi\n')
    nm.chmod(0o755)
    names = b'\0.text\0.shstrtab\0'
    offset = 52 + 3 * 40
    header = struct.pack('<16sHHIIIIIHHHHHH', b'\x7fELF\x01\x01\x01'+b'\0'*9,
                         2, 40, 1, 0x100000, 0, 52, 0, 52, 0, 0, 40, 3, 2)
    text = struct.pack('<10I', 1, 1, 2, 0x100000, offset+len(names), 4, 0, 0, 4, 0)
    strings = struct.pack('<10I', 7, 3, 0, 0, offset, len(names), 0, 0, 1, 0)
    elf = td / 'fixture.elf'
    elf.write_bytes(header + bytes(40) + text + strings + names + b'code')
    command = ('import sys; from pathlib import Path; sys.path.insert(0,sys.argv[1]); '
               'import reference; print(reference.identity(Path(sys.argv[2])))')
    identities = []
    for locale in ('C', 'en_US.UTF-8'):
        identities.append(subprocess.check_output([sys.executable, '-c', command,
                          str(ROOT / 'tools/layout'), str(elf)], text=True,
                          env=dict(os.environ, DEVKITARM=str(td/'sdk'), LC_ALL=locale)))
    assert identities[0] == identities[1], identities
print('ELF identity retains all symbols with locale-independent nm ordering PASS')

# Source inventory makes newly introduced timestamp users fail loudly.
import importlib.util
spec = importlib.util.spec_from_file_location('source_epoch', ROOT / 'tools/build/source-epoch.py')
epoch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(epoch)
users = set()
for directory in ('core', 'gba-core', 'systems', 'app', 'platform', 'include'):
    for source in (ROOT / directory).rglob('*'):
        if source.suffix in ('.c', '.cpp', '.cc', '.cxx', '.h', '.hpp', '.hxx', '.inc', '.inl', '.S', '.s') and source.is_file():
            if re.search(r'\b__(?:DATE|TIME)__\b', source.read_text(errors='replace')):
                users.add(str(source.relative_to(ROOT)))
assert users == set(epoch.TIMESTAMP_OBJECTS), (users, epoch.TIMESTAMP_OBJECTS)
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    (td / 'Makefile').write_text('clean:\n\trm -rf build core\n')
    objects = [td / path for path in epoch.TIMESTAMP_OBJECTS.values()]
    preserved = td / 'build/3ds/build-breadbox/unrelated.o'
    for obj in [*objects, preserved]:
        obj.parent.mkdir(parents=True, exist_ok=True); obj.write_bytes(b'old timestamp')
    epoch.prepare(td, '1')
    assert all(not obj.exists() for obj in objects) and preserved.exists()
    for obj in objects: obj.write_bytes(b'current timestamp')
    epoch.prepare(td, '1')
    assert all(obj.exists() for obj in objects) and preserved.exists()
    epoch.prepare(td, '2')
    assert all(not obj.exists() for obj in objects) and preserved.exists()
    assert (td / 'build/systems/.source-date-epoch').read_text() == '2\n'
for flag in 'nqt': assert epoch.dry_run(flag + ' -j3 --jobserver-auth=3,4')
assert not epoch.dry_run(' -j3 --jobserver-auth=3,4')
for flags in (' -Oline', ' -Otarget', ' -Onone', ' -Oline -j3', ' -j3 -Otarget'): assert not epoch.dry_run(flags), flags
assert epoch.dry_run('n -Oline -j3')
assert 'core: source-epoch-check' in (ROOT / 'Makefile').read_text()
print('timestamp source inventory, targeted epoch invalidation and unchanged/dry-run preservation PASS')
subprocess.run([sys.executable, str(ROOT / 'tests/layout_baseline/source_id.py')], check=True)
