APP_OUTPUT := BreadBox
APP_DESCRIPTION := BreadBox - PS1 and GBA emulator for 3DS
APP_META := apps/breadbox
APP_BUILD := build-breadbox
APP_VERSION_HEADER := apps/breadbox/version.h
APP_TITLE_ID := 000400000B0B0B00

SYSTEMS := ps1 gba

# Experimental shared-host conformance core; excluded from shipping targets.
ifeq ($(BB_EXPERIMENTAL_NES),1)
SYSTEMS += nes
endif

# Game Boy and Game Boy Color: on in default and release builds (the core is a loadable image, so the layout is the
# shipping one: docs/dev/loadable-core.md). BB_EXPERIMENTAL_GB=0 builds without them.
BB_EXPERIMENTAL_GB ?= 1
ifeq ($(BB_EXPERIMENTAL_GB),1)
SYSTEMS += gb
endif
# Their layered 3D (the right eye, systems/gb/gb_stereo_*) ships with them; BB_GB_LAYER3D=0 builds the flat picture only.
BB_GB_LAYER3D ?= 1
export BB_GB_LAYER3D
# Its compositor: the CPU one by default (gb_stereo_cpu.c); BB_GB_LAYER3D_GPU=1 builds the PICA one (gb_stereo_gpu.c).
BB_GB_LAYER3D_GPU ?= 0
export BB_GB_LAYER3D_GPU
