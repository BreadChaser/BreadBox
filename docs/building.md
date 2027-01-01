# Building and testing

How to build BreadBox, run host tests and check layout gates.

[Developer docs](dev/README.md) · [Back to the README](../README.md)

The repository builds BreadBox from one shared frontend, the vendored GPU-only
PCSX-ReARMed core and the other system cores. No submodules or patch regeneration
are required. PSX3D is retired (frozen at v0.5.2, `9cb4f7ad` in the PSX3D repo):
there is no `APP` switch, and `APP=psx3d` is rejected. Reproduce v0.5.2 from its
own frozen revision, not from this tree.

## Toolchain

Use the devkitARM image and packages pinned in `tools/build/toolchain.lock`.
The build checks the installed SDK and citro3d private ABI before compiling.
Set `DEVKITPRO=/opt/devkitpro` and `DEVKITARM=/opt/devkitpro/devkitARM`, and add
`/opt/devkitpro/tools/bin` to PATH. `SDK_CHECK=0` is only for deliberate SDK
upgrades; changing the compiler or SDK requires layout and hardware checks.

The container helper uses Docker or bubblewrap and provisions pinned bannertool
and makerom versions:

```sh
tools/build/container.sh bash tools/build/ci.sh all
```

## Build targets

```sh
make -j3                # BreadBox 3dsx and ELF
make -j3 release        # installable CIA and its executable container, numbered as this version's release
make -j3 cia VERSION=N  # a test CIA (alias: make breadbox); N from the title numbers below
make BB_EXPERIMENTAL_NES=0   # leaves out NES (QuickNES; on by default)
make BB_EXPERIMENTAL_GB=0    # leaves out Game Boy and Game Boy Color (on by default)
make BB_GB_LAYER3D=0         # leaves out layered 3D for Game Boy and Game Boy Color (on by default)
make BB_EXPERIMENTAL_NDS=1   # adds the experimental clean-room Nintendo DS engine as a loadable image (off by default)
```

Give `BANNERTOOL=/path/to/bannertool MAKEROM=/path/to/makerom` when they are not on the path.
Outputs are `build/3ds/BreadBox.{3dsx,elf,cia}`; `make release` and `make cxi VERSION=N` also build a
deterministic executable container. CIA tickets are randomized. `make clean`
cleans the frontend, the shared PS1 core and all generated `build/systems` cores,
bindings and linker fragments. Frontend objects are isolated in
`build/3ds/build-breadbox`. The shared application lives in `app/`, `platform/3ds/`, `include/breadbox/`, `assets/`
and `build/3ds/`; vendored engines live in `core/`, `gba-core/` and
`systems/nes/core/`. `psx3d/vendor/` holds copies of citro2d's and citro3d's private `internal.h`
headers, which the renderer and batching code include.

`apps/breadbox.mk` selects packaging, object directories, the system list and the
version header. `include/breadbox/app_policy.h` supplies compile-time names, SD
roots, title IDs, release URLs and the [game data feed](data-pack.md). On first start, BreadBox
imports compatible settings, memory cards, and save states from
`sdmc:/3ds/PSX3D`; it leaves the original files in place.

BreadBox packages its PNG artwork directly from `apps/breadbox/`; the `cia` rule
writes the hand-made 24 px icon into the SMDH with `tools/art/smdh24.py`.
See [CREDITS](../CREDITS) and `tools/art/CREDITS.md` for artwork provenance.
Legacy placeholder SVGs have been removed; do not regenerate the release PNGs
from old sketches.

## Title versions and packaging

BreadBox has its own version sequence in `apps/breadbox/version.h`
(`BB_VERSION`, `BB_BUILD`; a build script may still pass the old
`-DPSX3D_BUILD=...`, which is accepted). The title number contract is written
once, in `tools/build/title-version.py`:

