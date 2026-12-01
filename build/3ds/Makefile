#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
ifneq ($(filter-out breadbox,$(APP)),)
$(error APP=$(APP) no longer exists: PSX3D is retired)
endif
include $(TOPDIR)/../../apps/breadbox.mk
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# DATA is a list of directories containing data files
# INCLUDES is a list of directories containing header files
# GRAPHICS is a list of directories containing graphics files
# GFXBUILD is the directory where converted graphics files will be placed
#   If set to $(BUILD), it will statically link in the converted
#   files as if they were data files.
#
# NO_SMDH: if set to anything, no SMDH file is generated.
# ROMFS is the directory which contains the RomFS, relative to the Makefile (Optional)
# APP_TITLE is the name of the app stored in the SMDH file (Optional)
# APP_DESCRIPTION is the description of the app stored in the SMDH file (Optional)
# APP_AUTHOR is the author of the app stored in the SMDH file (Optional)
# ICON is the filename of the icon (.png), relative to the project folder.
#   If not set, it attempts to use one of the following (in this order):
#     - <Project name>.png
#     - icon.png
#     - <libctru folder>/default_icon.png
#---------------------------------------------------------------------------------
TARGET		:=	$(APP_OUTPUT)
ICON		:=	../../$(APP_META)/icon.png
APP_TITLE	:=	$(APP_OUTPUT)
APP_AUTHOR	:=	BreadChaser
COREDIR		:=	$(TOPDIR)/../../core
CORELIB		:=	$(COREDIR)/pcsx_rearmed_libretro_ctr.a
BUILD		:=	$(APP_BUILD)
SOURCES		:=	../../app/ui ../../app/settings ../../app/services ../../platform/3ds $(addprefix ../../systems/,$(SYSTEMS))
SOURCES += ../../systems/common $(wildcard $(SYSTEMS:%=../../build/systems/%))
DATA		:=	data
INCLUDES	:=	include generated
GRAPHICS	:=	../../assets/gfx
ROMFS		:=	../../assets/romfs
GFXBUILD	:=	$(ROMFS)/gfx

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS	:=	-g -Wall -O2 -mword-relocations -fomit-frame-pointer -mfpu=vfp \
			-ffunction-sections \
			$(ARCH)

CFLAGS += -I$(TOPDIR)/../../systems/common
CFLAGS += -DPICA_LAYOUT_NAME=\"split\"

CFLAGS	+=	$(INCLUDE) -D__3DS__ $(EXTRA_DEFS) -I$(COREDIR)/deps/libretro-common/include $(if $(filter 1,$(BB_EXPERIMENTAL_GB)),-DBB_CHEAT_VALIDATION)
# The CHD probe hands the PS1 core's libchdr the handle it reads: built like the core
# (core/Makefile.libretro, platform ctr: USE_LIBRETRO_VFS), checked by tests/bb_disc.
bb_disc.o: CFLAGS += -DUSE_LIBRETRO_VFS
# New 3DS per-game PS1 clock presets (versioned in romfs/presets).
CFLAGS	+=	-DPSX3D_PS1_OVERCLOCK_PRESETS

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11

ASFLAGS	:=	-g $(ARCH)
# Core first, then libraries, then the frontend (core-first.ld): frontend
# changes never move the core. Check: tools/layout/check.sh.
PICA_SPECS := $(TOPDIR)/core-first.specs
ifneq ($(wildcard $(SYSTEMS:%=$(TOPDIR)/../../systems/%/core.mk)),)
PICA_SPECS := $(TOPDIR)/breadbox.specs
endif
LDFLAGS	=	-specs=$(PICA_SPECS) -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LDFLAGS += -Wl,--wrap=GSPGPU_FlushDataCache,--wrap=C3D_DrawElements,--wrap=C3D_GetCmdBufUsage,-z,noexecstack
LDFLAGS += -Wl,--wrap=fread
# Old-mode builds are private device benchmarks. Real games still call the
# same SDK APIs, with the wrappers linked after the protected frame code.
ifeq ($(BB_OLDMODE),1)
CFLAGS += -DBB_OLDMODE
LDFLAGS += -Wl,--wrap=APT_CheckNew3DS,--wrap=CFGU_GetSystemModel,--wrap=threadCreate
LDFLAGS += -Wl,--wrap=APT_SetAppCpuTimeLimit,--wrap=APT_GetAppCpuTimeLimit
endif
# save states and memory cards through PSX3D (statefile.c, emu.c)
LDFLAGS += -Wl,--wrap=retro_serialize,--wrap=retro_unserialize,--wrap=LoadMcd,--wrap=Apply_Hacks_Cdrom
LDFLAGS += -Wl,--wrap=C3D_UpdateUniforms,--wrap=C3Di_LoadShaderUniforms,--wrap=C3Di_DirtyUniforms
LDFLAGS += -Wl,--wrap=C3D_DrawArrays,--wrap=GX_TextureCopy
# Real 3D draw-order layers (gpustereo_layers.c) hook into the existing code
LDFLAGS += -Wl,--wrap=gs_shift,--wrap=gs_core_frame,--wrap=gs_core_alloc,--wrap=gs_core_clear,--wrap=gs_core_free
LDFLAGS += -Wl,--wrap=gpustereo_status,--wrap=pica_picture,--wrap=gs_flat

