# Standalone application. Run via the root forwarder-stub or forwarder-template goal.
.DEFAULT_GOAL := stub
ifeq ($(strip $(DEVKITARM)),)
$(error Set DEVKITARM to the pinned devkitARM directory)
endif
include $(DEVKITARM)/3ds_rules

ROOT := ../..
OUT := $(ROOT)/build/3ds/forwarder
ART := $(ROOT)/apps/breadbox
OLD_MEMORY_MODE ?= 80MB
MAKEROM ?= makerom
BANNERTOOL ?= bannertool
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
FLAGS := $(ARCH) -Os -Wall -Wextra -Werror -mword-relocations -ffunction-sections -fdata-sections
FLAGS += -D__3DS__ -DBB_FORWARDER_STUB -I$(CTRULIB)/include -I$(ROOT)/include/breadbox
ARG_SOURCE := $(ROOT)/app/services/bb_forwarder_arg.c
HEADERS := $(ROOT)/include/breadbox/bb_forwarder_arg.h $(ROOT)/include/breadbox/cold_code.h \
	$(ROOT)/app/services/bb_forwarder_internal.h

.PHONY: stub template
.DELETE_ON_ERROR:
stub: $(OUT)/stub.elf
SYSTEMS := ps1 gba gb nes snes
template: $(OUT)/template.cia $(SYSTEMS:%=$(OUT)/%.cia)

$(OUT):
	mkdir -p $@

$(OUT)/stub.elf: main.c $(ARG_SOURCE) $(HEADERS) Makefile | $(OUT)
	$(CC) $(FLAGS) -specs=3dsx.specs -Wl,--gc-sections -L$(CTRULIB)/lib main.c $(ARG_SOURCE) -lctru -o $@

$(OUT)/icon.icn: $(ART)/icon.png | $(OUT)
	$(BANNERTOOL) makesmdh -s BreadBox -l BreadBox -p BreadChaser -i $< -o $@

$(OUT)/banner.bnr: $(ART)/banner.png $(ART)/banner.wav | $(OUT)
	$(BANNERTOOL) makebanner -i $< -a $(ART)/banner.wav -o $@

# The mode can change without touching the RSF or rebuilding the executable.
.PHONY: FORCE
$(OUT)/old-mode: FORCE | $(OUT)
	@printf '%s\n' '$(OLD_MEMORY_MODE)' | cmp -s - $@ || printf '%s\n' '$(OLD_MEMORY_MODE)' > $@

$(OUT)/template.cia: $(OUT)/stub.elf $(OUT)/old-mode $(OUT)/icon.icn $(OUT)/banner.bnr app.rsf Makefile $(ROOT)/tools/build/forwarder-template.py $(ROOT)/tests/forwarder/stub_acl.py
	$(MAKEROM) -f cia -o $@ -elf $< -rsf app.rsf -DBB_OLD_SYSTEM_MODE=$(OLD_MEMORY_MODE) -icon $(OUT)/icon.icn -banner $(OUT)/banner.bnr -target t -ver 1
	python3 $(ROOT)/tests/forwarder/stub_acl.py "$(DEVKITARM)/bin/arm-none-eabi-objdump" $(OUT)/stub.elf $@ $(OLD_MEMORY_MODE)
	python3 $(ROOT)/tools/build/forwarder-template.py $@

$(SYSTEMS:%=$(OUT)/%.bnr) &: $(OUT)/banner.bnr $(ROOT)/tools/build/forwarder-cgfx.py $(ROOT)/overlays/forwarder/banner_layout.h
	python3 $(ROOT)/tools/build/forwarder-cgfx.py $(OUT)/banner.bnr $(OUT)

$(SYSTEMS:%=$(OUT)/%.cia): $(OUT)/%.cia: $(OUT)/%.bnr $(OUT)/template.cia
	$(MAKEROM) -f cia -o $@ -elf $(OUT)/stub.elf -rsf app.rsf -DBB_OLD_SYSTEM_MODE=$(OLD_MEMORY_MODE) -icon $(OUT)/icon.icn -banner $< -target t -ver 1
	python3 $(ROOT)/tests/forwarder/stub_acl.py "$(DEVKITARM)/bin/arm-none-eabi-objdump" $(OUT)/stub.elf $@ $(OLD_MEMORY_MODE)
	python3 $(ROOT)/tools/build/forwarder-template.py $@
