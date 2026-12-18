# Declared gap room draws

One file per feature that takes (or frees) alignment-gap room, named after the feature or branch:

```json
{"shipping": {"text": 8512, "rodata": 280, "late_bss": 40}, "gb_on": {"text": 8512}}
```

Bytes taken per kind (`text`, `rodata`, `data`, `late_bss`); a negative number frees room; a kind left out
is 0. A file without `gb_on` takes its shipping draw in the Game Boy build too; `gb_on`, when present, is the
feature's whole draw there. The layout gate prints the exact numbers to write when the measured room and the declarations differ.
The files stay after the merge: `python3 tools/layout/gap_budget.py --summary` adds them up.
The NES build (`nes_on`) inherits the Game Boy draw. Use `nes_on` when a draw differs in that build.
See docs/building.md "Gap room budget".