# Keep rc9 archive members after replacing the old image backdrop. Their
# removal would shift gameplay library code on Old 3DS. Never executed here.
LDFLAGS += -Wl,-u,Tex3DS_TextureImportStdio,-u,Tex3DS_GetSubTexture,-u,Tex3DS_TextureFree,-u,fmodf

# Systems with their own core (systems/<id>/core.mk, built by the root
# Makefile's system-cores): their namespaced blobs, headers and libraries, the
# PS1 archive copy that exposes the shared executable arena, the PS1 handoff
# diagnostics and the linker profile with each system's arena overlay.
CORE_SYSTEMS := $(patsubst $(TOPDIR)/../../systems/%/core.mk,%,$(wildcard $(SYSTEMS:%=$(TOPDIR)/../../systems/%/core.mk)))
include $(CORE_SYSTEMS:%=$(TOPDIR)/../../systems/%/core.mk)
# A loadable core (core.mk <id>_CORE_LOADABLE_KIB) is linked on its own right after the app (tools/build/core-loadable.py)
# and loaded from RomFS: it is not in the app's link, and the app's profile is the one without it.
LOADABLE_SYSTEMS := $(foreach s,$(CORE_SYSTEMS),$(if $(filter-out 0,$($(s)_CORE_LOADABLE_KIB)),$(s)))
LINKED_CORES := $(filter-out $(LOADABLE_SYSTEMS),$(CORE_SYSTEMS))
LINKED_SYSTEMS := $(filter-out $(LOADABLE_SYSTEMS),$(SYSTEMS))
CORE_BLOBS := $(foreach s,$(LINKED_CORES),$(TOPDIR)/../../build/systems/$(s)/$(s)_core_blob.o)
LOADABLE_BLOBS := $(foreach s,$(LOADABLE_SYSTEMS),$(TOPDIR)/../../build/systems/$(s)/$(s)_core_blob.o)
# The app functions a loadable core calls are kept by name (core-blob.py writes the list).
LDFLAGS += $(foreach s,$(LOADABLE_SYSTEMS),-Wl,@$(TOPDIR)/../../build/systems/$(s)/app-exports.rsp)
ifneq ($(CORE_SYSTEMS),)
LDFLAGS += -Wl,--wrap=retro_init,--wrap=retro_deinit
# Blocks of <=64 bytes come from a fixed pool (app/ui/bb_smallheap.c) so they
# can never split the heap between systems' big blocks.
LDFLAGS += -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc
# The PS1 teardown skips GPU work once the app is closing (app/ui/breadbox_handoff.c).
LDFLAGS += -Wl,--wrap=retro_unload_game,--wrap=video_game_end,--wrap=gxCmdQueueRun
CORELIB := $(TOPDIR)/../../build/systems/ps1/pcsx_rearmed_libretro_ctr.a
SYSTEM_LDSCRIPT := $(TOPDIR)/core-first-breadbox.ld
CFLAGS += $(foreach s,$(CORE_SYSTEMS),$(addprefix -I$(TOPDIR)/../../,$($(s)_CORE_INCLUDES)))
endif

