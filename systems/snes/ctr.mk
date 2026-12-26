# Supafaust build for ARM11 using libctru synchronization. GPL-2.0-or-later.
THREADING_TYPE := CTR
include $(CORE_DIR)/Makefile.common

ARM := $(DEVKITARM)/bin/arm-none-eabi-
CC := $(ARM)gcc
CXX := $(ARM)g++
AR := $(ARM)ar
TARGET := supafaust_libretro.a
ARCH := -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -mtp=soft -mword-relocations
BB_SNES_CPU_ARM ?= 1
# devkitARM emits .fini_array destructors with -fno-use-cxa-atexit. The
# image loader runs them while the core is mapped and rejects exit registration.
FLAGS := $(ARCH) $(INCFLAGS) -I$(CTRULIB)/include -I$(DEVKITPRO)/portlibs/3ds/include -std=gnu++11 -O2 -DNDEBUG -D__3DS__ \
         -DBB_SNES_STATE_SEAL -DBB_SNES_CPU_ARM=$(BB_SNES_CPU_ARM) \
         -D_GNU_SOURCE=1 -DLSB_FIRST -DPSS_STYLE=1 -D__LIBRETRO__ -DGIT_VERSION='""' \
         -ffunction-sections -fdata-sections -fno-use-cxa-atexit -fsigned-char -fwrapv
ASFLAGS := $(ARCH) -marm -Wa,--fatal-warnings -DBB_SNES_CPU_ARM=$(BB_SNES_CPU_ARM)
ifeq ($(BB_SNES_EMULATOR_TEST),1)
FLAGS += -DBB_SNES_EMULATOR_TEST
endif
OBJECTS_CXX := $(patsubst $(CORE_DIR)/%.cpp,%.o,$(SOURCES_CXX))
OBJECTS_S := $(patsubst $(CORE_DIR)/%.S,%.o,$(SOURCES_S))
OBJECTS := $(OBJECTS_CXX) $(OBJECTS_S)

.PHONY: all
all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(AR) rcs $@ $^

.PHONY: force
.variant: force
	@printf '%s %s\n' '$(BB_SNES_EMULATOR_TEST)' '$(BB_SNES_CPU_ARM)' | cmp -s - $@ || printf '%s %s\n' '$(BB_SNES_EMULATOR_TEST)' '$(BB_SNES_CPU_ARM)' > $@

$(OBJECTS_CXX): %.o: $(CORE_DIR)/%.cpp $(CORE_DIR)/../ctr.mk $(CORE_DIR)/Makefile.common .variant
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@

$(OBJECTS_S): %.o: $(CORE_DIR)/%.S $(CORE_DIR)/../ctr.mk $(CORE_DIR)/Makefile.common .variant
	@mkdir -p $(@D)
	$(CC) $(ASFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)
