#!/usr/bin/env python3
"""One sentence per moment on every system: these sentences live only in include/breadbox/ui_words.h.
systems/ps1/emu.c is frozen and keeps its own literals for the first group; they must equal the shared text."""
from pathlib import Path
import re,sys
root=Path(__file__).resolve().parents[2]
words=(root/'include/breadbox/ui_words.h').read_text()
define=lambda n:re.search(r'#define '+n+r' "([^"]*)"',words)[1]
shared={n:define(n) for n in ('UI_REWIND_NO_MEMORY','UI_REWIND_RESTARTED','UI_REWIND_GOES_ON','UI_REWIND_RESTART_TO_CONTINUE','UI_GAME_RESET_DONE','UI_NOT_SAVED','UI_PC_SAVE_FAILED')}
frozen=root/'systems/ps1/emu.c'
errors=[]
files=[p for d in ('app','systems','modules','include','platform') for ext in ('*.c','*.h','*.inc') for p in (root/d).rglob(ext)]
for p in files:
 if p.name=='ui_words.h':continue
 text=p.read_text(errors='replace')
 for name,sentence in shared.items():
  if p==frozen:
   if name in ('UI_REWIND_NO_MEMORY','UI_REWIND_RESTART_TO_CONTINUE','UI_NOT_SAVED','UI_PC_SAVE_FAILED'):continue
   continue
  # a quoted copy of the sentence (with or without a trailing period) anywhere but the header is a second spelling
  for m in re.finditer('"'+re.escape(sentence.rstrip('.'))+r'\.?"',text):
   errors.append('%s: "%s" spelled out; use %s'%(p.relative_to(root),sentence,name))
# the PS1 frame file's own literals must say what the shared constants say
emu=frozen.read_text()
for name in ('UI_REWIND_RESTARTED','UI_REWIND_GOES_ON','UI_GAME_RESET_DONE'):
 if '"'+shared[name]+'"' not in emu:errors.append('emu.c no longer carries the text of '+name)
# no trailing period on the pause-row or in-play rewind and reset sentences
for name in ('UI_REWIND_NO_MEMORY','UI_REWIND_RESTARTED','UI_REWIND_GOES_ON','UI_GAME_RESET_DONE'):
 if shared[name].endswith('.'):errors.append(name+' must not end in a period')
for e in errors:print(e)
sys.exit(1 if errors else 0)