LIBS	:= $(CORELIB) -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpng16 -lz -lctru -lm
ifneq ($(CORE_SYSTEMS),)
LIBS += $(CORE_BLOBS) -lctru $(foreach s,$(LINKED_CORES),$($(s)_CORE_LIBS)) -lz -lm
endif

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:= $(foreach s,$(CORE_SYSTEMS),$(addprefix $(TOPDIR)/../../,$($(s)_CORE_LIBDIRS))) $(CTRULIB) $(PORTLIBS)


#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
.DEFAULT_GOAL := all
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

SYSTEM_TABLE := $(CURDIR)/$(BUILD)/systems_table.c
$(shell mkdir -p $(CURDIR)/$(BUILD))
$(shell python3 ../../tools/build/systems-table.py $(SYSTEM_TABLE) $(SYSTEMS))

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
ifneq ($(BB_OLDMODE),1)
CFILES := $(filter-out bb_oldmode.c,$(CFILES))
endif
# Fixed link order (link-order.txt): moving a file between folders or building
# under another locale leaves the code layout unchanged; unlisted files follow.
LINK_ORDER := $(shell grep -E '^[a-z0-9_]+\.c$$' $(TOPDIR)/link-order.txt)
CFILES := $(foreach f,$(LINK_ORDER),$(filter $(f),$(CFILES))) $(sort $(filter-out $(LINK_ORDER),$(CFILES)))
# Layered 3D for Game Boy and Game Boy Color (the right-eye picture, systems/gb/gb_stereo_*): on with them by default
# (apps/breadbox.mk BB_GB_LAYER3D ?= 1). BB_GB_LAYER3D=0: the files are not built, the runner has no stereo path and no
# stereo render target is ever made for a Game Boy game (the slider shows the flat picture).
ifneq ($(BB_GB_LAYER3D),1)
CFILES := $(filter-out gb_stereo_ctr.c gb_stereo_gpu.c gb_stereo_cpu.c,$(CFILES))
else ifeq ($(BB_GB_LAYER3D_GPU),1)
CFILES := $(filter-out gb_stereo_cpu.c,$(CFILES))
else
CFILES := $(filter-out gb_stereo_gpu.c,$(CFILES))
endif
CFILES += systems_table.c
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
# Reject collisions across C, C++ and assembly before VPATH selects one.
SOURCE_BASENAMES := $(basename $(CFILES) $(CPPFILES) $(SFILES))
DUPLICATE_SOURCES := $(sort $(foreach f,$(SOURCE_BASENAMES),$(if $(word 2,$(filter $(f),$(SOURCE_BASENAMES))),$(f))))
ifneq ($(strip $(DUPLICATE_SOURCES)),)
$(error Duplicate source basenames: $(DUPLICATE_SOURCES))
endif
PICAFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
ifneq ($(BB_GB_LAYER3D)$(BB_GB_LAYER3D_GPU),11)
PICAFILES := $(filter-out gb_stereo_gpu.v.pica,$(PICAFILES))
endif
# The spines' light (box_light.c) is not in builds of trunk's flat look.
ifneq ($(findstring -DBB_SHELF_FLAT_LOOK,$(EXTRA_DEFS)),)
PICAFILES := $(filter-out box_light.v.pica,$(PICAFILES))
endif
SHLISTFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))
GFXFILES	:=	$(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.t3s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
	export LD	:=	$(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
	export LD	:=	$(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

#---------------------------------------------------------------------------------
ifeq ($(GFXBUILD),$(BUILD))
#---------------------------------------------------------------------------------
export T3XFILES :=  $(GFXFILES:.t3s=.t3x)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
export ROMFS_T3XFILES	:=	$(patsubst %.t3s, $(GFXBUILD)/%.t3x, $(GFXFILES))
export T3XHFILES		:=	$(patsubst %.t3s, $(BUILD)/%.h, $(GFXFILES))
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

# picadirect.o, presetupdate.o, uploadskip.o, display.o and boxart.o link after
# every other frontend object, so they move no existing frontend code
# (docs/building.md); presetupdate.o and boxart.o run only in the idle
# library, display.o once per picture. Share PSX3D (qrcode.o, share.o, mp_ui.o)
# and playlog.o (library play history and favourites) follow; the save code
# links last. cmdroom.o's code is PSX3D_COLD (after everything);
# gpustereo_layers.o (New 3DS 3D) comes last.
LATE_OFILES := picadirect.o presetupdate.o uploadskip.o display.o boxart.o qrcode.o share.o mp_ui.o playlog.o history.o safefile.o saveid.o savestates.o statefile.o scene.o icons.o cmdroom.o gpustereo_layers.o whatsnew.o whatsnew_seen.o whatsnew_model.o whatsnew_ui.o config_scope.o gba_settings.o app_version.o ui_dialog.o ui_card.o ui_card_slide.o shelf_card.o ui_prose.o ui_marquee.o
LATE_OFILES += $(patsubst %.c,%.o,$(filter bb_oldmode.c,$(CFILES)))
export OFILES_SOURCES 	:=	$(CPPFILES:.cpp=.o) $(filter-out $(LATE_OFILES),$(CFILES:.c=.o)) $(SFILES:.s=.o) $(LATE_OFILES)

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES)) \
			$(PICAFILES:.v.pica=.shbin.o) $(SHLISTFILES:.shlist=.shbin.o) \
			$(addsuffix .o,$(T3XFILES))

# Link the spine material after the existing frontend objects.
export OFILES_SOURCES := $(filter-out spine_finish.o,$(OFILES_SOURCES)) spine_finish.o

# Keep these cold helpers after the existing objects in the pinned link order.
LATE_ADAPTER_OBJECTS := state_ext.o state_ext_gpu.o ps1_timing.o statsview_release.o
export OFILES_SOURCES := $(filter-out $(LATE_ADAPTER_OBJECTS),$(OFILES_SOURCES)) $(filter $(LATE_ADAPTER_OBJECTS),$(OFILES_SOURCES))

# The page turn's menu objects link last in the gap pool.
PAGE_TURN_OFILES := page_turn_model.o page_curl_draw.o page_turn.o
export OFILES_SOURCES := $(filter-out $(PAGE_TURN_OFILES),$(OFILES_SOURCES)) $(PAGE_TURN_OFILES)
export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)

