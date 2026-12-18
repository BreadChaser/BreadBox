nes_CORE_DIR := systems/nes/core
nes_CORE_MAKE := platform=ctr
nes_CORE_ARCHIVE := quicknes_libretro_ctr.a
nes_CORE_PREFIX := qnes_
nes_CORE_INCLUDES := systems/nes/core/libretro/libretro-common/include
nes_CORE_LIBS := -lstdc++
nes_CORE_LICENSE := GPL-2.0-only AND LGPL-2.1-or-later
nes_CORE_RESTORE_DATA := 1
nes_CORE_SESSION_MEMORY := 1
# Both libretro runners use the same checked session allocator.
nes_CORE_MEMORY_PROVIDER := gb
nes_CORE_LOADABLE_KIB := 768
nes_CORE_SESSION_STATE_KIB := 16
nes_CORE_BUFFERED_CONTENT := 1
