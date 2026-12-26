#!/usr/bin/env python3
"""The real boxes' mesh cache keys on the room file's light generation (room_file.gen, new on every
room_style_use, which room_parse calls; tests/room/check.c covers both). This checks the rest of the wiring in
room_scene.c: draw_boxes tests and records that same generation, draw() does NOT bypass the Theme picker's
settle delay by calling room_scene_style per frame, and real appearance()+menu_look_apply()+room_scene_style()
reload counts match the scripted scroll spec."""
import os
import pathlib
import re
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / 'app/ui/room_scene.c').read_text()
body = src[src.index('static void draw_boxes('):]
body = body[:body.index('\n}\n')]
assert re.search(r'room_mesh_key_stale\(&key, S\.f\.gen, lib->cur, nb, same\)', body), 'draw_boxes must test S.f.gen'
assert re.search(r'room_mesh_key_set\(&key, S\.f\.gen, lib->cur, nb\)', body), 'draw_boxes must record S.f.gen'
assert 'box_gen' not in src, 'a private generation is back: the room file\'s is the one tested'

style = src[src.index('bool room_scene_style('):]
style = style[:style.index('\n}\n') + 3]
assert 'room_style_use(&S.f, i);' in style, 'a style change must go through room_style_use (it makes the new generation)'

# Verify draw() does NOT call room_scene_style() on every frame (would bypass Theme settle delay and retry failures).
draw_body = src[src.index('static void draw('):]
draw_body = draw_body[:draw_body.index('\n}\n')]
assert 'room_scene_style' not in draw_body, 'room_scene.c draw() must not call room_scene_style per frame'

# Verify styles_make() falls back to active theme when want_id is empty (boot/shortcut with saved non-default style).
sm_body = src[src.index('styles_make(void)'):]
sm_body = sm_body[:sm_body.index('\n}\n')]
assert 'theme()->id' in sm_body, 'styles_make() must fall back to theme()->id when want_id is empty'

# Extract real select_appearance(), appearance_finish(), appearance() from settings_ui.c and run style_settle.c.
sui = (root / 'app/settings/settings_ui.c').read_text()
sel_fn = sui[sui.index('static BB_MENU_CODE bool select_appearance('):]
sel_fn = sel_fn[:sel_fn.index('\n}\n') + 3]
app_start = sui.index('/* The theme: the screens behind take the highlighted one at once;')
app_end = sui.index('#ifndef __3DS__\nstatic __attribute__((noinline,section(".bb_menu.text.settings_bar_actions")))')
app_fns = sui[app_start:app_end]

with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = pathlib.Path(tmp)
    (t / 'room_style.inc').write_text(style)
    (t / 'appearance.inc').write_text(sel_fn + '\n' + app_fns)
    exe = t / 'style_settle'
    subprocess.run([
        os.environ.get('CC', 'cc'), '-std=gnu11', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-function', '-fsanitize=address,undefined', '-g',
        '-I' + str(t),
        '-I' + str(root / 'tests/app/host'),
        '-I' + str(root / 'app/ui'),
        '-I' + str(root / 'include/breadbox'),
        '-I' + str(root / 'platform/3ds'),
        '-I' + str(root / 'core/deps/libretro-common/include'),
        str(root / 'tests/room/style_settle.c'),
        str(root / 'app/ui/look_theme.c'),
        str(root / 'app/ui/theme.c'),
        '-o', str(exe),
    ], check=True)
    subprocess.run([str(exe)], check=True)

print('room boxes: the mesh cache keys on the room file\'s light generation PASS')