export HFILES	:=	$(PICAFILES:.v.pica=_shbin.h) $(SHLISTFILES:.shlist=_shbin.h) \
			$(addsuffix .h,$(subst .,_,$(BINFILES))) \
			$(GFXFILES:.t3s=.h)

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/../../include/breadbox -I$(CURDIR)/$(BUILD)
# The shell's own headers (app/ui, platform/3ds) are on the path only for shell
# objects; systems/ code reaches the shell through include/breadbox
# (tools/architecture/include-graph.py checks it).
export SHELL_INCLUDE	:=	-I$(CURDIR)/../../app/ui -I$(CURDIR)/../../platform/3ds
export SHELL_OFILES	:=	$(foreach dir,../../app/ui ../../app/settings ../../app/services ../../platform/3ds,$(patsubst %.c,%.o,$(notdir $(wildcard $(dir)/*.c))))

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS	:=	$(if $(NO_SMDH),,$(OUTPUT).smdh)

ifeq ($(strip $(ICON)),)
	icons := $(wildcard *.png)
	ifneq (,$(findstring $(TARGET).png,$(icons)))
		export APP_ICON := $(TOPDIR)/$(TARGET).png
	else
		ifneq (,$(findstring icon.png,$(icons)))
			export APP_ICON := $(TOPDIR)/icon.png
		endif
	endif
else
	export APP_ICON := $(TOPDIR)/$(ICON)
endif

ifeq ($(strip $(NO_SMDH)),)
	export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
endif

ifneq ($(ROMFS),)
	export _3DSXFLAGS += --romfs=$(CURDIR)/$(ROMFS)
endif

.PHONY: all clean

#---------------------------------------------------------------------------------

# A converted graphic is stale when the PNG its .t3s names changes, not only the .t3s. (tex3ds -d
# writes the PNG into a .d file, but only the inner make reads those and it converts nothing.)
ifneq ($(GFXBUILD),$(BUILD))
$(foreach t,$(GFXFILES),$(eval $(GFXBUILD)/$(t:.t3s=.t3x) $(BUILD)/$(t:.t3s=.h) : $(addprefix $(CURDIR)/$(GRAPHICS)/,$(filter %.png,$(shell cat $(CURDIR)/$(GRAPHICS)/$(t))))))
endif

all: $(BUILD) $(GFXBUILD) $(DEPSDIR) $(ROMFS_T3XFILES) $(T3XHFILES)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

ifneq ($(GFXBUILD),$(BUILD))
$(GFXBUILD):
	@mkdir -p $@
endif

ifneq ($(DEPSDIR),$(BUILD))
$(DEPSDIR):
	@mkdir -p $@
endif

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(GFXBUILD)

#---------------------------------------------------------------------------------
$(GFXBUILD)/%.t3x	$(BUILD)/%.h	:	%.t3s
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@tex3ds -i $< -H $(BUILD)/$*.h -d $(DEPSDIR)/$*.d -o $(GFXBUILD)/$*.t3x

#---------------------------------------------------------------------------------
else

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
# the room's baked files are packed as they are: a new bake must repack the .3dsx (the CIA recipe always packs)
$(OUTPUT).3dsx	:	$(OUTPUT).elf $(_3DSXDEPS) $(TOPDIR)/$(GFXBUILD)/whatsnew.txt $(wildcard $(TOPDIR)/$(ROMFS)/room/*) $(wildcard $(TOPDIR)/$(ROMFS)/font/*)

$(OFILES_SOURCES) : $(HFILES)

$(OUTPUT).elf	:	$(OFILES) $(CORELIB) $(CORE_BLOBS) $(SYSTEM_LDSCRIPT) $(TOPDIR)/core-first.ld $(TOPDIR)/core-first.specs

# After the app's link: its identity, then every loadable core against it (so every relink relinks them).
LOADABLE_LINK := $(TOPDIR)/../../tools/build/core-loadable.py
ifneq ($(LOADABLE_SYSTEMS),)
$(OUTPUT).elf: $(LOADABLE_BLOBS) $(LOADABLE_LINK) $(TOPDIR)/../../tools/build/core_memory.py
endif

ifneq ($(LOADABLE_SYSTEMS),)
# The 3DSX carries the RomFS: its core images must be the ones linked against this ELF (identity, CRC).
.PHONY: loadable-verified
loadable-verified: $(OUTPUT).elf
	$(SILENTCMD)python3 $(LOADABLE_LINK) verify $(OUTPUT).elf $(SYSTEMS)
$(OUTPUT).3dsx: loadable-verified
endif

ifeq ($(sort $(LINKED_SYSTEMS)),$(strip gba ps1))
LAYOUT_LINK := $(TOPDIR)/../../tools/build/menu-layout.py
$(OUTPUT).elf: $(LAYOUT_LINK) $(TOPDIR)/breadbox.specs $(TOPDIR)/../../systems/gba/core-text.ld
	$(SILENTMSG) linking $(notdir $@)
	$(ADD_COMPILE_COMMAND) end
	$(SILENTCMD)python3 $(LAYOUT_LINK) $(SYSTEM_LDSCRIPT) $(OFILES_SOURCES) $(filter gb_stereo_gpu.shbin.o box_light.shbin.o,$(OFILES_BIN)) $(CORELIB) -- $(LD) $(LDFLAGS) $(OFILES) $(LIBPATHS) $(LIBS) -o $@
	$(SILENTCMD)$(NM) -CSn $@ > $(notdir $*.lst)
ifneq ($(LOADABLE_SYSTEMS),)
	$(SILENTCMD){ python3 $(LOADABLE_LINK) stamp $@ && $(foreach s,$(LOADABLE_SYSTEMS),python3 $(LOADABLE_LINK) link $(s) $@ &&) true; } \
		|| { rm -f $@; exit 1; }   # no ELF without its core images: the next make relinks both
endif
endif

.PHONY: oldmode-config-force
oldmode-config-force:
.oldmode-config: oldmode-config-force
	@printf '%s\n' '$(filter 1,$(BB_OLDMODE))' | cmp -s - $@ || printf '%s\n' '$(filter 1,$(BB_OLDMODE))' > $@
main.o devcontrol.o: .oldmode-config

# Every object follows EXTRA_DEFS (UI fixture builds add -DBB_UI_FIXTURES): a build with other definitions
# recompiles instead of linking objects compiled for the previous one (tools/build/hooks-link.sh relies on it).
.PHONY: extra-defs-force
extra-defs-force:
.extra-defs: extra-defs-force
	@printf '%s\n' '$(EXTRA_DEFS)' | cmp -s - $@ || printf '%s\n' '$(EXTRA_DEFS)' > $@
$(OFILES_SOURCES): .extra-defs

# Variants of the Game Boy family (on by default, apps/breadbox.mk): BB_GB_NEW_ONLY=1 makes it a New 3DS system,
# BB_GB_BETA=1 puts "(beta)" in its name. Never set in a default build.
GB_VARIANT := $(if $(filter 1,$(BB_EXPERIMENTAL_GB)),gb )$(if $(filter 1,$(BB_GB_NEW_ONLY)),new-only )$(if $(filter 1,$(BB_GB_BETA)),beta )$(if $(filter 1,$(BB_GB_LAYER3D)),layer3d )$(if $(filter 1,$(BB_GB_LAYER3D_GPU)),layer3d-gpu)
.PHONY: gb-variant-force
gb-variant-force:
.gb-variant: gb-variant-force
	@printf '%s\n' '$(GB_VARIANT)' | cmp -s - $@ || printf '%s\n' '$(GB_VARIANT)' > $@
# Cheat validation changes a header shared by more than one system.
$(OFILES_SOURCES): .gb-variant
ifeq ($(BB_EXPERIMENTAL_GB),1)
# Fast forward and rewind for the libretro runner (retro_speed.c; one block for the rewind history in retro_rewind.c;
# the FF / Rewind key rows of the Button mappings page). Absent from default builds: their bytes stay identical.
sys_gb.o retro_ctr.o retro_rewind.o retro_rewind_host.o retro_speed.o bb_controls.o bb_feature_ui.o settings_ui.o config.o: CFLAGS += -DBB_RETRO_SPEED
# Game Boy and Game Boy Color have separate thumbnail databases: the cover code may name several per system.
covers_fetch.o covers_match.o: CFLAGS += -DBB_COVER_MULTIDB
# A postcard picture that cannot be taken is reported and the older picture file stays (bb_save.c).
bb_save.o bb_pause.o retro_ctr.o: CFLAGS += -DBB_PICTURE_LOSS_KEEP
# A refused Game Boy file says why (main.c asks the adapter).
main.o: CFLAGS += -DBB_REFUSAL_REASONS
# A remote load whose run failed before the game started is answered with the reason (the remote stays open); Game Boy
# builds first (refusal paths are tested there); the shipping build gets it with a layout-checked change.
main.o devcontrol.o: CFLAGS += -DBB_REMOTE_RUN_FAILED_REPLY
# The remote status reports what the last launch had once the menus let go (largest linear and heap blocks), so a remote
# pre-check of a large cartridge sees what a launch really gets, not the library's numbers.
devcontrol.o bb_memprobe.o: CFLAGS += -DBB_REMOTE_LAUNCH_MEMORY
# The runner ends a session whose core ran out of its memory, or whose picture texture cannot be made, with the memory
# message (retro_ctr.c); the Game Boy entry wrappers see the core's session memory (systems/gb/gb_mem.h).
retro_ctr.o retro_rewind_host.o retro_speed.o: CFLAGS += -DBB_CORE_MEMORY_RULES
ifeq ($(BB_GB_LAYER3D),1)
retro_ctr.o: CFLAGS += -DBB_RETRO_LAYERED_PICTURE
sys_gb.o: CFLAGS += -DBB_GB_LAYER3D
ifeq ($(BB_GB_LAYER3D_GPU),1)
gb_stereo_ctr.o: CFLAGS += -DBB_GB_LAYER3D_GPU
endif
endif
# The runner functions only the Game Boy uses go to the layout's gaps (systems/common/retro_host.c).
retro_host.o bb_session.o bb_profile.o: CFLAGS += -DBB_RUNNER_GAPS
retro_bindings_gb.o: CFLAGS += -I$(TOPDIR)/../../systems/gb

endif
ifeq ($(BB_GB_NEW_ONLY),1)
sys_gb.o: CFLAGS += -DBB_GB_NEW_ONLY
endif
ifeq ($(BB_GB_BETA),1)
sys_gb.o: CFLAGS += -DBB_GB_BETA
endif

#---------------------------------------------------------------------------------
# you need a rule like this for each extension you use as binary data
#---------------------------------------------------------------------------------
%.bin.o	%_bin.h :	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
.PRECIOUS	:	%.t3x %.shbin
#---------------------------------------------------------------------------------
%.t3x.o	%_t3x.h :	%.t3x
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

#---------------------------------------------------------------------------------
%.shbin.o %_shbin.h : %.shbin
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)
	$(if $(filter gb_stereo_gpu.shbin,$(notdir $<)),$(OBJCOPY) --rename-section .rodata.gb_stereo_gpu_shbin=.bb_menu.rodata.gb_stereo_gpu gb_stereo_gpu.shbin.o)
	$(if $(filter box_light.shbin,$(notdir $<)),$(OBJCOPY) --rename-section .rodata.box_light_shbin=.bb_menu.text.box_light box_light.shbin.o)

# A dependency file names a shader header by absolute path: the same file as $(HFILES)' relative name, made once.
$(DEPSDIR)/%_shbin.h : %_shbin.h ;

# Kept from the presets round: the frontend's code layout (not the core's)
# with it is the one measured on the Old 3DS (docs/building.md).
presets.o: CFLAGS += -Os
# save names: runs once per game start, kept small
saveid.o: CFLAGS += -Os
# preset updates: once a day in the library, kept small
presetupdate.o: CFLAGS += -Os
# what the core's states leave out: runs at saves and loads only, kept small
state_ext.o state_ext_gpu.o: CFLAGS += -Os
# Size-optimize the cold menu paths: import, files, covers and spine logos, cheats, settings, history, save states.
COMPACT_OFILES := bb_cheatdb.o bb_cheats.o boxart.o browser.o doodle.o gba_save_scan.o ui_questions.o bb_feature_ui.o bb_profile.o breadbox_import.o cheat_undo.o cheats.o \
	config.o covers_disk.o covers_fetch.o covers_jobs.o covers_fill.o covers_match.o covers_png.o covers_spine.o devupdate.o \
	gba_cheat_code.o gba_cheats.o gba_library.o gba_saveid.o gba_settings.o gba_state_bios.o history.o playlog.o \
	postcard_files.o ps1_library_import.o ps1_settings_ui.o safefile.o savestates.o settings_ui.o shelf_frame.o shelf_scene_title.o spine_caps.o spine_finish.o spine_kept.o spine_logo.o spine_paper.o \
	statefile.o update_model.o

# Fixture builds add remote control, input injection and UI tracing to the same
# fixed executable segment. Keep those additional objects small too.
ifneq ($(filter -DBB_UI_FIXTURES -DBB_UI_FIXTURES=1,$(EXTRA_DEFS)),)
COMPACT_OFILES += devcontrol.o devnet.o fixture_lifecycle.o input_fixture.o ui_fixture.o ui_trace.o ui_trace_views.o
endif
$(COMPACT_OFILES): CFLAGS += -Oz
$(COMPACT_OFILES): $(TOPDIR)/Makefile
# the core's state layout (statefile.c reads core headers)
statefile.o state_ext.o state_ext_gpu.o ps1_timing.o: CFLAGS += -I$(COREDIR)/include
$(SHELL_OFILES): CFLAGS += $(SHELL_INCLUDE)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------

# Diagnostic only; ordinary and release builds contain no trace or new wrappers.
ifeq ($(HT_TRACE),1)
CFLAGS += -DHT_TRACE -include $(TOPDIR)/../../app/ui/ht_calls.h
endif

# Remote reports identify the actual source revision. Recompile the small remote
# status module on each build so committing/changing sources cannot leave an old ID.
# In the container (no .git) tools/build/container.sh passes the host's describe as PSX3D_DESCRIBE.
.PHONY: build-identity-force
build-identity-force:
devcontrol.o: build-identity-force
devcontrol.o: CFLAGS += -DBB_SOURCE_REV=\"$(or $(shell git -C $(TOPDIR)/../.. describe --always --abbrev=12 --dirty 2>/dev/null),$(PSX3D_DESCRIBE),unversioned)\"
