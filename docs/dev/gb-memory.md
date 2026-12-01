# Game Boy core memory

On an Old 3DS the app heap is about 14 MiB and fragments, and Gambatte is built without exceptions: a failed
allocation inside the core used to end the whole app. The Game Boy core therefore runs inside one memory block per
launch, and running out of it ends the session, never the app.

## The session

- `systems/gb/sys_gb.c` sizes the block for the cartridge (`bb_gb_arena_bytes`, below), takes it from linear memory
  first and the heap second, and opens the session (`bb_gb_mem_open`) before the runner binds the core. If the block
  cannot be had, the launch ends with "Could not fit the cartridge in memory." and nothing has run.
- The session lasts until the runner has closed the core, its static destructors included (`deactivate`). Then
  `bb_gb_mem_close` closes what the core left open (files, folders, linear blocks), reports, and the block is freed in
  one step.

## Who and when (`systems/gb/gb_mem.c`, `tools/build/core_memory.py`)

- **Who.** `core.mk` sets `gb_CORE_SESSION_MEMORY := 1`. In the core's own relocatable object (core-blob.py, and the
  host tests the same way) every call to malloc, calloc, realloc, free, strdup, every form of operator new and
  delete, fopen/fclose, open/close, opendir/closedir, linearMemAlign/linearFree and the C++ library's `__throw_*`
  helpers (and `__cxa_pure_virtual`) is renamed to a `bb_gb_mem_*` function. Nothing else in the app changes. Every
  other symbol the object imports must be on a reviewed allowlist (`_ALLOWED` in core_memory.py: string, formatting,
  stream and time functions that allocate nothing, plus compiler plumbing), or the build fails; so does any C++ library
  function (`systems/gb/core/session_prelude.h` compiles the library's templates into the core so std::string
  allocates through the rename too). Not visible to any symbol check: newlib's own small buffers inside stdio and
  number formatting; they come from the system heap and fail with an error, not an abort.
- **When.** The generated entry wrappers (`retro-bindings.py --session-memory`) take a setjmp right before each call
  into the core (every retro_* entry, and the static constructors and destructors) and raise a depth counter. Every
  callback the core is given (environment, video, audio, input, the log interface, the cartridge hooks in
  `gb_retro.c`) clears the depth while the frontend runs. Only at depth > 0, on the thread that entered the core, does
  a request go to the arena; otherwise it goes to the system heap. Environment commands that would hand the core
  frontend functions, or the frontend core functions, are refused (the shared host answers none of them anyway).

## Failure

- A request the arena cannot serve, a free or realloc of a pointer that lies in the arena but is not a live block
  (16-byte boundary, live sealed header, and reached by a walk of the block list), a damaged header met by any walk
  (allocation, grow, or a free that merges with a neighbour: a core overrun that zeroes the next header), or a C++
  library error, ends the session: the allocator long-jumps to the innermost entry, which returns its failure value. No
  walk can loop: each step checks the header and moves forward by at least 16 bytes inside the arena. A free of a
  pointer outside the arena goes to the system's free.
- Cheats are the exception: `cheat_set` is a soft entry. A cheat the arena cannot hold with 32 KiB to spare
  (`BB_GB_MEM_CHEAT_HEADROOM`) is refused: the entry unwinds without failing the session, the core's cheats are cleared
  (that only frees and restores the cartridge bytes from the undo list, which is written before each patch), and the
  runner turns that cheat off, saves it off, re-applies the others and shows "Not enough memory for this cheat, so it
  stays off." (`retro_ctr.c` `cheats_settle`; wording awaiting the owner's OK). `retro_cheat_set` allocates before it
  changes anything and holds no temporary while the cheats are applied, so a refusal leaves nothing in the arena.
- After that every entry returns its failure value without running the core, except `get_memory_data/size`: the
  runner still writes the battery, makes no Continue point, and returns to the library with the memory message
  (`retro_ctr.c`, `BB_CORE_MEMORY_RULES`, Game Boy builds only).
- What the unwind skips is safe by construction: no frontend frame is ever between the failing allocation and the
  entry (callbacks clear the depth), the core holds no host locks, files and linear blocks it opened are tracked and
  closed by the host, and everything else it owns is in the arena. The core's statics live in its data and BSS, which
  every launch restores and clears before their constructors run again; nothing is registered with atexit.

## The bound (`systems/gb/gb_cart.c`)

