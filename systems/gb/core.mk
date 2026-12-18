gb_CORE_DIR := systems/gb/core
gb_CORE_MAKE := platform=ctr
gb_CORE_ARCHIVE := gambatte_libretro.a
gb_CORE_PREFIX := gbt_
gb_CORE_LIBS := -lstdc++
# Gambatte keeps constant-initialized C++ statics in resident data, where a
# teardown destructor can overwrite them and no constructor rebuilds them.
gb_CORE_RESTORE_DATA := 1
gb_CORE_LICENSE := GPL-2.0-only
# Every allocation and file call of the core goes to one arena per launch (systems/gb/gb_mem.c); running out ends the
# session with a message instead of the app (tools/build/core_memory.py).
gb_CORE_SESSION_MEMORY := 1
# The core is linked on its own at a fixed place in the executable arena and loaded from RomFS when a Game Boy game
# starts (tools/build/core-loadable.py, docs/dev/loadable-core.md): this many KiB of the arena, image and statics. The app
# itself then has exactly the shipping layout. RESTORE_DATA applies to the host tests' linked core; on the 3DS every
# launch copies a fresh image.
gb_CORE_LOADABLE_KIB := 512
# The last 16 KiB of that slot hold the Game Boy glue's session-only zeroed state (BB_SESSION_BSS: allocator, file
# stream, callbacks, cheats), zeroed by every claim, so it takes no late zeroed room of the image.
gb_CORE_SESSION_STATE_KIB := 16