- Releases 0.9.0 to 0.9.4 kept their published numbers (25615, 25631, 25647,
  25663, 25679). From 0.9.4 on, each patch release is 64 above the previous one:
  0.9.5 = 25743, 0.9.6 = 25807. A hotfix release has a fourth part and must be
  listed in `HOTFIXES` first: 0.9.6.1 = 25808. The 0.9 line holds releases up to 0.9.18; each
  later minor line holds x.y.0 to x.y.15 from its fixed start (0.10.0 = 26639,
  1.0.0 = 32783).
- Test build N under release R installs as R + N (N = 1..63; 1..15 under
  0.9.0-0.9.3) and shows as `R.N`, e.g. 25697 is 0.9.4.18. A test number is any
  number above the last published release that is not a release number, up to
  65422 (2.15.13.63, the last one below the last representable release
  2.15.14); 25744 is 0.9.5.1 and 25809 is 0.9.6.2. A console on a test
  number is not offered the releases at or below it, so only test consoles take
  them. Numbers below 0.9.0 (the Old 3DS's private 16xxx series)
  show as `test build N`.
- `make release` packages only the release number of `BB_VERSION` (CI builds
  it). Every other CIA (`make cia`, `cxi`, `cia-development`) needs
  `VERSION=N`, a test number (`title-version.py check-test`), and stops
  otherwise; `TITLE_VERSION` cannot be given. Get the
  next test number with `title-version.py next-test LAST`: it steps over every
  release number and fails only after 65422. `first-test-from N` moves a counter
  that a new release left behind (or that sits on a release number) up to the
  first usable test number.
- `update-manifest.py` and `update-release-check.py --title-version` accept
  release numbers only. `title-version.py header` generates the portable
  `include/breadbox/title_version.h` encoder/decoder/text (`header --check`
  verifies it). Never downgrade or reuse a stale test number.

Use makerom with `tools/build/makerom-version-fix.patch`, as the container does.
Stock makerom can drop version bits. Packaging parses the resulting TMD and
checks the requested version and the BreadBox title ID. Always run makerom from
the repository root: RSF RomFS paths are relative to that directory.

### Old 3DS memory mode
`make cia` sets the exheader `SystemMode` the Old 3DS reads via `OLD_MEMORY_MODE` (default `80MB`; pass
`OLD_MEMORY_MODE=64MB` for the normal 64 MB fallback). `80MB` grants 80 MiB of application memory on Old 3DS/2DS
at the price of a console restart when the app starts and again when it quits. A New 3DS reads `SystemModeExt`
(`124MB`) and ignores `SystemMode`. The executable is identical for both values: at start-up it reads the memory it
was given (`include/breadbox/heap_split.h`, `platform/3ds/bb_memory_mode.c`). A `.3dsx` always runs in the host's
normal mode.

## Tests and layout

```sh
make host-tests
tools/build/container.sh bash tools/build/ci.sh layout  # build first; requires the qualified public reference
python3 tools/layout/compare.py /path/to/baseline.elf build/3ds/BreadBox.elf
python3 tools/layout/check-pinned.py /path/to/baseline.elf build/3ds/BreadBox.elf build/3ds/build-breadbox
python3 tools/architecture/ownership-guard.py --strict   # shared code owns no system policy
```

### Structure gates and the trunk gate

Four small checks keep the code from drifting. `ci.sh gates` runs the first three (they also
run inside `ci.sh all`); each has a host test in `tests/arch_gates/`. Every stored number is a plain
file in `tools/architecture/` that may only go down: after you shrink something, run the script
with `--update` to lock it in. `--update` refuses to raise a number or add an entry. `--list`
prints what is counted.

- **Size gate** (`size-gate.py`): first-party C files stay at or under 1,500 lines and functions
  at or under 150. An `.inc` file counts into the file that includes it. Today's offenders are
  frozen in `size-exceptions.json`. It fails when one grows, when a new one appears, and when a
  listed one no longer offends (delete it with `--update`). Vendored trees are not scanned.
- **Source-text ratchet** (`test-text-ratchet.py`): counts the Python tests that read a production
  source file and then slice or search its text (`.index(`, `.count(`, a `[a:b]` slice). The count
  (`text-ratchet.count`) must not rise; write a new test against the real code instead.
- **UI_METRIC ratchet** (`ui-metric-ratchet.py`): counts uses of numbered `UI_METRIC_<n>` names
  (`ui-metric.count`, now 0). The numbered names are gone; use a named style token instead.
- **Trunk gate** (`tools/build/trunk-gate.sh`): runs the fixed `ci.sh all` command in the
  pinned container on a clean commit. Schema-2 receipts in the gitignored
  `.trunk-gate.jsonl` record the exact command, commit/tree, toolchain-lock hash,
  source epoch, UTC start/end, host suite counts, required phases/layout result
  and ELF/CXI/identity hashes. Missing or incomplete outputs fail the run.
  HEAD, tree and cleanliness are checked again after execution. `--inside-container`
  runs the same fixed CI command in an already-pinned container; it still checks
  the installed toolchain. `TRUNK_GATE_CI` creates **test receipts only**, which
  cannot authorize a merge even if the replacement exits successfully.
  `--check <sha>` verifies the newest receipt across worktrees, including later
  failures, against that commit's tree/toolchain/epoch and required results.
  Old-format green lines remain historical evidence only for commits already on
  `trunk`; they cannot authorize new merges. `merge-to-trunk.sh <branch>` uses
  `--check-for-merge`, requires a clean trunk and a fast-forward, then merges.
  The ledger prevents accidental test-command bypass and stale-green reuse;
  it is a same-user local file, **not tamper-proof proof of execution**. Artifact
  hashes identify the outputs recorded at completion, not their indefinite storage
  or hardware correctness. The public repository's own CI on the pushed commit
  is stronger evidence; protected branch policy must enforce that separately.
- **Rebased merges** (`merge-to-trunk.sh --rebased <branch> [previous]`, maintainers
  only): a branch whose earlier head passed the full gate and that was only
  rebased since may merge without a new full gate when its commits make exactly
  the same changes (context may differ; `tools/build/rebased-merge.py`), its new
  head has a green layout-only receipt (`trunk-gate.sh --layout-only <previous>`:
  a fresh link, the data pins, fixed windows, accepted records, core and pinned
  code and the gap budget; ledger `.layout-gate.jsonl`) relying on that earlier
  head, trunk's last full gate is not red, and at most two such merges already
  wait for one. The merge then runs `$BB_FULL_GATE_QUEUE <new trunk>` to queue a
  full gate and notes trunk as pending in `.trunk-pending.jsonl`; a red full gate
  stops further rebased merges and prints the merges since the last green trunk,
  until a fully gated fix or revert lands.

### Accepted-build baseline

`tools/layout/baseline.json` preserves the original acceptance identity: CIA 2650,
commit `ffbe4132ae9099ef355b7db5703498f31def59a2`, ELF SHA-256
`84e79a1bea4043ce20bae23ea00d5ec50a1bb38f6a24f949326f2ea7334a7656`.
It was installed and checked on Old 3DS; this was not a speed acceptance and its
cold-start library stall was open. No new hardware acceptance is claimed here.

The executable reference is the recorded 0.9.6.1 source.
The record (`public_reference` in `baseline.json`) names those sources by content: one checksum over every tracked file
the program is built from and its mode, whatever commit carries them. `python3 tools/layout/source_id.py` prints it for the files as they
are and says whether they are the recorded program (never with files git does not know beside them; build outputs that
`.gitignore` names are not looked at); with a commit it does the same for that one. Tests, docs and the layout records are not
counted, except the few files the build reads there (`USED`), the link profile `data-pins.json` among them. When the reference has to be built, its sources come from the commit
of this repository's history that has that checksum (a shallow clone may not have it). A release is published as one
commit, so while the tree has the version of the reference (`version`), the recorded sources are its own: a change to the program after the record needs a new
record before the release (`tests/layout_baseline/source_id.py` checks it in a repository of one commit). The 0.9.0 reference before it stays there as `previous_public_reference`.
The lineage of that one, tag `v0.9.0`, commit `39148a3c0e2a84ec82ce4ff95a14e9369c1162bd`: the first link is a recorded maintainer-side check of private artifacts, outside
public CI: qualification first checked the original 2650 ELF against the frozen release
ELF recorded by `qualification_target_elf_sha256`, using every unchanged exact
before/after decision in `accepted-2650.json`. All three gates then compared that
frozen target against the public reconstruction with **no allowances**: sizes,
cache offsets and instruction words match; only same-symbol literal addresses
move. This preserves that lineage without exporting private Git history. Historical human notes are provenance, not required test inputs.
`accepted-changes.json` holds changes relative to the 0.9.6.1 reference. The decisions against 0.9.0
are in `tools/layout/history/`; no check reads them as permission.
Frozen frontend/system lists retain all original names and add surviving functions
from the verified public reference's own objects (`freeze-public.py`). Their
checksums are bound to its metadata; qualification cannot drop an old pin.

From a clean clone of the public revision carrying these verification tools,
run the complete verification with no private files:

```sh
git clone https://github.com/BreadChaser/BreadBox.git
cd BreadBox
tools/build/container.sh env BB_BUILD_JOBS=3 bash tools/build/ci.sh all
```

`ci.sh layout` always runs the reference comparison first. Missing or wrong
references fail; there is no successful skip. By default `reference.py` fetches
the public archive, checks its SHA-256, builds it in
`artifacts/layout-reference/ref`, and verifies every loaded section plus the
address/size/symbol table against the pinned identity digest. Debug directory
paths are excluded. Identity tools and the reference build use `LC_ALL=C`:
GNU nm orders equal-address symbols using locale collation, so the locale must
be fixed too. No private commit resolution or home-directory artifact is
needed. Loaded assertion strings include absolute source paths, so reference
rebuilds use the recorded `/work/artifacts/layout-reference/ref` inside the pinned
container; they do not discard those loaded bytes from the identity. The only reference-source edit replaces the old driver's hardcoded
`-j4` with the requested limit; compiler inputs stay unchanged.

An existing reference is reused only after identity verification. To forbid
fetching/building, set `BASELINE_BUILD_REFERENCE=0`; a missing reference then
fails. `BREADBOX_BASELINE_ELF` supplies a prebuilt **qualified public** reference
and is verified identically. `LAYOUT_REFERENCE_OUT` can relocate an existing
verified cache; rebuilding requires the recorded container path.
`BASELINE_JOBS` defaults to `BB_BUILD_JOBS` (3). The standalone reference check
is `bash tools/build/ci.sh baseline [CANDIDATE.elf]`.

Local and CI builds default to three jobs in `ci.sh`; `BB_BUILD_JOBS=N` overrides
that limit. Direct `make -jN` propagates its jobserver into system-core makes.
The root build records `SOURCE_DATE_EPOCH`. When it changes, only
`core/frontend/main.o` and `build/3ds/build-breadbox/clip.o` are invalidated;
normal make dependencies rebuild their archives and links. Unrelated objects
remain reusable. A host regression inventories every timestamp-macro source,
so a new user must be added to this mapping.
By default a standalone `core-blob.py` uses at most three jobs and half the
available CPUs; `BB_BUILD_JOBS` can explicitly override that limit.
Caches are disposable; `make clean` removes owned core/frontend outputs, while
reference/download/CI artifacts under `artifacts/` remain explicit caches.

The required comparisons are:

- `check-data-pins.py`: absolute addresses of load segments and hot core data,
  and that every fixed layout window fits (below);
- `compare.py`: core regions, symbols and core code words;
- `check-pinned.py`: size, I-cache set and instruction words of pinned frontend
  functions, including the frozen names in `pinned-names.json` and explicit
  absent-symbol explanations in `pinned-missing.json`;
- `check-system-pinned.py`: frame functions and core blobs, including frozen
  system/object names even when a candidate drops a pin row or object.

The GBA and PlayStation build uses spare bytes inside the existing image.
Use `BB_MENU_CODE`, `BB_MENU_CONST` and `BB_MENU_DATA` from
`include/breadbox/cold_code.h` on new menu function and data definitions.
The linker places each input in an existing alignment gap, with the load
addresses, mapped sizes and hot data addresses checked against the measured
layout. Split a large routine or array when it exceeds the largest gap.
Use `BB_LATE_BSS` for zeroed menu state and keep it within the final mapped
page.

### Gap room budget

Every link prints `Menu layout gaps:` with, for code, constants, data and late
zeroed state, the gap room in total, what marked definitions use and what is
free. `tools/layout/gap-budget.json` records the room measured at the base
commit. Feature branches leave the base measurements alone. A branch that takes (or frees) room declares
its draw in a file of its own, `tools/layout/gap-budget.d/<feature>.json`
(bytes taken per kind, for `shipping` and `gb_on`; a file without `gb_on` takes
its shipping draw in the Game Boy build too, since the code is in both). The layout
gate requires the measured free room to equal the base minus every declaration
in the tree (within `tolerance`), prints the table, and says exactly what to
declare when they differ. The draw shows in the branch's diff, and two branches
never edit the same line, so one landing never makes the other re-record.
`python3 tools/layout/gap_budget.py --summary` prints the base, every
declaration and the projected free room; `merge-to-trunk.sh` refuses a merge
whose projected room would cross a fail floor.

The link warns below 96 KiB of text and 4 KiB of read-only room. It fails
below 20,948 B of text, or 8 KiB for Game Boy rapid-input hooks, and below
1 KiB of read-only room. The same floors apply to the release link, which
has far more room: it leaves the development commands out (127,406 B of
text free on 2026-12-15, when the developer build had 37,934 B). When a
floor changes, measure the release link again as well. The text and read-only floors reserve space for
later work in the developer builds and console test packages. The
2026-12-11 links measured up to 9,324 B of text, 908 B of read-only and
272 B of late zeroed room used by hooks; on 2026-12-15 the Game Boy
rapid-input link took 14,804 B of text with folders on (12,256 B at
384e0919d later that day). The bundle release CIA had
151,924 B of text, 5,458 B of read-only and 12,851 B of initialized room
free. Change a floor only after measuring all six links with alarms on:
plain, Game Boy-off console hooks and Game Boy rapid-input hooks, each
with folders off and on.

Initialized and late zeroed room warn below 1 KiB and stop at zero. The
growth test sizes its fixture from the build’s free room (75 % of each
kind, adjustable with `GAP_FILL`), proves the packer and pins under that load,
and checks that the packer refuses an over-full fixture.

Fixed layout windows keep the image stable around unmarked code. Each block of
the GBA and PlayStation build that grows freely (the frontend's code, its
render-to-texture and cold code, the end of the code segment, its constants and
strings, its data and its zeroed variables) ends at the address recorded in
the `windows` table of `tools/layout/data-pins.json`; `tools/build/system-linker.py`
writes these ends into the generated linker profile. Code or data that shrinks
leaves padding, so nothing after it moves (the zeroed variables' padding sits before
the main thread's TLS block, so the TLS symbols stay put too; the layout check
shrinks the zeroed state by 12 KiB and compares every later address). A block that grows past its end
stops the link with the window's name, how many bytes it is over, the input
sections in it from files your branch changed against `trunk`, and its largest
ones. Every link prints the bytes left per window. A 3DS program has exactly
three segments (code, constants, data), so no second code region can take
overflow; the alignment gaps are the room.

### When the link says a window is full

- **Code** (frontend, render, cold or text window): mark the new or grown
  functions `BB_MENU_CODE`, or put `BB_MENU_OBJECT;` once at file scope in a
  file that is all menu code. Split a function that is bigger than the
  largest gap the message names.
- **Constants and strings** (sysconst or rodata window, about 400 bytes free):
  string literals cannot be marked one by one. Put `BB_MENU_OBJECT;` in the
  file: its string literals, tables and other constants are then linked
  unmerged into the gaps. A single large table can also be `BB_MENU_CONST`.
- **Data and zeroed variables** (data or bss window; the zeroed one has no
  room at all): mark initialized variables `BB_MENU_DATA` and zeroed ones
  `BB_LATE_BSS`, which places them after everything pinned, in the rest of
  the image's last page (about 3 KiB, printed as `late_bss`; allocate larger
  buffers). `BB_MENU_OBJECT` does both for a whole file.

