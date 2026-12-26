APP_OUTPUT := BreadBox
APP_DESCRIPTION := BreadBox - Multi-system emulator for 3DS
APP_META := apps/breadbox
APP_BUILD := build-breadbox
APP_VERSION_HEADER := apps/breadbox/version.h
APP_TITLE_ID := 000400000B0B0B00

# Developer remote control and remote loads (TCP): on in local and test builds so
# console testing keeps working; a shipping release (RELEASE=1) compiles it out.
BB_DEV_REMOTE ?= 1
ifeq ($(RELEASE),1)
override BB_DEV_REMOTE := 0
endif
export BB_DEV_REMOTE

# Per-game SD folders and Save Slots. Set to 0 for the loose 0.9.5 layout.
BB_NEW_GAME_FOLDERS ?= 1
export BB_NEW_GAME_FOLDERS

SYSTEMS := ps1 gba

# Nintendo Entertainment System: on in default and release builds (the core is a loadable image, so the layout is the
# shipping one: docs/dev/loadable-core.md). BB_EXPERIMENTAL_NES=0 builds without it.
BB_EXPERIMENTAL_NES ?= 1
ifeq ($(BB_EXPERIMENTAL_NES),1)
SYSTEMS += nes
endif

# Game Boy and Game Boy Color: on in default and release builds (the core is a loadable image, so the layout is the
# shipping one: docs/dev/loadable-core.md). BB_EXPERIMENTAL_GB=0 builds without them.
BB_EXPERIMENTAL_GB ?= 1
ifeq ($(BB_EXPERIMENTAL_GB),1)
SYSTEMS += gb
endif
# Their layered 3D (the two eyes, systems/gb/gb_stereo_*) ships with them; BB_GB_LAYER3D=0 builds the flat picture only.
BB_GB_LAYER3D ?= 1
export BB_GB_LAYER3D

ifeq ($(BB_EXPERIMENTAL_SNES),1)
SYSTEMS += snes
export BB_SNES_EMULATOR_TEST
endif

# Experimental Nintendo DS (clean-room GPL-2.0-or-later engine, systems/nds/PROVENANCE.md);
# excluded from default and shipping builds. Built as loadable core romfs:/cores/nds.bin.
BB_EXPERIMENTAL_NDS ?= 0
ifeq ($(BB_EXPERIMENTAL_NDS),1)
SYSTEMS += nds
export BB_NDS_EMULATOR_TEST
endif
