# Game Boy Advance saves

How BreadBox stores, checks and protects Game Boy Advance battery saves and postcards.

[Developer docs](dev/README.md) · [Player save guide](getting-started.md#saves-postcards-and-backups) · [Back to the README](../README.md)

## Files and slots

BreadBox checks the game content it can run, up to the first 32 MiB, before using its
saves. A moved game keeps its active save in
`Saves/Game Boy Advance/<game>/Slot N/<identity>.sav` and its postcards in that slot.
Older files are `saves/gba/<identity>.sav` and `states/gba/<identity>.stateN`. The save
name comes from a short code for the game; BreadBox keeps a separate record of the full
content check. For ZIPs, BreadBox also checks the entire packaged game for errors, even
though bytes past the first 32 MiB do not change the save's game ID. A quick preview
check does not verify the whole game for saving.

Battery files are 128 KiB, enough for SRAM, EEPROM and flash. Any other size is
asked about before the game runs (Restore backup / Start empty; the file is kept
as `.bad`); nothing is converted on its own. When the size is one another
emulator writes for the cartridge's chip (512 B or 8 KiB EEPROM, 32 KiB SRAM,
64 KiB flash; any of them when gpSP does not know the chip yet), the question
also offers "Use it": the original goes to Backups byte for byte first, then the
game gets it padded to 128 KiB. Changed battery RAM is queued every 180 frames
and written on pause, sleep or suspend, HOME Close and exit. A write failure is
shown on the bottom screen. Use an in-game save before quitting, as on a GBA.

With the older save files, postcards 1–10 are N = 0–9 and postcards 11 and 12 are N = 13
and 14 (10, 11 and 12 are Continue, Undo and the quick state; `bb_slots.h`). Each holds a
versioned BreadBox header, gpSP's state and battery RAM. The full ROM digest,
ROM size and a payload CRC are checked before gpSP parses the state, and a
damaged state falls back to a valid backup. These states belong to this core
version and are not RetroArch states. Loading a state keeps the committed
battery file (below); the battery bytes inside the state are not restored.

Before BreadBox moves your game, it uses the old battery save. After the move, it uses
the save in the game's folder and selected slot. If you reinstall 0.9.5, that version
uses the old save files. When you return to 0.9.6, newer old saves do not copy back by
themselves; 0.9.6 keeps using the save in the game folder. **Earlier saves** does not
show those old files, and **Browse SD card** skips BreadBox's save folders. To bring a
newer save back, copy it into `Saves/Import/` and import it. This brings over the game
save, not Continue or postcards. Before updating, copy the whole
`sdmc:/3ds/BreadBox/` folder from your SD card.

## When saves are written

The GBA battery save on the SD card is the one the game uses. Loading any state (Continue, manual or
Undo) first commits pending in-game battery changes through safefile, then
restores gameplay and puts the committed battery bytes back, even if the core
reports a partially failed restore. The state file keeps a copy of the battery for
compatibility, but BreadBox does not restore it automatically. Before each
changed battery replaces the current file, its previous committed bytes must
be written to the existing history.c ring (HIST_SAVE, .sav). Failure to back up
or commit aborts the state load. The ten-entry ring shares the existing global
history budget. GBA save history stays on the SD card in `Saves/Backups/`, outside the
game's slot. The PlayStation **Earlier saves** screen does not restore GBA battery saves.

Continue is written at HOME suspend, lid sleep and exit, plus teardown even
without the GPU right. Neither serialization nor the state file writer calls
the GPU. Stalled cores still skip serialization at teardown; their battery is
flushed. SD/memory failures can still prevent a save and are logged/reported.

Identical raw and ZIP cartridges and renamed copies share an identity. The library still scans game headers and uses path-scoped keys for favorites
and history. A new or changed cartridge is verified before writable progress
is selected. Later launches and previews use the saved digest when the path,
size, FAT modification time and all five sampled windows match. A replacement
at the same path that keeps its size, modification time and all five windows
can look unchanged.

After a game moves to its folder, BreadBox can copy progress to a replacement at the
same file path when the game code matches, the game content changed, and the replacement
has no saves of its own. It copies only the active game save and clock, not Continue or
postcards. A game that was never started, or whose slots were deleted, has no active
save to copy. BreadBox may then refuse to start the replacement.

BreadBox checks the whole cartridge on the launch progress card before saving. Home
does not read a whole cartridge or unpack an unseen archive to show a Continue preview.
A preview checks which game the state belongs to and its details. Loading checks all
of the saved data.

BreadBox copies old saves into the game's folder when it can tell which game they belong
to, and leaves the old files on the SD card. Sometimes it cannot read that information,
or it is still moving the saves. A renamed game can keep using its old save files without
showing a useful Save Slots action. Keep those old files. BreadBox does not move every
old save automatically or ask about every file.

