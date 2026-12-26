# The portable engine (no citro3d, no libctru): the processors, the machine, the recompiler, the renderers that need
# no GPU. nds_header.c is in the image too (its own copy; the library's probe uses the app's). GPL-2.0-or-later.
ARM := $(DEVKITARM)/bin/arm-none-eabi-
CC := $(ARM)gcc
AR := $(ARM)ar
TARGET := nds_engine_ctr.a
ARCH := -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -mtp=soft -mword-relocations
INCS := -I$(CORE_DIR) -I$(CORE_DIR)/cpu -I$(CORE_DIR)/core -I$(CORE_DIR)/jit -I$(CORE_DIR)/gpu \
        -I$(CORE_DIR)/../../core/deps/libretro-common/include
# NDEBUG: the image calls no assert handler of the app; the host suites build the same files with asserts.
FLAGS := $(ARCH) $(INCS) -std=gnu11 -O2 -DNDEBUG -D__3DS__ -DNDS_ENGINE_IMAGE -ffunction-sections -fdata-sections -fno-stack-protector \
         -fno-unwind-tables -fno-asynchronous-unwind-tables -fwrapv
SOURCES := cpu/arm_cpu.c cpu/arm_insn.c cpu/thumb_insn.c \
           $(patsubst $(CORE_DIR)/%,%,$(wildcard $(CORE_DIR)/core/*.c)) \
           jit/nds_jit.c jit/nds_jit_compile.c jit/nds_jit_stubs.c \
           gpu/nds_gpu2d_plan.c gpu/nds_gpu2d_sw.c gpu/nds_gpu3d_plan.c \
           nds_header.c
OBJECTS := $(SOURCES:.c=.o)

.PHONY: all
all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(AR) rcs $@ $^

$(OBJECTS): %.o: $(CORE_DIR)/%.c $(CORE_DIR)/ctr.mk
	@mkdir -p $(@D)
	$(CC) $(FLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)
