#!/usr/bin/env python3
"""One pause card and one Continue question for every system (deep UI test F06/F08/F13/F16, Old F3).

1. Vocabulary: no player-visible string calls a saved moment a "state"/"save state"; postcards everywhere.
2. The PS1 pause draws through the shared presenters and takes the shared rows' words from bb_pause.c;
   "Quit to room" (it lands on the shelf) is "Quit game"; the Save value is "Saved", no "Saved · slot".
3. The Continue question: the shared bar has no B, and the real bb_continue_input() (compiled here with
   stubs) never starts over on B and asks once more before X starts over.
"""
from pathlib import Path
import re, subprocess, sys, tempfile
r = Path(__file__).resolve().parents[2]
bad = []

# 1. what players read: string literals passed to the notice/toast/title helpers
calls = r'\b(?:osd|emu_osd_alert|notice|message|menu_note|bb_pause_notice|pc_notice|ui_list_context|ui_dialog_draw|ui_confirm_action|ui_confirm_destructive_action|snprintf)\s*\('
word = re.compile(r'\b(?:save[ -]?states?|states?)\b', re.I)
for p in sorted(list((r / 'app').rglob('*.c')) + list((r / 'app').rglob('*.inc')) + list((r / 'systems').rglob('*.c')) + list((r / 'systems').rglob('*.inc'))):
    if p.name in ('devcontrol.c', 'devswitch.c', 'devnet.c') or 'tests' in p.parts:
        continue
    for n, line in enumerate(p.read_text(errors='replace').splitlines(), 1):
        if 'log_printf' in line or 'error_reply' in line or not re.search(calls, line):
            continue
        for lit in re.findall(r'"((?:\\.|[^"\\])*)"', line):
            if word.search(lit) and not re.search(r'[/=%]|\.st|state\d|rewind', lit) and len(lit) > 6:
                bad.append(f'{p.relative_to(r)}:{n}: player text says "state": "{lit}"')
fmt = (r / 'include/breadbox/ui_words.h').read_text()
for name in ('UI_PC_SAVED', 'UI_PC_LOADED', 'UI_PC_SAVE_FAILED', 'UI_PC_ALL_USED'):
    m = re.search(r'#define ' + name + r' "([^"]*)"', fmt)
    if not m or not re.search(r'[Pp]ostcard', m[1]):
        bad.append(name + ' must name the postcard')

# 2. the PS1 pause is the shared card
emu_inc = (r / 'systems/ps1/components/emu.inc').read_text()
emu = (r / 'systems/ps1/emu.c').read_text()
pause = (r / 'app/ui/bb_pause.c').read_text()
# The pinned GBA callback is unreachable only while its system supplies a model.
# Reject indirect registrations too: a dynamic system cannot guarantee that.
def pause_settings_ok(source, models):
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    configs = re.findall(r'\bbb_pause_config\s+(\w+)\s*=\s*\{(.*?)\}\s*;', source, re.S)
    if len(configs) != len(re.findall(r'\bbb_pause_config\b', source)):
        return False
    for name, init in configs:
        if re.search(r'\b' + name + r'\s*\.\s*(settings|system)\s*=', source):
            return False
        if not re.match(r'\s*\.', init):
            return False
        if re.search(r'\.settings\s*=', init):
            system = re.search(r'\.system\s*=\s*&(\w+)\s*(?:,|$)', init)
            if not system or system[1] not in models:
                return False
    return True

def shared_route(source):
    body = re.search(r'bool settings_run\(void\)\s*\{(.*?)\n\}', source, re.S)
    if not body:
        return False
    calls = re.findall(r'\b(\w+)\s*\(', body[1].replace('config.settings()', ''))
    allowed = {'if', 'bb_settings_visible', 'bb_settings_turn', 'ui_page_navigate',
               'bb_settings_run'}
    return (not set(calls) - allowed and calls.count('bb_settings_run') == 1 and
            'bb_settings_run(config.system,' in body[1] and
            re.search(r'if\s*\(\s*!config\.system->settings_model\s*&&\s*config\.settings\s*\)', body[1]) and
            re.search(r'case K_SETTINGS:\s*if\s*\(settings_run\(\)\)', source))

sources = {p: text for p in (r/'systems').rglob('*')
           if p.suffix in ('.c', '.inc', '.h') and 'core' not in p.parts and 'tests' not in p.parts
           and re.search(r'\b(?:bb_system_t|bb_pause_config)\b', (text := p.read_text(errors='replace')))}