New postcards carry the full cartridge digest. An imported older postcard with
matching size, header and valid payload gets the digest of the cartridge selected
for import. Its original stays readable by 0.9.4. Progress made after upgrading
is saved using the imported cartridge's game ID.

## Sleep is single-writer in the pinned SDK

In **libctru 2.7.0** (pinned and ABI-checked by tools/build/toolchain.lock), the
sleep hooks run on the main thread, not on APT's event thread. Checked against:
https://github.com/devkitPro/libctru/blob/v2.7.0/libctru/source/services/apt.c
(SHA256 `2f5378fdc0f23b96f74b46e1df95d34467384fb46c7ded3d5d4314a19ae7c3ff`).

* aptEventHandler (line 469) receives SLEEP_ENTER and sets FLAG_SHOULDSLEEP
  (line 586). It does not dispatch ONSLEEP/ONWAKEUP hooks.
* aptMainLoop (line 851) calls aptHandleSleep; that invokes ONSLEEP (line 841),
  acknowledges sleep, waits for wake, and invokes ONWAKEUP (line 848).
* aptJumpToHomeMenu invokes ONSUSPEND (line 821), likewise on its caller.
* ONEXIT is called by aptExit, not by the event worker.

The app's APT/menu loops and core execution are all on the main thread. Thus
GBA's hook, state operations and teardown remain main-thread barriers.
Periodic saves now copy RAM/RTC to the shared snapshot queue; its sole worker
writes history and battery files without calling gpSP. The main thread drains
both active and pending jobs before suspend, sleep, exit, state load and game
switch. Handing sleep off to a later frame would delay the save until waking.
This contract must be rechecked on SDK upgrades or moving core/APT work to
another thread. Do not invoke aptMainLoop or save routines from workers.

The PS1 hook has the same dispatch ownership. Its sleep_save first calls
autosave_wait (joining the periodic state-file writer), then cards_save_now
and save_take/save_put. HOME suspend also joins first. The PS1 core does not
run concurrently with these calls; no PS1 behavior change is needed.

## Host coverage

`python3 tests/gba_saves/run.py` executes the production GBA battery/state
function bodies against a fake core with real safefile/history/saveid/settings
sources: close/relaunch/Continue, old slot and failed restore battery authority,
repeated flushes, and history retention. `tests/gba_identity` covers same-sample
ROMs, legacy naming and cached launch cost.
The playlog test compiles its production source and checks legacy adoption and
persistent unstar behavior. The sleep test compiles verbatim aptHandleSleep /
aptMainLoop from the pinned SDK with a concurrent notification producer and
asserts all hooks stay on the main thread outside core execution (100k frames).
The fixture carries upstream provenance; it must track any SDK upgrade.
Existing GBA lifecycle tests check actual suspend/close call sites and GPU guards.
These tests do not execute gpSP or certify hardware APT/SD timing, upgraded battery and
clock readback, or full-card lid and HOME journeys. The stalled-core and memory/SD limits
above still apply.

## Asynchronous battery persistence

`save_writer.c` is a bounded single-producer/single-consumer save service. One
immutable active snapshot and one replaceable pending snapshot prevent concurrent
writers; rapid requests replace the pending snapshot. A flush drains both jobs,
and a failed commit remains failed until a successful retry. Allocation/thread
failure retains the synchronous safe path. Old uses core 1's existing syscore
share; New uses core 2. No CPU budget or core execution policy changes.

Only the GBA adapter samples live RAM and RTC, on the main thread under its arena
loan. The worker owns durable CRC/RTC metadata until a barrier. It preserves the
previous committed version in the history ring before the unchanged safefile
replace protocol. Uncommitted coalesced versions never enter history. Quiet
history insertion uses identical retention/budget logic and avoids touching the
main log stream. Remote file mutation remains library-only, after worker stop.

The state-load barrier completes before gpSP restore, including failed restore;
the authoritative file is read back before mutating the core. Continue is still
serialized on the main thread after the battery barrier during sleep/suspend.
Teardown flushes and joins before releasing history ownership or the arena.
Normal gameplay does not wait for file completion. An unexpected power loss
before a queued snapshot commits can retain the previous durable save; it cannot
publish a partial final file. Lifecycle barriers require the latest snapshot.

The host save suite additionally executes the real queue with blocked writes,
199 coalesced requests, immediate producer-buffer mutation, failed-write retry,
500 wake/drain races and 16 injected crash points in asynchronous history/replace.

The save, load and postcard archive operations share whole-state buffers. On Old 3DS the regular heap can fragment below a state's size while linear memory still has room. The save service tries the regular heap first. The operation can fall back to the main thread's linear allocator, and any thread can return a buffer.