`BB_MENU_OBJECT` is refused for a file the linker script places by name (the
pinned per-frame objects).

The layout gate also links the tree with the maintainers' test-hook patches
applied (UI fixture builds, `-DBB_UI_FIXTURES`; the last patch also with Game
Boy on; `tools/build/hooks-link.sh`, which reads `<name>.patch` files from the
directory in `BB_TEST_HOOKS`). Hook code and data are marked for the gap pool
like any menu code, so a change that leaves too little room for them fails
here, before the test packages break. The import, postcard file, cover fetch
and cheat menu objects, and the services that never run inside a game's frame
(library index, old GBA progress import, Share), compile for size in
all builds (`COMPACT_OFILES` in `build/3ds/Makefile`); code a game calls every
frame stays `-O2`. Their unmarked code sits in the frontend window after its
last pinned function, so the bytes it gives up become gap room at the
window's end. Fixture builds also
compile the remote, fixture and tracing objects and the list look (whose
cold drawing code goes to the gaps there) for size. The gap floors
apply to the fixture links too. Without `BB_TEST_HOOKS` (a contributor's
build, GitHub's build) the step prints one line and is skipped.

Hot code that does not live inside a pinned core (the PlayStation GTE ARM
routines and their colour table, the GBA dispatch flush, native translation
reuse, presenter and colour code) is never packed: it sits in fixed blocks
bracketed by `__bb_hot_<block>_start/_end`, and `data-pins.json` `hot` pins
every definition in each block at its measured address and size. New hot code
goes in a `.bb_hot.text.<block>` section with its own placement and pin; a
`.bb_hot` section without one fails the link, and any move fails
`check-data-pins.py` (a change there needs an Old 3DS A/B/A).

The frontend's `PSX3D_COLD` code ends at a fixed address right before the
cores' own cold code (the PlayStation disc reader threads, the GBA backup and
serial helpers), which it can therefore never move; that window has no spare
room, so new cold code is `BB_MENU_CODE`. A `BB_MENU_OBJECT` file moves its
cold code to the gaps too.

