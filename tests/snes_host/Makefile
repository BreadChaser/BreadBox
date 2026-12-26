# Host-only Supafaust build. GPL-2.0-or-later.
.DEFAULT_GOAL := all
ROOT := $(abspath ../..)
CORE_DIR := $(ROOT)/systems/snes/core
OUT ?= $(ROOT)/build/tests/snes_host

include $(CORE_DIR)/Makefile.common

CORE_OBJECTS := $(patsubst $(CORE_DIR)/%.cpp,$(OUT)/%.o,$(SOURCES_CXX)) \
                $(patsubst $(CORE_DIR)/%.S,$(OUT)/%.o,$(SOURCES_S))
CORE_FLAGS := $(INCFLAGS) -std=c++11 -O2 -DNDEBUG -fPIC -fvisibility=hidden \
              -fsigned-char -fwrapv -pthread -D_GNU_SOURCE=1 -DLSB_FIRST \
              -DPSS_STYLE=1 -D__LIBRETRO__ -DBB_SNES_STATE_SEAL -DGIT_VERSION='""'

CTR_THREADING := $(CORE_DIR)/mednafen/mthreading/MThreading_CTR.cpp
CTR_WAIT_TEST := ctr_wait.cpp ctr/3ds.h $(CTR_THREADING) $(CORE_DIR)/mednafen/error.cpp

.PHONY: all ctr-wait arm-runner arm-gpu-runner pica-verify cpu-lockstep spc700-lockstep
all: $(OUT)/snes-probe $(OUT)/snes-equality $(OUT)/supafaust.so

arm-runner: $(OUT)/arm-runner
arm-gpu-runner: $(OUT)/arm-gpu-runner
pica-verify: $(OUT)/pica-verify $(OUT)/supafaust.so $(OUT)/supafaust_pica_ref.so
cpu-lockstep: $(OUT)/cpu-lockstep
spc700-lockstep: $(OUT)/spc700-lockstep

ifneq (,$(findstring arm,$(CXX)))
ARM_LD_FIX := -Wl,--no-fix-cortex-a8
else
ARM_LD_FIX :=
endif

$(OUT)/cpu-lockstep: cpu_lockstep.cpp $(OUT)/mednafen/snes_faust/cpu65816_arm.o
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(ARM_LD_FIX) -std=c++11 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DLSB_FIRST -static $^ -o $@

$(OUT)/spc700-lockstep: spc700_lockstep.cpp $(OUT)/mednafen/snes_faust/apu_spc700_arm.o
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(ARM_LD_FIX) -std=c++11 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DLSB_FIRST -static $^ -o $@

CORE_OBJECTS_GPU := $(filter-out $(OUT)/mednafen/snes_faust/ppu_st.o,$(CORE_OBJECTS))

$(OUT)/ppu_gpu_proto.o: ppu_gpu_proto.cpp pica_ref.h
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(CORE_FLAGS) -I$(CORE_DIR)/mednafen/snes_faust -MMD -MP -c $< -o $@

$(OUT)/ppu_gpu_pica_ref.o: ppu_gpu_proto.cpp pica_ref.h
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(CORE_FLAGS) -DBB_PICA_REF_RASTER -I$(CORE_DIR)/mednafen/snes_faust -MMD -MP -c $< -o $@

$(OUT)/supafaust_pica_ref.so: $(CORE_OBJECTS_GPU) $(OUT)/ppu_gpu_pica_ref.o
	$(CXX) $(LDFLAGS) -shared -pthread -Wl,--no-undefined $(CORE_OBJECTS_GPU) $(OUT)/ppu_gpu_pica_ref.o -lz -o $@

$(OUT)/pica-verify: pica_verify.c $(CORE_DIR)/libretro.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(CORE_DIR) -std=c11 -O2 -Wall -Wextra -Werror $< -ldl -o $@

$(OUT)/arm-gpu-runner: $(OUT)/arm_runner.o $(CORE_OBJECTS_GPU) $(OUT)/ppu_gpu_proto.o
	$(CXX) $(LDFLAGS) $(ARM_LD_FIX) -static $^ -lm -lpthread -o $@

$(OUT)/arm_runner.o: arm_runner.c $(CORE_DIR)/libretro.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(CORE_DIR) -std=c11 -O2 -DBB_ARM_NO_ZLIB -c $< -o $@

$(OUT)/arm-runner: $(OUT)/arm_runner.o $(CORE_OBJECTS)
	$(CXX) $(LDFLAGS) $(ARM_LD_FIX) -static $^ -lm -lpthread -o $@

$(OUT)/snes-probe: probe.c cheat_checks.h $(CORE_DIR)/libretro.h $(ROOT)/systems/common/retro_state.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(CORE_DIR) -std=c11 -O2 -Wall -Wextra -Werror $< -ldl -lz -o $@

$(OUT)/snes-equality: equality.c $(CORE_DIR)/libretro.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(CORE_DIR) -std=c11 -O2 -Wall -Wextra -Werror $< -ldl -o $@

ctr-wait: $(OUT)/ctr-wait
	"$<"

$(OUT)/ctr-wait: $(CTR_WAIT_TEST) $(CORE_DIR)/mednafen/MThreading.h
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -std=c++11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -UNDEBUG -DLSB_FIRST -D__3DS__ -Ictr -I$(CORE_DIR) \
		$(filter %.cpp,$(CTR_WAIT_TEST)) -o $@

$(OUT)/supafaust.so: $(CORE_OBJECTS) $(CORE_DIR)/link.T
	$(CXX) $(LDFLAGS) -shared -pthread -Wl,--no-undefined -Wl,--version-script=$(CORE_DIR)/link.T $(CORE_OBJECTS) -lz -o $@

$(OUT)/%.o: $(CORE_DIR)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(CORE_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/%.o: $(CORE_DIR)/%.S
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(CORE_OBJECTS:.o=.d)
