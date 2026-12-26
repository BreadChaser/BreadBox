# Layout validation

`accepted-changes.json` records reviewed changes against the verified public
reference in `baseline.json`. Keep the reason and measurement evidence with
each entry. Use `accept-change.py` for pinned frontend, system and PlayStation
core functions. Each `--gate core` record pins the exact function bytes to the
original address and size. The gate checks every word outside that function,
with the existing relocation rules.

The reference is the recorded 0.9.6.1 build itself, so the lists start empty. The
decisions against 0.9.0 are kept unchanged in `history/`; no check reads them as
permission. The literal, table and disc-reader rules below act only for a function
with an active record. For every other pinned function the gates compare the code
words, not the tables, texts and late-linked helpers it reaches. That comparison
must be restored before the next change of pinned code or its data.

`data-pins.json` binds the shipping image's load segment addresses and
page-rounded file and mapped sizes, PlayStation data regions and shared executable arena, and
gpSP's RAM, register block, memory map, dispatch and other hot data addresses.
Its `windows` table gives the fixed end of each freely growing frontend block
(`tools/build/system-linker.py`); `check-data-pins.py` also checks that each
block fits its window.
`baseline-check.sh` enforces those pins independently of function exceptions.
`gb-report.sh` compares Game Boy-on and Game Boy-off layouts. `nes-report.sh` checks the
optional NES build against the shipping layout with `config-report.py --require`.
`check.sh` fills 75 % of the free gap room of the build under test with extra
marked code, constants, data and late zeroed state, and requires the same
addresses and load extents in both builds; an over-full fixture must be refused.
`gap-budget.json` records the free gap room at a base commit; each branch declares its own draw in
`gap-budget.d/<feature>.json` and `gap_budget.py` checks measured = base - declarations
(docs/building.md "Gap room budget").

The two gpSP block lookup records bind the `bad jump` format string by its
contents, including the terminator, and require an ABS32 relocation into the
merged string section. A different build stamp can move the string without
changing either accepted fingerprint. The baseline test moves the string and
checks both lookups, then corrupts the string and checks that both reject it.
The frontend literal reference binds each of the six string operands of `game_apt`
(`+0x2d8` to `+0x2f4`, `written` among them) to its exact bytes and terminator, with
the same relocation and mutation checks.

Between the historical reference and the shipping image, a core record's
absolute data addresses can differ by whole pages. For a function in `core_literals.py` `OPTED_IN`
(reviewed, with evidence; `core-literal-reference.json` must list exactly
these), each recorded literal slot must equal its recorded word plus its
section's measured displacement (section headers, whole pages; every start and
end marker of the core's blocks in that section must move by it) and carry its recorded ABS32 relocation (its
symbol and that symbol's section taken by index, never by name). Its target must
be the recorded one: a named relocation symbol lying whole inside the section at
the recorded offset from the word; for a section-relative relocation, exactly
one sized symbol over the target, the recorded object (name, offset in it, size)
whole inside the section; or, for an unnamed constant, no symbol at all over its
address and its recorded bytes. Every definition of each bound name that starts
inside one of the core's blocks, or is absolute, must match the recorded list
(section, offset in it and size; absolute ones by value and size). The blocks are
`core_literals.CORE_REGIONS`, the six marker pairs of `core-first.ld` that hold
only the core archive: constants and tables in `.rodata`, the core strings
section, `.data`, and both `.bss` blocks; the libraries' data between them and
all frontend data are not pinned. Known limit: an outside symbol overlapping a
section-relative target counts as a second object and refuses the build.

`CheckCdrom+0x440` has a reviewed ARM `BL` to `__wrap_Apply_Hacks_Cdrom`,
whose address can move when the frontend grows. `do_cmd_list_skip+0x3a8` has
the same for `frameskip_small_fill`. The checker requires an
`R_ARM_CALL` relocation by symbol-table index to the unique named function in
an executable section. The decoded `BL` must land at its entry, with zero
addend. The checker restores each verified slot's recorded word before hashing
the entire function against its exact accepted fingerprint. All unlisted
words are compared byte for byte. `core_literals.py --record TRUNK.elf NAME...`
prints draft data entries and records only the reviewed calls for `CheckCdrom`,
`psxReset` and `do_cmd_list_skip`.

The PlayStation disc-reader entry binds the original and revised reader ranges
and the four late-linked helpers it adds. It also binds the exact relocated
string operands that follow from the merged string pool changing. The
baseline check still compares all core and library symbol addresses and checks
every remaining core instruction. The frontend growth check uses its own
unqualified comparisons.

To print a proposed disc-reader record from the verified reference and a
hardware-tested ELF, run:

```sh
python3 tools/layout/core_disc_layout.py BASE.elf TESTED.elf \
  track_file chd_refill close_cue_tracks parsecue
```

Review the change and fill in the reason and evidence before accepting it.

`GPUfreeze+0x13c` can call the rewind readback wrapper when linked in BreadBox.
The public and current ELFs must retain the 544-byte function at the same address.
The check binds each of the two ARM calls to its exact relocation and target address.
Every other word goes through the ordinary core comparison.

## Evaluating a relayout candidate

The accepted reference remains in force through hardware qualification.
Build the candidate with its explicit link profile using
`make BB_LAYOUT_CANDIDATE=/path/to/link.json`. The profile supplies the fixed
window ends, the system data boundary and the mapped image boundary.

`check-data-pins.py --write-candidate FILE ELF` measures the draft pin and
window records. `check-pinned.py` and `check-system-pinned.py` each accept
`--write-candidate FILE ELF ELF OBJECT_DIR` to inventory that ELF and keep
every existing frozen name. These commands create new files outside the
checkout. They cannot overwrite the accepted inputs.

For candidate-only checks, set `PINNED_NAMES` and `SYSTEM_PINNED_NAMES` to
the draft lists, and pass `--pins FILE` to the data, overlay and growth
checks. Use the independently built candidate reference with the existing
comparison tools. The regular CI invocation continues to check the
accepted reference, with its original provenance and fingerprints.