Game Boy and NES are on by default, and builds without either (`BB_EXPERIMENTAL_GB=0`, `BB_EXPERIMENTAL_NES=0`) keep the same fixed windows and core pins: each core is an image loaded at run time
(`docs/dev/loadable-core.md`) and its adapter is in the gaps. CI's layout step builds the Game Boy-off configuration too and fails unless
every pin, fixed window and hot block holds and the PlayStation and GBA code words equal the shipping build's
(`tools/layout/gb-report.sh`, `config-report.py --require`). `tools/layout/nes-report.sh` compares the default build against NES-off and NES-only.
Function approvals in `accepted-changes.json` leave the data pins in force.

Words count as relocations only when the value lands inside the same symbol's
extent in both images, or in the same unnamed read-only block (same gap between
the same neighboring symbols, or identical content); an instruction word is
never inside an image section, so it can not pass as a pointer (`hotcode.py`).

**Intentional code changes** (an anim-calm style UI change in a pinned function) are
accepted one function at a time in `tools/layout/accepted-changes.json`, never by
moving the baseline or re-recording names. Print a stub with
`python3 tools/layout/accept-change.py --gate frontend|system|core BASELINE.elf NEW.elf NAME...`
and fill in `reason` and `evidence` (what was reviewed and measured). An entry pins
the exact before/after (size and normalized code fingerprint of the baseline and
the candidate function); it fails when the baseline function is not the recorded
one, when the candidate drifts from the accepted code, or when the function no
longer changes. The page offset stays pinned unless the entry sets
`new_page_offset` with a `page_reason`. PlayStation core records (a core C or core assembly function) require the
original address and size and fingerprint the raw function bytes, with one
normalization: for a function in the reviewed list `OPTED_IN` of
`tools/layout/core_literals.py` (and listed with the same fingerprint in
`core-literal-reference.json`), the recorded data-address slots of its literal
pool are first checked and set back to their recorded words. Each data section's
displacement comes from the section headers (the candidate's start minus the
recorded start), must be whole 4 KiB pages, and every start and end marker of
the core's blocks in that section (below) must have moved by exactly it, so no
core block shifts inside its section or changes size. Only the sections a
recorded slot points into are displaced this way (`.rodata` and `.bss` today);
the other blocks' markers are only required to be defined once, inside their
section. Each slot must equal its recorded word plus
its section's displacement and carry an `R_ARM_ABS32` relocation whose symbol,
taken by its index in the symbol table, is the recorded one: the section's own
symbol (identified by its section index, not its name) or the named symbol,
defined in that section and lying whole inside its bounds. A section-relative
target must lie in exactly one sized symbol, the recorded object at the recorded
offset whole inside the section, or, for an unnamed constant, in no symbol and
hold the recorded bytes. For every name a slot binds (the named relocation
symbol, or the covering object's name), every definition of that name that
starts inside one of the core's blocks, or is absolute, must match the recorded
list exactly. The core's blocks are the six marker pairs of
`build/3ds/core-first.ld` that enclose only the core archive: core constants
(`__psx3d_core_rodata_start` to `_rodata_plain_end`) and tables
(`_tables_start` to `_tables_end`) in `.rodata`, the core strings section
(`_strings_start` to `_rodata_end`), `.data` (`_data_start` to `_data_end`) and
the two `.bss` blocks (`_bss_start` to `_bss_plain_end`, `_bss2_start` to
`_bss_end`); the libraries' data between them is not core. Each definition is
compared by its section, its offset inside that section and its size, an
absolute one by its value and size; a definition added, removed, moved or
resized there fails. Frontend and library statics that share a bound name
(trunk defines `active` several times) lie outside the core's blocks and are
not pinned: they move whenever frontend data grows, and cannot change a slot's
target, which is taken from the relocation's symbol by index and must be the
one recorded object at the word. The one-object rule can refuse a good build
(a symbol from outside the core that overlaps the target counts as a second
object) but never accepts a wrong target. Every other byte is hashed as built. Everything
outside the accepted ranges keeps its comparison.

CI runs the gate in the layout step, with `tools/layout/test-pinned.py` (controls:
instruction/size flips, deleted baseline function, deleted pin row, pointer
look-alike, GBA same-size flips, stale and drifted accepted changes, candidate
re-records).

A hardware baseline may move only after fresh hardware acceptance. Preserve its
build/commit/ELF identity and limitations, qualify its public source recipe, and
review all frozen-name and per-function changes. Never re-record from an
unqualified candidate. `baseline_guard.py` continues to restrict `--record` to
the original accepted hardware ELF; public-source qualification did not grant
permission to erase the existing frozen name contract.

SD game folders and Save Slots are the shipping layout (`BB_NEW_GAME_FOLDERS=1`).
CI runs `host-tests` in the shipping folder-layout profile (with 0.9.5 save migration, import, and recovery suites active). `ci.sh tier1` runs gates, `include-graph`, affected host suites, and always-on save-safety/guard suites for fast branch feedback.

`make host-tests` requires no built ELF or reference download. Real-ELF
baseline negative controls belong to `ci.sh layout`, which always enforces the
reference comparison before its controls and stress builds. `BASELINE_META`
overrides require `BB_LAYOUT_TEST=1` and are for negative controls only.

Host suites need a C compiler, Python, FreeType, libpng, libcurl, zlib, OpenSSL,
ImageMagick, an ARM Linux cross compiler, and qemu-user. They run up to four at a
time by default, or half the available cores if fewer (`HOST_TEST_JOBS=1` runs serially).
Lower the count on memory-limited hosts.
Logs go to
`HOST_TEST_OUT` or a temporary directory; each suite gets its own empty `TMPDIR`
and `XDG_CACHE_HOME` there and never writes to your home folder. Text widths are
measured with the bundled `tests/fonts/DejaVuSans.ttf`, not a system font. Skipped suites fail the gate; provide
missing tools instead of treating skips as passes. Tests use substitutes for SDK and
hardware services and cannot establish real GPU, audio, SD, or suspend behavior.

`gpu-movie-conversion-host` checks PlayStation RGB24 movie conversion natively.
`gpu-movie-conversion-arm` runs the same check for ARMv6K under QEMU and compares
the decoder's assembly (`core/libpcsxcore/mdec_arm.S`: inverse transform and
24-bit colour) with the C versions. Both suites are
required in CI. On a developer machine without ARM tools, explicitly select
`bash tools/build/host-tests.sh gpu-movie-conversion-host` for the native suite
alone. The ARM suite uses `ARM_TEST_CC` and `ARM_TEST_QEMU` when set.