models = {name for text in sources.values()
          for name, init in re.findall(r'\bbb_system_t\s+(\w+)\s*=\s*\{(.*?)\}\s*;', text, re.S)
          if re.search(r'\.settings_model\s*=\s*&\w+', init)}
for path, source in sources.items():
    if 'bb_pause_config' in source and not pause_settings_ok(source, models):
        bad.append(f'{path.relative_to(r)}: a pause settings callback requires a settings model')
if (not shared_route(pause) or 'draw_settings(' in (r/'app/ui/components/bb_pause.inc').read_text() or
        not re.search(r'case M_SETTINGS:\s*if\s*\(\(k & KEY_A\) && settings_ui_run\(true, NULL\)\)', emu)):
    bad.append('Pause Settings must use the shared settings page for descriptor and model systems')
for need in ('bb_pause_present_top(', 'bb_pause_present_card('):
    if need not in emu_inc:
        bad.append('PS1 pause does not draw through ' + need)
words = dict(re.findall(r'^#define (UI_\w+) ("[^"]*")\s*$', (r/'include/breadbox/ui_words.h').read_text(), re.M))
def spelled(table):   # a row's words may come from the shared words header
    return re.sub(r'\bUI_\w+\b', lambda m: words[m[0]], table)
names = re.findall(r'"([^"]*)"', spelled(re.search(r'static const char \*const menu_names\[\] = \{(.*?)\};', emu, re.S)[1]))
shared = re.findall(r'"([^"]*)"', spelled(re.search(r'static const char \*const kind_name\[\]=\{(.*?)\};', pause, re.S)[1]))
order = re.search(r'enum \{ (M_RESUME.*?) \};', emu, re.S)[1].replace(' ', '').split(',')
# the PS1 finds its shared rows by name: every row both have must be spelled as the shared card spells it
common = [n for n in names if n in shared]
for want in ('Resume', 'Undo', 'Save postcard', 'Load postcard', 'Settings', 'Cheats', 'Restart game', 'Quit game'):
    if want not in common:
        bad.append(f'PS1 row "{want}" is not spelled as the shared card spells it')
if 'bb_pause_row_name(kind)' not in emu or 'strcmp(bb_pause_row_name(k), menu_names[item])' not in emu:
    bad.append('the PS1 card does not take the shared rows\' words from bb_pause_row_name')
if 'Quit to room' in pause + emu:
    bad.append('"Quit to room" lands on the shelf: it is "Quit game"')
if '"Quit game"' not in pause:
    bad.append('the shared rows have no "Quit game"')
if re.search(r'Saved · slot|X · slot|saved >|none yet', pause + emu):
    bad.append('a pause value still says "Saved · slot" / "X · slot" / "N saved >" / "none yet"')
if '"Paused", "PlayStation"' in emu_inc or 'bb_pause_played' in emu_inc:
    bad.append('the PS1 tag/card keeps its own lines')

# 3. the Continue question
bar = re.search(r'const ui_button_t bb_continue_bar\[4\]=\{(.*?)\};', pause, re.S)
if not bar or not bar[1].startswith('{KEY_B,"Back"') or 'KEY_Y' not in bar[1].split('},')[-1]:
    bad.append('the Continue bar: B Back first, Y Older last (BB_CONTINUE_BUTTONS cuts it)')
if 'resume_bar' in (r / 'systems/ps1/savestates.c').read_text():
    bad.append('the PS1 Continue question keeps its own bar')
fn = re.search(r'int bb_continue_input\(u32 keys,bool older\)\n\{.*?\n\}', pause, re.S)
if not fn:
    bad.append('bb_continue_input() not found')
else:
    head = r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;
enum { KEY_A = 1, KEY_B = 2, KEY_X = 4, KEY_Y = 8, SFX_SELECT = 0, SFX_MOVE, SFX_BACK };
enum { BB_CONTINUE_ASK, BB_CONTINUE_YES, BB_CONTINUE_OVER, BB_CONTINUE_OLDER, BB_CONTINUE_BACK };
static int asked, answer_yes;
static __attribute__((unused)) void sfx_play(int s) { (void)s; }
static void sfx_now(int s) { (void)s; }
static void sfx_flush(void) {}__attribute__((unused)) static void sfx_new_frame(void){}__attribute__((unused)) static void sfx_page_turn(void){}
__attribute__((unused)) static void ui_swap_enter(void) {}
static void ui_question_open(void) {}
static bool ui_confirm_action(const char *t, const char *m, const char *a, bool g) { (void)t; (void)m; (void)a; (void)g; asked++; return answer_yes; }
static bool ui_confirm_destructive_action(const char *t, const char *m, const char *a, bool g) { return ui_confirm_action(t, m, a, g); }
'''
    main = r'''