`bound = cartridge block + BB_GB_ARENA_REST (320 KiB) + BB_GB_ARENA_MARGIN (128 KiB)`.

- The cartridge block is the core's own layout (`MemPtrs::reset`): ROM banks rounded up to a power of two, the header's
  RAM banks (at most 16), eight work RAM banks, three 16 KiB areas. 8 MiB with 128 KiB RAM: 8,601,600 bytes.
- The rest comes from the allocation inventory (tests/system_conformance/gb_arena.c with `BB_GB_MEM_INVENTORY=<file>`):
  every allocation's size and call site for six real cartridges, the generated fixtures and an 8 MiB MBC5 Color
  cartridge with 128 KiB RAM, each in a session at its largest: load, 300 frames, 20 cheats of 1023 characters applied
  twice, 12 state saves and loads, a reset, a palette change, a quit. Play, reset and palette changes make no request.
  At load: the palette map (~119 KiB), the picture buffer (72 KiB; on the 3DS it is linear memory, outside the arena),
  the core object (25 KiB), the resampler (12.6 KiB), core options (11.7 KiB, freed again), save tables (8 KiB). Cheats
  at their limit: ~100 KiB. A state load: 8 bytes. The largest rest measured: 257,696 bytes on the 64-bit host build,
  231,000 on 32-bit ARM. The test requires peak + margin <= bound for every cartridge.
- Not in the bound: frame blending (no option table BreadBox passes enables it; the test checks), and Game Genie codes
  without a compare byte, which patch the address in every bank (20 such cheats on an 8 MiB cartridge would need about
  15 MiB). Such a cheat is refused when it is switched on, as above.
- Other per-game blocks are outside the arena and its bound: the rewind history (`BB_GB_REWIND_BYTES`, 2 MiB, New 3DS)
  is taken after the arena, from the heap, and its failure turns rewind off, never the game (`sys_gb.c` run).

## Stereo buffers

With the 3D slider up and enough time to draw a second eye, the CPU compositor allocates a 46,904-byte linear block
for the finished 160×144 picture and scanline record. It allocates one 256×256 RGB565 linear texture (128 KiB) on
the next frame. The mono texture supplies postcards and rewind pictures. Lowering the slider or returning to flat
frees both right-eye allocations after the queue retires. If allocation fails, play continues in mono and retries
with a delay that grows from three seconds to one minute.
On close, the runner discards unsubmitted work. A texture with a known retired reader can be freed in place.
Otherwise its memory stays allocated until process exit.
The PICA compositor (`BB_GB_LAYER3D_GPU=1`, not shipped) instead takes three 256×256
input planes (about 385 KiB) and about 1,152 KiB of VRAM for its textures and stencil buffer, and waits for the
previous GPU queue before overwriting the planes.

## Tests

`tests/system_conformance/gb_arena.c` (native under the sanitizers, and 32-bit ARM under qemu; `BB_GB_ARENA_ROMS` adds
real cartridges): the bound at the maximum session; every request of a load refused in turn, an arena smaller than the
cartridge block, one too small for the rest; run-time ends in a state load; cheats refused (injected, filling the arena,
a Game Genie list larger than the arena) with the cartridge bytes equal to the file afterwards, play and states working
and the arena empty at the end; no two live blocks overlap; double, interior, unaligned and header frees and bad
reallocs; zeroed and overwritten headers met by an allocation, a grow and merging frees; frontend allocations in callbacks on
the system heap; libretro-common's allocations in the arena and its open palette file closed after an unwind; 50
launches across cartridges with every seventh failing, the arena empty after each normal one and the system heap
steady. `tests/retro_host/ctr_run.c`: the runner's message, no Continue point, everything given back; a refused cheat
stays off with its notice, at the start and when switched on.

## On a console

- A refused launch ("Could not fit the cartridge in memory.") happens before the game starts; a dev-remote `load` of it is
  answered with that reason and the remote keeps taking commands (`dev_game_failed`, Game Boy builds).
- The remote load option `arena_extra=<MiB>` (1..1024, remote loads only) makes that launch ask for that much more, to see
  the refusal on a console that has the room: `load sdmc:/roms/GB/Tetris.gb system=gb arena_extra=512`.
- The remote status reports `launch_linear_largest` / `launch_heap_largest`: the largest blocks measured right after the
  menu art was freed at the last launch. That is what a launch gets; the library's own numbers are lower by the menu art.
