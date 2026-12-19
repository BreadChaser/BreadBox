# Route-Level Power-Cut & I/O Error Acceptance Sweep (`tests/route_sweep`)

Deterministic, POSIX host acceptance test that drives BreadBox's real production save-routing and generation-transaction code (`bb_nes_progress_route`, `bb_nes_earlier_saves`, `gba_saveid_open`, `gba_saveid_plan_path`, `gba_saveid_move_path`, `gba_saveid_earlier_saves`, and the real `systems/gb/sys_gb.c` `bb_system_gb.shell` adapter) through two acceptance fault dimensions:

1. **Power cuts (`S5`–`S9`, 17 scenarios):** kills the process with `_exit(42)` before every mutating filesystem call `k = 1..K` (M1 in `--quick`, M1+M2 dir-op drops + open-file tears in `--full`), then restarts cleanly in both orders under invariants **I1–I5**.
2. **I/O error injection (`E1`–`E4`, 5 scenarios):** wraps read-side (`open`/`fopen`, `read`/`fread`/`ferror`, `stat`/`lstat`, `opendir`/`readdir`/`closedir`) and write-side POSIX calls on `sdmc:`, injecting transient `EIO` (`EIO-once`), persistent `EIO` (`EIO-persist`), and `ENOSPC` on writes at each ordinal `k`, verifying invariants **IE1–IE4** and then a clean restart under **I1–I5**.

An additional **exploratory** two-owner two-cut dimension (`T1`–`T3`) is included in the binary for on-demand testing, excluded from `--quick` and the default `--full` acceptance set.

## Running

```bash
# Quick acceptance set: 22 scenarios (S5-S9 M1 + E1-E4 IO-QUICK, ~78s wall / 70s run)
bash tests/route_sweep/run.sh --quick

# Full acceptance set: 22 scenarios (S5-S9 M1+M2 + E1-E4 IO-FULL)
bash tests/route_sweep/run.sh --full

# Targeted or sharded runs (run scenarios, dimensions, or cut ranges in parallel)
bash tests/route_sweep/run.sh --quick --cuts-only --scenario S1,S2 --keep-going
bash tests/route_sweep/run.sh --full --ioerr-only --scenario E4 --cut-from 1 --cut-to 500 --keep-going

# Exploratory two-owner two-cut sweep (opt-in only; excluded from --quick and --full acceptance runs)
bash tests/route_sweep/run.sh --quick --twocut-only --keep-going
bash tests/route_sweep/run.sh --full --twocut-only --keep-going

# Parallel per-scenario sharding (keep each shard's TMPDIR off /tmp)
printf '%s\n' S5 S1 S2 S3a S3b S4a S4b S4c-bak S4c-tmp S4d S4e S4f S6a S6b S7 S8 S9 E1 E2 E3a E3b E4 \
  | xargs -P 4 -I{} bash -c 'mkdir -p "$PWD/out/t-{}" && TMPDIR="$PWD/out/t-{}" bash tests/route_sweep/run.sh --full --scenario "{}" --keep-going > "$PWD/out/{}.log" 2>&1; rm -rf "$PWD/out/t-{}"'
```

Temporary card trees are placed under `TMPDIR` when it points off `/tmp`, or `${XDG_CACHE_HOME:-$HOME/.cache}/bb-route-sweep` otherwise (never tmpfs `/tmp`). Every in-game save is located through `bbp_path(..., BBP_BATTERY, ...)` / `tests/common/save_name.h` (and `bbp_path(..., BBP_RTC, ...)` for RTC) and identified by its `"BBRSWP1\0"` byte payload (`game_tag`, `version`, length, CRC32) rather than by filename. Pass `--asan` to compile with AddressSanitizer + UndefinedBehaviorSanitizer.

## Invariants Checked

### Power-Cut & Clean-Restart Invariants (`I1`–`I5`)