`gpu-movie-uploads` runs `systems/ps1/movie.c` against a small model of the GPU
renderer with random uploads, drawing, copies and display flips. A 24-bit
picture is shown from software VRAM, so while a movie runs its uploads wait and
reach the renderer's copy of VRAM only before something uses it, black bars
beside the picture go into software VRAM, and a picture nothing changed is not
converted again. `vram-rows` compares `systems/ps1/vram_rows.c`, which copies the
middle rows of a transfer to VRAM in one block, with gpulib's row by row way.
`gpu-movie-session` runs both with the real gpulib and GPU renderer, linked like
the product: frame skip, two games in one process, settings changes, the drawing
thread, a movie's end under the pause menu. `gldbg=536870912` turns both files
off for a comparison.

The executable settings contract in [settings.md](settings.md) is consumed by
the build and menu tests. Presets are validated by `tools/presets/check.py` and
versioned under `assets/romfs/presets`; defaults history and evidence pins must
remain consistent.

`ps1-messages` runs the PS1 core notice router and both libretro message callbacks:
routine BIOS and enabled-hack notices go to the diagnostic log, while actionable
warnings and game feedback still reach the OSD.

`chd-read` runs the production CHD sector/subchannel readers, ISO adapters and
read-ahead cache with injected read/decode failures. It also builds truncated and
corrupt compressed synthetic CHDs and reads them through vendored libchdr with
libretro VFS and miniz. It checks failure propagation, cache invalidation and
recovery without game data.

