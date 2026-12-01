# Shared libretro host

`systems/common/retro_host.h` separates core calls and RAM operations from
3DS devices and session file policy. One host may be active because libretro
callbacks carry no user pointer. The system runner claims the executable arena
before binding and releases it after unbinding.

The descriptor supplies a generated `bb_retro_core`, geometry limits, joypad
mapping, option values and directories. `bb_retro_ext` supplies optional
special video, environment and frame hooks, preparation/release, generation
tracking and RTC blobs. RTC is never enabled or persisted implicitly.

`bb_retro_open` installs callbacks, initializes/loads the core and validates AV
rates. `step` runs CPU/audio on every frame; `pace` advances an exact rational
clock, caps consecutive skipped pictures at two and bounds catch-up after a
stall. `close` unloads/deinitializes before removing callbacks. A failed open
unwinds through the same close path.

The generated core table guards every entry by arena ownership. C++ static
constructor/destructor arrays are isolated with each core and run on bind/unbind,
so clearing arena BSS does not erase objects constructed only at process startup.
Core data remains resident. A constant-initialized C++ object (a polymorphic
input getter, a null event, an empty string) sits in initialized data, has no
constructor entry and can still have a destructor entry that overwrites it at
unbind (its vtable pointer or a freed buffer pointer). The generated table
therefore offers a reset: a core with `<id>_CORE_RESTORE_DATA := 1` in core.mk
keeps its mutable data (`.data`, `.data.*` except `.data.rel.ro*`) in the
linker-bracketed `.sysdata.<id>` section (`core-blob.py`, `system-linker.py`),
and `activate` copies the first-bind image back over it before the constructor
array runs. Every static then starts as in a fresh process, whatever the
compiler decided. The image costs the core's data size in heap. Other cores
are untouched; C++ cores should opt in. Adding a C++ core requires a
repeated-load smoke (`tests/system_conformance/gb_arena.c` is the model).

The RAM helpers expose SAVE_RAM, serialization and opt-in RTC. State restore can
preserve newer authoritative battery RAM even after a partial restore, and
reacquires the core's backing RAM in case the restore changed its allocation.
They do not choose paths, timestamps, Continue slots or history policy.

`bb_retro_upload` converts a picture to the GPU's tiled order. Aligned RGB565
pictures that are whole 8x8 tiles (every Game Boy and NES picture) take a
constant-offset tile copy, about 30 times fewer instructions than the general
per-pixel loop, with identical bytes (`tests/retro_host`). The device runner
(`retro_ctr.c`) does not convert or upload a picture the host will skip, though
it still counts as drawn.

`retro_ctr.c` connects audio.c, the pitched/unaligned RGB565, XRGB8888 and
0RGB1555 texture converter, Original/Fit/Stretch and texture filtering. The
shared runner (`bb_retro_ctr_run`) also supplies the pause menu, Continue, Undo,
backups and the HOME/sleep save barriers through the shared save service
(`bb_retro_ctr_save_ops`; see [save-service.md](save-service.md)).

GBA uses shared standard callbacks, input/audio accounting, frame execution,
RAM adapters. Its fixed-rate rational clock keeps the original compact storage
and constant carry code for ARM11. It retains its established outer loop for
stereo admission, diagnostics, GPU compositor and save/pause/Continue/APT policy.
The descriptor's optional `video_refresh` is a direct adapter-owned callback for
bind/run_frame migrations. It preserves the adapter's NULL, upload and watchdog
policy and avoids a second dispatch/tick read. `open` rejects this mode and
`step`/`pace` do no work in it: the adapter must own timing and presentation.
The compositor callbacks and indexed/journal interfaces are unchanged. Its
remaining direct extension guards are generated from `retro-guards.json`.

QuickNES is the optional third-system proof (`BB_EXPERIMENTAL_NES=1`). See
`systems/nes/PROVENANCE.md` and `systems/nes/tests/ROMS.md`. Default BreadBox
continues to register only PS1 and GBA. Its memory declarations are conservative
budgets that have not been measured on a console yet.

The Game Boy family adapter (on by default; `BB_EXPERIMENTAL_GB=0` leaves it out) runs Gambatte without a
boot ROM. It opts into the core's `RETRO_MEMORY_RTC` base-time blob for
clock cartridges. The shared save service writes that blob beside battery RAM
and preserves it across state loads. See `systems/gb/PROVENANCE.md` for the
vendored revision and patches. Its core runs in a per-launch memory arena whose
exhaustion ends the session, not the app: `docs/dev/gb-memory.md`.
