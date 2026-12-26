nds_CORE_DIR := systems/nds
nds_CORE_MAKE := platform=ctr
nds_CORE_ARCHIVE := nds_engine_ctr.a
nds_CORE_PREFIX := ndsc_
nds_CORE_INCLUDES := core/deps/libretro-common/include systems/nds systems/nds/cpu systems/nds/core systems/nds/jit systems/nds/gpu
nds_CORE_LICENSE := GPL-2.0-or-later
# Direct entries (no session arena): the image allocates from the app's heap and calls no libretro behaviour; the app drives
# it through a table of functions (systems/nds/nds_core_api.h).
nds_CORE_LOADABLE_RUNTIME := cxx
# The image is its code and its zeroed statics; the rest of this claim is the recompiler's cache (nds_run.c).
nds_CORE_LOADABLE_KIB := 768
# The session's zeroed state (BB_SESSION_BSS: the pictures' textures, the cheat engine, the pending save): after the image.
nds_CORE_SESSION_STATE_KIB := 32
