# Host-only Supafaust build. GPL-2.0-or-later.
.DEFAULT_GOAL := all
ROOT := $(abspath ../..)
CORE_DIR := $(ROOT)/systems/snes/core
OUT ?= $(ROOT)/build/tests/snes_host

include $(CORE_DIR)/Makefile.common

CORE_OBJECTS := $(patsubst $(CORE_DIR)/%.cpp,$(OUT)/%.o,$(SOURCES_CXX))
CORE_FLAGS := $(INCFLAGS) -std=c++11 -O2 -DNDEBUG -fPIC -fvisibility=hidden \
              -fsigned-char -fwrapv -pthread -D_GNU_SOURCE=1 -DLSB_FIRST \
              -DPSS_STYLE=1 -D__LIBRETRO__ -DBB_SNES_STATE_SEAL -DGIT_VERSION='""'

CTR_THREADING := $(CORE_DIR)/mednafen/mthreading/MThreading_CTR.cpp
CTR_WAIT_TEST := ctr_wait.cpp ctr/3ds.h $(CTR_THREADING) $(CORE_DIR)/mednafen/error.cpp

.PHONY: all ctr-wait
all: $(OUT)/snes-probe $(OUT)/supafaust.so

$(OUT)/snes-probe: probe.c cheat_checks.h $(CORE_DIR)/libretro.h $(ROOT)/systems/common/retro_state.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(CORE_DIR) -std=c11 -O2 -Wall -Wextra -Werror $< -ldl -lz -o $@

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

-include $(CORE_OBJECTS:.o=.d)