`ps1-pad` sends pad-library byte sequences to the core's pad code (with `ps1_pad.h`) and checks the
ID a game reads (0x41 digital, 0x73 analog): a probed pad stays digital until the
game or the player picks analog, and state loads keep the chosen mode.

Old 3DS speed depends on code and data addresses. Keep `core-first.ld`, core
archive/library order, core string isolation, the pinned frontend, and
`NDRC_LAYOUT_PAD=3492` for the current core body. Layout checks compare core
instructions and addresses, and verify frontend cache offsets. A new core or
library must not be inserted ahead of those protected regions. Intentional
core changes require an explained address comparison and renewed hardware
qualification.

Menu-only changes need builds, affected host tests, layout checks, and silent
emulator screenshots. Per-frame frontend changes add representative correctness
checks; renderer or dynarec changes need full scene/HLE gates. Speed claims
require Old 3DS A/B/A measurements using the 13-heavy-scene mean, with individual
regressions investigated. Simulator timing is not hardware FPS.

The opt-in [remote developer interface](dev/dev-control.md) and
[recording tools](dev/dev-control.md#recording-and-exact-replay) support controlled tests. Never publish private
tokens or game/BIOS files. Keep generated evidence, plans, and internal reports
outside this repository. CI builds BreadBox and runs host and layout checks.