- **I1 (No byte loss):** Every byte version that existed before the cut survives intact either in its game's settled live folder, in its owner's `Backups/.../Whole` (verified by manifest), or in the untouched loose location.
- **I2 (No cross-game mixing):** No folder attributed to game `A` holds a payload written for `B` (or vice versa), and no foreign folder or `game.id` lands inside another game's `Backups/` or `Set aside/`.
- **I3 (Every game has a working way out):** Each game either launches cleanly into a settled folder with its own intact battery, or holds with a real working way out (choosing Back leaves the card clean; choosing every offered earlier copy restores it and the subsequent relaunch succeeds with the game's own battery), or legitimately refuses a foreign folder (`BBG_FOREIGN`).
- **I4 (Keep never mutates released layout):** During any `Keep` operation (and its restart recovery), the released loose tree (`saves/` and `states/`) is byte-for-byte unchanged.
- **I5 (No collateral damage):** Operating on game `B` never modifies, moves, or deletes game `A`'s settled live folder or foreign `-build` directory.

### I/O Error Injection Invariants (`IE1`–`IE4`)

- **IE1 (Never launch blank or older on error):** A game whose saves exist never launches into `BBP_ROUTE_NEW` with a missing, empty, or foreign/older battery because of a read or write error; it either launches with its own intact bytes or refuses/holds cleanly.
- **IE2 (No post-commit writable legacy fallback):** Once commit `C` has produced a `-next` transaction or live folder on disk, an error never falls back to writable `BBP_ROUTE_LEGACY`.
- **IE3 (Fail closed on ownership-record read errors):** After a read error hits an ownership or transaction record (`.rom-owner`, `.owner`, `game.id`, `moved.id`, `.gen.unsettled`, or system directory listing), nothing is published, renamed, rewritten, or claimed (uncommitted `-build` / `.owner.claim` rollback cleanup excluded).
- **IE4 (No false "taken" notice):** No `BBM_NOTICE_OLD_SAVE_TAKEN` notice is shown unless another owner actually holds the shared loose bytes.
- **Clean restart:** After every faulted launch, a clean restart (no injected error) in every order must satisfy full **I1–I5**.

## Acceptance Scenarios (22)

### Power-Cut Scenarios (`S5`–`S9`, 17 scenarios)

| ID | What it exercises |
|---|---|
| `S5` | Solo NES lifecycle: first move, `Keep`, `Use older`, `Earlier saves` restore |
| `S1` | Two NES games sharing display title `"Twin Star"` and colliding tag `"TWIN-0001"` (distinct SHA-256 owners), interleaved in both restart orders (`A-then-B` and `B-then-A`) |
| `S2` | Two NES games sharing a 32-bit cartridge key (`NES-CART-DEADBEEF`) and display title `"Twin Cart"` with one shared loose battery |
| `S3a` | GBA revision B replacing revision A at the same ROM path (launch route: first move, `Keep`, `Use older`, post-cut Rev A vs Rev B restart) |
| `S3b` | GBA revision B replacing revision A through batch (`plan_scope` / `plan_path` / `move_path`) followed by launch adoption |
| `S4a` | Torn 3-byte `game.id` in a `-next` dir alongside an intact settled live folder and two verified `Whole` backups (tests Back + both offered earlier copies) |
| `S4b` | Corrupt `moved.id` in a settled live folder + verified `Whole` backup -> `Earlier saves` -> relaunch |
| `S4c-bak` | GBA `.rom-owner` present only as `.bak` when Rev B replaces Rev A (batch + launch) |
| `S4c-tmp` | GBA `.rom-owner` present only as `.tmp` when Rev B replaces Rev A (batch + launch) |
| `S4d` | Foreign `-build` directory colliding on 64-bit `g->owner` alongside settled game `A` |
| `S4e` | Receipt pre-image `.o-` alone (no primary, no stage) + verified `Whole` -> `Earlier saves` -> relaunch |
| `S4f` | Real Game Boy adapter (`systems/gb/sys_gb.c` `bb_system_gb.shell`) batch move + `Keep` while game `A` holds an active session lease |
| `S6a` | Occupied recorded live name with two verified `Whole` backups: re-home restores under fresh numbered name (`BBM_PICK_HOLD_NAME_USED`), foreign folder untouched |
| `S6b` | Occupied recorded live name with no verified backup: holds cleanly (`BBM_PICK_HOLD_NAME_USED`, `offered=0`), foreign folder untouched |
| `S7` | Game-named save: hand-dropped second `.sav` ignored and reported once (`BBM_NOTICE_OTHER_SAVE`), first-publication manifest matches tree, `Use older` swap with extra `.sav` |
| `S8` | GBA titles `"Battery"` and `"Super Battery"` with loose save + RTC: verifies `bbp_rtc_path` matches `bbp_path(BBP_RTC)` and moved RTC bytes remain intact |
| `S9` | Quit while deferred save writer is busy (`bb_save_background_idle() == false`), then writer finishes and Settings -> `Earlier saves` runs (verifies session lease release) |

### I/O Error Injection Scenarios (`E1`–`E4`, 5 scenarios)

| ID | What it exercises |
|---|---|
| `E1` | NES first move under `EIO-once`, `EIO-persist`, and `ENOSPC` (catches post-`C` fallback to writable `BBP_ROUTE_LEGACY`) |
| `E2` | NES shared-key cartridge with loose `.owner = A` and pending sibling `-build` under `EIO-once`, `EIO-persist`, and `ENOSPC` (catches `EIO` on `-build/game.id` -> false `"taken"` / blank launch) |
| `E3a` | GBA Rev A -> Rev B revision adoption under `EIO-once`, `EIO-persist`, and `ENOSPC` (catches `.rom-owner` `EIO` -> blank Rev B publish and `.owner` claim) |
| `E3b` | GBA 0.9.4 name-keyed loose save under `EIO-once`, `EIO-persist`, and `ENOSPC` (catches `.rom-owner` `EIO` -> skipping 0.9.4 save and publishing blank folder) |
| `E4` | NES settled `Use older` generation swap under `EIO-once`, `EIO-persist`, and `ENOSPC` (catches `ENOSPC` on `R2` launching `BBP_ROUTE_NEW` into missing live folder) |

### Exploratory Scenarios (`T1`–`T3`, Opt-In Only)

Two-owner two-cut scenarios (`--twocut-only` or `--scenario T1,T2,T3`; excluded from `--quick` and `--full` acceptance runs). Owner `A` is cut at ordinal `i`, owner `B` runs and is cut at `j` (every commit boundary of `B`: before claim, before `C`, after `C`, after `R1`, after `R2`, plus deterministic xorshift64 random picks with `seed=0xb845db01`), then clean restart runs in both orders under **I1–I5**:

| ID | What it exercises (exploratory) |
|---|---|
| `T1` | Two-cut `S1` (NES colliding display title/tag) |
| `T2` | Two-cut `S2` (NES shared 32-bit key; reproduces pure M1 two-cut false `"taken"` when A claims `.owner` before `C` and B cuts around `C`) |
| `T3` | Two-cut `S3` (GBA Rev A -> Rev B at same ROM path; reaches `adopt_folder_revision` adopting Rev B's blank folder over Rev A's loose save) |

## Sweep Results on `93488ce4b`

- **Acceptance `--quick` (22 scenarios, M1 + `IO-QUICK`):** `3,757` cases, `1` violation (`21/22` green; only `E4` `ENOSPC k=1752`).
- **Acceptance `--full` (22 scenarios, M1+M2 + `IO-FULL`, sharded across 3 workers, `-O2 -D_FORTIFY_SOURCE=2 -Wall -Wextra -Werror`):** `35,146` cases in **731s wall**, **`1` violation** (`21/22` green: all 17 M1+M2 power-cut scenarios `21,601/0`, including `S3a` cut `68`, `S8`, and `S9`; `E1`, `E2`, `E3a`, `E3b` `9,685/0`; only `E4` `ENOSPC k=1752` remains red).

| Scenario | `--quick` Cases / Viol | `--full` Cases / Viol | Outcome on `93488ce4b` |
|---|---:|---:|---|
| `S5` | 186 / 0 | 1,402 / 0 | PASS |
| `S1` | 471 / 0 | 3,529 / 0 | PASS |
| `S2` | 439 / 0 | 3,291 / 0 | PASS |
| `S3a` | 431 / 0 | 3,009 / 0 | PASS (cut `68` fixed) |
| `S3b` | 277 / 0 | 1,925 / 0 | PASS |
| `S4a` | 60 / 0 | 406 / 0 | PASS |
| `S4b` | 77 / 0 | 558 / 0 | PASS |
| `S4c-bak` | 145 / 0 | 967 / 0 | PASS |
| `S4c-tmp` | 149 / 0 | 983 / 0 | PASS |
| `S4d` | 5 / 0 | 6 / 0 | PASS (`.save_name = "Owner B"`) |
| `S4e` | 77 / 0 | 558 / 0 | PASS |
| `S4f` | 64 / 0 | 429 / 0 | PASS |
| `S6a` | 129 / 0 | 923 / 0 | PASS |
| `S6b` | 9 / 0 | 11 / 0 | PASS |
| `S7` | 114 / 0 | 879 / 0 | PASS |
| `S8` | 301 / 0 | 2,271 / 0 | PASS (was 2,191 viol on `45dbe1fb6`) |
| `S9` | 60 / 0 | 454 / 0 | PASS (was 6 viol on `45dbe1fb6`) |
| `E1` | 105 / 0 | 1,913 / 0 | PASS (was 150 viol on `45dbe1fb6`) |
| `E2` | 204 / 0 | 3,938 / 0 | PASS (was 886 viol on `45dbe1fb6`) |
| `E3a` | 222 / 0 | 3,380 / 0 | PASS (was 9 viol on `45dbe1fb6`) |
| `E3b` | 115 / 0 | 454 / 0 | PASS (was 57 viol on `45dbe1fb6`) |
| `E4` | 117 / 1 | 3,860 / 1 | **FAIL (`IE1`):** `ENOSPC` at `k=1752` (`R2` rename after `R1` returns `BBP_ROUTE_NEW` into missing live folder) |

## Prior Sweep Results on `45dbe1fb6`

- **Acceptance `--quick` (22 scenarios, M1 + `IO-QUICK`):** `3,633` cases in **77.7s wall (70.4s run)**, `471` violations (all new bugs below; original 15 scenarios `0` violations).
- **Acceptance `--full` (22 scenarios, M1+M2 + `IO-FULL`, sharded across 3 workers, `-O2 -D_FORTIFY_SOURCE=2 -Wall -Wextra -Werror`):** `31,749` cases in **319s wall** (`33,863` cases in **337s wall** including exploratory `T1`–`T3`), `3,301` acceptance violations (`1` known open `S3a cut 68` + `3,300` new across `S8`, `S9`, `E1`–`E4`).

| Scenario | `--quick` Cases / Viol | `--full` Cases / Viol | Breakdown on `45dbe1fb6` |
|---|---:|---:|---|
| `S5` | 186 / 0 | 1,402 / 0 | PASS |
| `S1` | 471 / 0 | 3,529 / 0 | PASS |
| `S2` | 439 / 0 | 3,291 / 0 | PASS |
| `S3a` | 421 / 0 | 2,969 / 1 | Known open: `I3` cut `68` (`tear=zero`, `B-then-A`: weak 752-byte zeroed `.rom-owner.tmp`) |
| `S3b` | 267 / 0 | 1,885 / 0 | PASS |
| `S4a` | 60 / 0 | 406 / 0 | PASS |
| `S4b` | 77 / 0 | 558 / 0 | PASS |
| `S4c-bak` | 145 / 0 | 967 / 0 | PASS |
| `S4c-tmp` | 149 / 0 | 983 / 0 | PASS |
| `S4d` | 5 / 0 | 6 / 0 | PASS |
| `S4e` | 77 / 0 | 558 / 0 | PASS |
| `S4f` | 64 / 0 | 429 / 0 | PASS |
| `S6a` | 129 / 0 | 923 / 0 | PASS |
| `S6b` | 9 / 0 | 11 / 0 | PASS |
| `S7` | 114 / 0 | 879 / 0 | PASS |
| `S8` | 281 / 281 | 2,191 / 2,191 | **NEW (`EXTRA`):** `bbp_rtc_path` returns `Clock.rtc`/`Super Clock.rtc` instead of `Battery.rtc`/`Super Battery.rtc` |
| `S9` | 5 / 5 | 6 / 6 | **NEW (`EXTRA`):** `bbp_session_end` leaks `launch_mem->lease` when deferred writer is busy -> `Earlier saves` returns `-1` |
| `E1` | 108 / 19 | 1,897 / 150 | **NEW (`IE2`):** `EIO-once` (142) & `ENOSPC` (8) post-`C` fall back to writable `BBP_ROUTE_LEGACY` |
| `E2` | 175 / 125 | 1,220 / 886 | **NEW (`IE4`/`I3`):** `EIO` on `-build/game.id` (`IE4`: 28) & sibling `-build` (`I3`: 858) trigger false `"taken"` & blank launch |
| `E3a` | 219 / 3 | 3,315 / 9 | **NEW (`IE1`/`IE3`):** `.rom-owner` `EIO` launches blank Rev B (`IE1`: 6) and claims `.owner` (`IE3`: 3) |
| `E3b` | 115 / 37 | 446 / 57 | **NEW (`IE1`/`IE3`):** `.rom-owner` `EIO` skips 0.9.4 save, publishes blank (`IE1`: 24) & writes `.rom-owner` (`IE3`: 33) |
| `E4` | 117 / 1 | 3,878 / 1 | **NEW (`IE1`):** `ENOSPC` on `R2` rename after `R1` returns `BBP_ROUTE_NEW` into missing live folder (`has=0`) |
| `T1` *(exploratory)* | 150 / 0 | 732 / 0 | PASS (`boundaries=244 random=122 seed=0xb845db01`) |
| `T2` *(exploratory)* | 136 / 9 | 692 / 29 | **NEW (`EXTRA`):** `i=42..53` `A-then-B` false `BBM_NOTICE_OLD_SAVE_TAKEN` (`boundaries=224 random=122 seed=0xb845db01`) |
| `T3` *(exploratory)* | 88 / 0 | 690 / 5 | **NEW (`I3`):** `i=13,22,26,32,34 j=58..61` `B-then-A` adopts blank Rev B over Rev A loose save (`boundaries=207 random=138 seed=0xb845db01`) |

## Earlier M1+M2 Baseline (`f38a3deef`)

16,319 cases across all 12 scenarios in 152s wall time (2 parallel workers, `-O2`):

| Scenario | Cases | Violations | Failure Cut Ranges & Invariants |
|---|---:|---:|---|
| `S5` | 1,398 | 0 | PASS |
| `S1` | 3,521 | 0 | PASS |
| `S2` | 3,283 | 12 | `I2`: cuts `44..48` (`B-then-A` shared-key theft post-`C`, incl. M2 R2-drop) |
| `S3a` | 2,969 | 592 | `I3`: cuts `68`, `70..78`, `87..128`, `193..210` (GBA `adopt_folder_revision` unprompted `BBM_SYNC_ASK`) |
| `S3b` | 1,885 | 183 | `I3`: cut `63` (M2 zero-torn `.rom-owner.tmp`), cuts `116..133` (`I3` + `EXTRA`, post-`C` pre-`.rom-owner` launch block) |
| `S4a` | 402 | 0 | PASS (`held_cleared=325`, `back=325`, `picks=650`) |
| `S4b` | 450 | 450 | `I3`: cuts `0..58` (`restore_from` carries corrupt live `moved.id`) |
| `S4c-bak` | 703 | 480 | `I3`: cuts `0..54` (GBA batch misses `.rom-owner.bak`, launches Rev B blank) |
| `S4c-tmp` | 719 | 496 | `I3`: cuts `0..56` (GBA batch misses `.rom-owner.tmp`, launches Rev B blank) |
| `S4d` | 6 | 0 | PASS (`refused_foreign=6`) |
| `S4e` | 554 | 0 | PASS (`held_cleared=405`, `back=405`, `picks=405`) |
| `S4f` | 429 | 429 | `EXTRA`: cuts `0..63` (`sys_gb.c` `move_path` omits `batch=true`, drops active lease & leaks GB lease) |

## Teeth Proof

### Historical Commits

| Commit | Scenario | Expected / Observed Failure | Outcome at `45dbe1fb6` |
|---|---|---|---|
| `36badc4ea` | `S1` | **FAIL** (9/469): `cuts 44..46` I3; `cuts 113..115` & `167..169` (`B-then-A`) I2 parks B's live folder into A's `Set aside/` | Fixed (0/3,529) |
| `36badc4ea` | `S2` | **FAIL** (3/437): `cuts 44..46` (`B-then-A`) I2 B steals A's loose battery | Fixed (0/3,291) |
| `e9cb07040` | `S2` | **FAIL** (3/437): `cuts 44..46` (`B-then-A`) I2 shared-key NES theft after `C` | Fixed at `dd4767ec5` (0/3,291) |
| `e9cb07040` | `S4a` | **FAIL** (`cut=0`): hold-restore parks intact live folder before refusing torn `-next` | Fixed at `01c9ac37e` (0/406) |
| `e9cb07040` | `S4b` | **FAIL** (59/59): `restore_from` carries corrupt `moved.id` verbatim, stranding relaunch | Fixed at `83d3e1ff1` (0/558) |
| `e9cb07040` | `S4c-bak` / `S4c-tmp` | **FAIL** (76/109, 80/113): GBA batch misses `.bak`/`.tmp` `.rom-owner`, launches Rev B blank | Fixed at `478bbe079` + `2db1e43be` (0/967, 0/983) |
| `e9cb07040` | `S4d` | **FAIL** (11/11): I2 parks foreign colliding `-build` into A's `Set aside/` | Fixed at `01c9ac37e` + `b6a2275fa` (0/6) |
| `e9cb07040` | `S4f` | **FAIL** (64/64): `sys_gb.c` `move_path` omits `batch=true`, drops active lease & leaks GB lease | Fixed at `26f1d0d39` (0/429) |
| `63c35ddd5` | `S7` | **FAIL** (5/839): `cuts 0, 102..103` `Use older` with hand-dropped extra `.sav` fails `names_match` in `R2 verify_whole` | Fixed at `45dbe1fb6` (0/879) |

### Deliberate Single-Invariant Breaks on `f38a3deef`

Each mutation was applied in isolation to a scratch copy of `f38a3deef` and verified to trip the targeted invariant:

| Invariant | Single-Line Mutation | Catching Scenario & Cut |
|---|---|---|
| **I1** | Unlink displaced `v1` from `Whole` after `BBG_KIND_RESTORE` step `S` | `S2 cut=0` (`I1: game A version v1 missing`) |
| **I2** | Bypass `name_free`, `strong_match`, and `name_occupied_by_other` | `S1 cut=113 B-then-A` (`I2: cross-game contamination`) |
| **I3** | Force `bbg_recover_find` to return `BBG_FAILED` when `-next` exists | `S5 cut=40` (`I3: game A stranded`) |
| **I4** | Create `saves/keep-leak.tmp` during `Keep` | `S5 cut=62` (`I4: released tree mutated during Keep`) |
| **I5** | Have game B's publish rename game A's settled folder to `.moved-a` | `S1 cut=170 A-then-B` (`I5: A's settled folder modified`) |

## Finding Coverage Matrix

One row per finding across the audits (`45dbe1fb6`, `63c35ddd5`, `e9cb07040` A/B, `36badc4ea`, `02738eeb`, `2b1a134e`):

| Audit | Finding | Covered By | Notes |
|---|---|---|---|
| `45dbe1fb6` | GBA `EIO` reading `.rom-owner` launches Rev B blank and abandons Rev A | `E3a` (`IE1`, `IE3`) | Failed at `45dbe1fb6` (`9/3,315`); fixed at `93488ce4b` (`0/3,380`) |
| `45dbe1fb6` | GBA `EIO` reading `.rom-owner` skips 0.9.4 name-keyed save and launches blank | `E3b` (`IE1`, `IE3`) | Failed at `45dbe1fb6` (`57/446`); fixed at `93488ce4b` (`0/454`) |
| `45dbe1fb6` | NES `bbp_tag_moved_by_other` `EIO` on `-build/game.id` -> false `"taken"` / blank launch | `E2` (`IE4`, `I3`) | Failed at `45dbe1fb6` (`886/1,220`); fixed at `93488ce4b` (`0/3,938`) |
| `45dbe1fb6` | NES pure M1 two-cut false `"taken"` on sibling clean `-next` | `T2` *(exploratory)* | Excluded from acceptance set |
| `45dbe1fb6` | `bbp_rtc_path` guesses `Clock.rtc` for `"Battery"` / `"Super Battery"` titles | `S8` (`EXTRA`) | Failed at `45dbe1fb6` (`2,191/2,191`); fixed at `93488ce4b` (`0/2,271`) |
| `45dbe1fb6` | First-move failure after commit `C` falls back to writable `BBP_ROUTE_LEGACY` | `E1` (`IE2`) | Failed at `45dbe1fb6` (`150/1,897`); fixed at `93488ce4b` (`0/1,913`) |
| `45dbe1fb6` | Deferred save writer lease leak permanently blocks `Earlier saves` after quit | `S9` (`EXTRA`) | Failed at `45dbe1fb6` (`6/6`); fixed at `93488ce4b` (`0/454`) |
| `45dbe1fb6` | `Use older` `ENOSPC` on `R2` rename after `R1` launches `BBP_ROUTE_NEW` into missing live folder | `E4` (`IE1`) | Still fails at `93488ce4b` (`1/3,860`, `k=1752`, `route_found` `BBM_SYNC_NO_SPACE`) |
| `45dbe1fb6` | GBA `adopt_folder_revision` adopts blank Rev B folder over Rev A's own loose save | `T3` *(exploratory)* | Fails at `45dbe1fb6` (`5/690` full) |
| `e9cb07040` (A) | NES shared-key first move cut after `C` lets B steal A's loose saves and blocks A | `S2` (`cuts 44..46`, `B-then-A`) | Fixed at `dd4767ec5` |
| `e9cb07040` (A) | GBA batch skips valid `.rom-owner.bak`/`.tmp` on primary-only cache miss | `S4c-bak`, `S4c-tmp` | Fixed at `478bbe079` + `2db1e43be` |
| `e9cb07040` (A/B) | Rule 2 bypassed on foreign `-build` colliding on 64-bit `g->owner` | `S4d` | Fixed at `01c9ac37e` + `b6a2275fa` |
| `e9cb07040` (A/B) | Hold-restore parks intact live folder before refusing torn `-next` aside | `S4a` | Fixed at `01c9ac37e` |
| `e9cb07040` (A) | Restoring `Whole` over corrupt live `moved.id` carries corrupt receipt verbatim | `S4b` | Fixed at `83d3e1ff1` |
| `e9cb07040` (A) | Game Boy `move_path` omits `batch=true`, drops active lease and leaks GB lease | `S4f` | Fixed at `26f1d0d39` |
| `e9cb07040` (A) | Rule 1 concurrent publication race (`bbp_publish_game_folder` aborts on `BBG_FOREIGN`) | Not covered | Needs multi-thread race harness (see below) |
| `e9cb07040` (A) | Recorded live name occupied by another game gets no working hold/way out | `S6a`, `S6b`, `S1`, `S2` | `S6a` verifies re-home to fresh numbered name (`BBM_PICK_HOLD_NAME_USED`); `S6b` verifies no-backup hold |
| `63c35ddd5` | Game-named save: hand-dropped extra `.sav` ignored & reported, swap survives extra `.sav`, manifest matches tree | `S7` | Fixed at `45dbe1fb6` (0/879) |
| `e9cb07040` (A/B) | `tests/owner_state/check.sh` scans only 18 hardcoded host objects | Not covered | Static `nm` gate in `tests/owner_state/` |
| `e9cb07040` (A) | Minor `M first` / settings / hold-restore edge cases | `S4e`, `S5` | Pre-image `.o-` hold & single-file receipt recovery |
| `36badc4ea` | Hold-restore parks another NES game's live folder into A's `Set aside/` | `S1` (`cuts 113..115`, `167..169`) | Fixed (0/3,529) |
| `36badc4ea` | GBA revision adoption bypasses committed recovery and can start blank after M1 cut | `S3a`, `S3b` | `S3b` fixed; `S3a cut 68` remains open |
| `36badc4ea` | Unreadable `Whole` manifest makes a missing game look new | Not covered | Requires corrupt-manifest + missing-live fixture |
| `36badc4ea` | First GBA launch cut while `.rom-owner.tmp` is written strands relaunch | `S3a` (`Op1` cuts), `S3b` (`Op3` cuts) | Exercised across every `.rom-owner` write cut |
| `36badc4ea` | Settled folder with receipt `.o-` alone is held by file recovery | `S4e` | Verified Back + restore + relaunch across all cuts |
| `36badc4ea` | Earlier saves row hidden in 3DS game-settings UI when held | Not covered | 3DS UI (`app/ui/settings_ui.c`), not linked on host |
| `36badc4ea` | Cut after initial NES move before loose claim leaves receipt unmatched | `S5`, `S1`, `S2` (`Op1` cuts) | Verified on solo, colliding-title, and shared-key NES |
| `02738eeb` (#1) | Successful hold-restore immediately launches loose copy under `(2)` | `S4a`, `S4e`, `S5` (`Earlier saves` cuts) | Tested via hold-restore + immediate relaunch |
| `02738eeb` (#2) | Batch installs same owner's game twice after recovery via stale cache | `S3b`, `S4c-bak`, `S4c-tmp` | Uses `plan_scope(true)` + `plan_path` + `move_path` |
| `02738eeb` (#3) | Earlier saves UI unreachable after normal switch | Not covered | 3DS game menu UI wiring |
| `02738eeb` (#4) | Route vs transaction engine disagree on hold-restore preconditions | `S4a`, `S4e` | Exercises route hold -> `bbg_hold_restore` end-to-end |
| `02738eeb` (#5) | Resync shared question memory across jobs & batch dropping session lease | `S4f` (batch lease half) | Concurrent question memory needs multi-thread runner |
| `02738eeb` (#6) | Keep causes writes in released layout after shared route returns | `S5`, `S1`, `S3a`, `S4f` (I4 check) | Byte-for-byte released-tree snapshot check during Keep |
| `02738eeb` (#7) | Unreadable-old notice hides usable candidate, repeats, or skips | Not covered | Corrupt loose candidate + card notice counter |
| `02738eeb` (#8) | Shared battery ring generation proof in unsealed remote launch | Not covered | `bb_save.c` ring / remote-launch path |
| `2b1a134e` (#1) | Committed Keep strands game indefinitely (M1) | `S5`, `S1`, `S3a`, `S4f` (`Op2:Keep` cuts) | Every M1/M2 cut across Keep verified |
| `2b1a134e` (#2) | Choosing empty older copy publishes undiscoverable game | `S5`, `S1`, `S3a` (`Use older` cuts) | Every `Use older` cut + relaunch verified |
| `2b1a134e` (#3) | Answer applied to loose snapshot edited while card is open | Not covered | Requires concurrent mutation inside card callback |
| `2b1a134e` (#4) | Remote launch mixes generations via retained battery ring | Not covered | `bb_save.c` ring / remote-launch path |
| `2b1a134e` (#5) | Earlier saves unreachable after normal switch / holds skipping exit | `S4a`, `S4e`, `S5` (exit half) | Every hold verifies Back + all offered copies; UI menu wiring not covered |
| `2b1a134e` (#6) | Console exclusive transaction token & bounded fence wait | Not covered | 3DS worker thread / stalled-SD fence contention |
| `2b1a134e` (#7) | Missing primary `.battery.seal` allows silent empty launch (M1) | Not covered | `bb_save.c` battery-save seal commit path |

## Not Covered (with Reasons)

- **3DS UI, HOME worker, threads, and stack/heap limits** (`settings_ui.c` Earlier-saves menu visibility, game-menu wiring after normal switch, stalled worker thread holding `fence_lock`, 32 KiB worker stack): host POSIX suite has no 3DS display/APT/thread runtime.
- **Concurrent multi-thread publication races** (Rule 1 `BBG_FOREIGN` retry on simultaneous vacant-name publishes, concurrent resync question memory, loose file mutated while question card is open): harness faults a single process deterministically at POSIX call boundaries rather than racing OS threads.
- **Battery save/seal and remote-launch ring** (`bb_save.c` missing primary `.battery.seal`, unsealed shared battery ring generation proof): belongs to the battery-save service rather than folder routing.
- **Global families (`Drawings`, `Settings`) and Toss M2 archival**: outside game-folder routing; Toss M2 is explicitly out of scope for the generation-swap design.
- **Pre-named folders without a recorded save name**: compatibility for pre-named folders without a recorded save name is being removed, so no scenarios are added for them.
- **Corrupt `Whole` manifest with missing live folder and unreadable-old notice UX**: specific UX/corrupt-manifest fixtures outside the current scenarios.
- **Static symbol gate coverage (`tests/owner_state/check.sh`)**: checked separately by `owner-state` in `tools/build/host-tests.sh`.
