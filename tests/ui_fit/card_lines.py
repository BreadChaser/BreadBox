"""Measured card-font advances and the production card's fixed text size."""
import json
import slot_fonts
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
FONTS = json.loads(Path(__file__).with_name('card_font.json').read_text())['fonts']


def geometry(names=None):
    # Resolve the shared geometry through the C preprocessor, including expressions.
    import subprocess
    names = names or ['UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X-UI_CARD_NUDGE', 'UI_CARD_ROW_SIZE']
    source = '#include "ui_style.h"\n' + '\n'.join(names)
    values = subprocess.check_output(['cc', '-E', '-P', '-I'+str(ROOT/'include/breadbox'), '-x', 'c', '-'], input=source, text=True).splitlines()[-len(names):]
    return tuple(eval(re.sub(r'(?<=\d)f\b', '', value), {'__builtins__': {}}, {}) for value in values)


def width(text, size):
    try:
        return max(sum(advance[c] for c in text) for advance in FONTS.values()) * size
    except KeyError as error:
        raise ValueError(f'unmeasured card character {error.args[0]!r}; use plain ASCII') from error


def validate(lines, release):
    available, size = geometry()
    for line in lines:
        measured = width(line, size)
        if measured > available:
            raise ValueError(f'{release}: highlight {line!r} is {measured:.1f}px; one card line allows {available:g}px (shorten it or move it under ### Details)')


def check_dialogs():
    import subprocess
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'dialog'
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DBB_DIALOG_HOST',
                        '-ffunction-sections', '-Wl,--gc-sections', '-Iinclude/breadbox', '-Iapp/ui',
                        'tests/ui_fit/dialog.c', 'app/ui/r15_screens.c', 'modules/resident/r15_chrome.c',
                        '-lm', '-o', exe], cwd=ROOT, check=True)
        slot_fonts.check(exe, ROOT, FONTS["Azahar"])
        for advances in FONTS.values():
            subprocess.run([exe], input=' '.join(str(advances[chr(c)]) for c in range(32, 127)),
                           text=True, check=True)