int main(void) {
	assert(bb_continue_input(KEY_B, true) == BB_CONTINUE_BACK && !asked);     /* B: back, never a fresh start */
	assert(bb_continue_input(KEY_A, false) == BB_CONTINUE_YES);
	answer_yes = 0; assert(bb_continue_input(KEY_X, false) == BB_CONTINUE_ASK && asked == 1);   /* asked, said no */
	answer_yes = 1; assert(bb_continue_input(KEY_X, false) == BB_CONTINUE_OVER && asked == 2);
	assert(bb_continue_input(KEY_Y, false) == BB_CONTINUE_ASK && bb_continue_input(KEY_Y, true) == BB_CONTINUE_OLDER);
	return 0;
}
'''
    with tempfile.TemporaryDirectory() as td:
        c = Path(td) / 'c.c'
        c.write_text(head + fn[0] + main)
        subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-fsanitize=address,undefined', str(c), '-o', str(Path(td) / 'c')], check=True)
        if subprocess.run([str(Path(td) / 'c')]).returncode:
            bad.append('bb_continue_input() answers wrongly')

# 4. Old F1/F2: opening the card writes no Continue point; quitting from the card puts the game's own picture
# back on the top screen before the room takes its TV picture from there
run = re.search(r'bool bb_pause_run\(void\)\n\{.*?\n\}', pause, re.S)[0]
opening = run[:run.index('pause_open_and_save(')]
if 'bb_save_checkpoint' in opening or 'bb_save_state(' in opening:
    bad.append('the pause card writes the Continue point before it opens')
tail = run[run.index('done:'):]
if not re.search(r'if\(quit\) \{\s*(?://[^\n]*\s*)*if\(leaving\)\{quit_picture_take\(\);bb_pause_quit_mark\(\);\}', tail):
    bad.append('quitting from the pause card does not keep the game\'s own picture for the room\'s TV')
main = (r / 'app/ui/main.c').read_text()
if not re.search(r'!bb_pause_last_picture\(path\)\)\s*bb_last_picture_from_screen\(path\)', main):
    bad.append('the room takes the TV picture from the (dimmed) screen even after a quit from the pause card')
if 'case K_QUIT: if(bb_save_checkpoint' in run:
    bad.append('Quit writes the Continue point twice')
# The pause's own Continue point, taken before the card (in bb_save_pause_flush_finish after the battery drain) and
# written after its first frame
if 'bb_save_pause_flush_finish(' not in pause or 'bb_save_pause_put()' in opening:
    bad.append('the pause card must take its Continue point after the battery drain and publish it after the first frame')
loop = run[run.index('pause_open_and_save('):run.index('done:')]
present = re.search(r'void pause_present\(void\)\n\{.*?\n\}', pause, re.S)
if not present or 'ui_page_present(false,draw_paused_top,draw_pause,NULL);' not in present[0]:
    bad.append('the pause card is not drawn by its one present step')
if not re.search(r'(?:(?:video_present_vsync|ui_page_present)\(false,draw_paused_top,draw_pause,NULL\);|pause_present\(\);)\s*if\(continue_waiting\)\{[^}]*bb_save_pause_put\(\);\}', loop):
    bad.append('the pause Continue point is not handed on right after the first frame')

# 5. F05/P3: the cheats card says nothing the bar contradicts; A toggles a cheat; the paused game stays on top
feat = (r / 'app/ui/components/features.inc').read_text() + (r / 'app/ui/bb_feature_ui.c').read_text()
if re.search(r'Select toggles|X Inherit|Left/Right Change', feat):
    bad.append('the cheats / mappings card keeps a standing helper line')
if 'UI_ICON_TOGGLE' not in feat or 'bb_pause_scene_top(' not in feat or 'ui_shared_words(' in feat:
    bad.append('cheats: A must show the toggle, the top the paused game, and a name is never folded or cut (long ones scroll)')

# 6. leaving the postcard board after a load or a save: the request is repeated until the board closes
board = re.search(r'static int slots_run\(bool saving\) \{.*?\n\}', pause, re.S)[0]
if not re.search(r'if\(result>=0\)\s*\{.*?if\(!pc_animating\(v\)\)\s*\{.*?k=KEY_START;', board, re.S):
    bad.append('the postcard board asks to close only once after a load (it can stay open over the game)')

if bad:
    sys.exit('\n'.join(bad))
print('pause shared PASS: postcard words, one pause card for PS1 and GBA, Continue: B goes back, never starts over; the pause Continue point after the first frame')
