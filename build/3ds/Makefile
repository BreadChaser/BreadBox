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
include $(TOPDIR)/../../systems/gba/speed.mk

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
# Separate object directories per build configuration so switching RELEASE,
# BB_NEW_GAME_FOLDERS, GB/NES/SNES flags or EXTRA_DEFS reuses each profile's objects.
_EMPTY :=
_SPACE := $(_EMPTY) $(_EMPTY)
BUILD_CFG_PARTS := r$(if $(filter 0,$(BB_DEV_REMOTE)),0,1) \
	f$(if $(filter 1,$(BB_NEW_GAME_FOLDERS)),1,0) \
	g$(if $(filter 1,$(BB_EXPERIMENTAL_GB)),1,0) \
	n$(if $(filter 1,$(BB_EXPERIMENTAL_NES)),1,0) \
	l$(if $(filter 1,$(BB_GB_LAYER3D)),1,0)
ifeq ($(BB_OLDMODE),1)
BUILD_CFG_PARTS += old
endif
ifeq ($(BB_EXPERIMENTAL_SNES),1)
BUILD_CFG_PARTS += snes$(if $(filter 1,$(BB_SNES_EMULATOR_TEST)),emu,)
endif
ifeq ($(BB_EXPERIMENTAL_NDS),1)
BUILD_CFG_PARTS += nds$(if $(filter 1,$(BB_NDS_EMULATOR_TEST)),emu,)
endif
ifeq ($(BB_GB_NEW_ONLY),1)
BUILD_CFG_PARTS += gbnew
endif
ifeq ($(BB_GB_BETA),1)
BUILD_CFG_PARTS += gbbeta
endif
ifeq ($(HT_TRACE),1)
BUILD_CFG_PARTS += ht
endif
ifeq ($(BB_HOME_IMAGE_POISON),1)
BUILD_CFG_PARTS += poison
endif
ifneq ($(strip $(EXTRA_DEFS)),)
BUILD_CFG_PARTS += x$(shell printf '%s' '$(EXTRA_DEFS)' | sha256sum | cut -c1-8)
endif
BUILD_CFG := $(subst $(_SPACE),-,$(strip $(BUILD_CFG_PARTS)))
BUILD		:=	$(APP_BUILD)-$(BUILD_CFG)
SOURCES		:=	../../app/ui ../../app/settings ../../app/services ../../platform/3ds $(addprefix ../../systems/,$(SYSTEMS))
SOURCES += ../../systems/common $(wildcard $(SYSTEMS:%=../../build/systems/%))
ifeq ($(BB_EXPERIMENTAL_NDS),1)
SOURCES += ../../systems/nds/pica   # the DS picture's PICA200 drawing (citro3d): the app's side, the image has no GPU code
endif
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
CFLAGS += $(if $(filter nes,$(SYSTEMS)),-DBB_STATE_PREFLIGHT -DBB_CHEAT_EXTENDED_KEY=1 -DBB_NES_RESIDENT_CART=1)
ifeq ($(BB_EXPERIMENTAL_NDS),1)
CFLAGS += -DBB_EXPERIMENTAL_NDS=1 -I$(TOPDIR)/../../systems/nds -I$(TOPDIR)/../../systems/nds/cpu -I$(TOPDIR)/../../systems/nds/core -I$(TOPDIR)/../../systems/nds/jit -I$(TOPDIR)/../../systems/nds/gpu
endif
CFLAGS += -DPICA_LAYOUT_NAME=\"split\"

CFLAGS	+=	$(INCLUDE) -D__3DS__ $(EXTRA_DEFS) $(gba_speed_flags) $(if $(filter 1,$(BB_NEW_GAME_FOLDERS)),-DBB_NEW_GAME_FOLDERS=1) -DBB_DEV_REMOTE=$(BB_DEV_REMOTE) -I$(COREDIR)/deps/libretro-common/include $(if $(filter 1,$(BB_EXPERIMENTAL_GB)),-DBB_CHEAT_VALIDATION)
# The CHD probe hands the PS1 core's libchdr the handle it reads: built like the core
# (core/Makefile.libretro, platform ctr: USE_LIBRETRO_VFS), checked by tests/bb_disc.
bb_disc.o: CFLAGS += -DUSE_LIBRETRO_VFS
# New 3DS per-game PS1 clock presets (versioned in romfs/presets).
CFLAGS	+=	-DPSX3D_PS1_OVERCLOCK_PRESETS

ifeq ($(BB_EXPERIMENTAL_NES),1)
CFLAGS += -DBB_NES_STUDIO
endif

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
LDFLAGS += -Wl,--wrap=video_present,--wrap=video_present_screens
LDFLAGS += -Wl,--wrap=pica_display_changed
LDFLAGS += -Wl,--wrap=ui_text_ex,--wrap=fread,--wrap=gspPresentBuffer
# The PlayStation loop paces on the refresh callback, which citro3d replaces on the way back from the HOME Menu (renderqueue.c)
LDFLAGS += -Wl,--wrap=C3Di_RenderQueueEnableVBlank
# The in-game bottom screen's idle dim reaches the pinned PlayStation and Game Boy Advance code through these (bottom_dim_hooks.c)
LDFLAGS += -Wl,--wrap=states_run,--wrap=states_backup_slot_expected
LDFLAGS += -Wl,--wrap=statsview_begin,--wrap=statsview_redraw,--wrap=statsview_draw,--wrap=ui_play_poll,--wrap=ui_game_notice
# The dark pen play panel draws the PlayStation and Game Boy Advance touch controls (play_panel.c)
# The row-count entry precedes the fixed play-panel code even without the old editor.
LDFLAGS += -Wl,--undefined=input_controls_count
LDFLAGS += -Wl,--wrap=input_transport_handler,--wrap=input_keys_held,--wrap=gba_speed_input,--wrap=bb_controls_hotkey
LDFLAGS += -Wl,--wrap=input_map_raw,--wrap=input_map_get,--wrap=input_map_set,--wrap=input_map_reset
LDFLAGS += -Wl,--wrap=ui_play_draw,--wrap=settings_ui_run
ifneq ($(filter -DBB_GBA_TRIAL_MIXER -DBB_GBA_TRIAL_MIXER=1,$(gba_speed_flags)),)
LDFLAGS += -Wl,--wrap=gpsp_retro_run
endif
# Old-mode builds are private device benchmarks. Real games still call the
# same SDK APIs, with the wrappers linked after the protected frame code.
ifeq ($(BB_OLDMODE),1)
CFLAGS += -DBB_OLDMODE
LDFLAGS += -Wl,--wrap=APT_CheckNew3DS,--wrap=CFGU_GetSystemModel,--wrap=threadCreate
LDFLAGS += -Wl,--wrap=APT_SetAppCpuTimeLimit,--wrap=APT_GetAppCpuTimeLimit
endif
# save states and memory cards through PSX3D (statefile.c, emu.c)
LDFLAGS += -Wl,--wrap=retro_serialize,--wrap=retro_unserialize,--wrap=LoadMcd,--wrap=Apply_Hacks_Cdrom,--wrap=psxMemReset,--wrap=gamecfg_load
LDFLAGS += -Wl,--wrap=C3D_UpdateUniforms,--wrap=C3Di_LoadShaderUniforms,--wrap=C3Di_DirtyUniforms
LDFLAGS += -Wl,--wrap=C3D_DrawArrays,--wrap=GX_TextureCopy
# Real 3D draw-order layers (gpustereo_layers.c) hook into the existing code
LDFLAGS += -Wl,--wrap=gs_shift,--wrap=gs_core_frame,--wrap=gs_core_alloc,--wrap=gs_core_clear,--wrap=gs_core_free
LDFLAGS += -Wl,--wrap=gpustereo_status,--wrap=pica_picture,--wrap=gs_flat

# Keep rc9 archive members after replacing the old image backdrop. Their
# removal would shift gameplay library code on Old 3DS. Never executed here.
# The HOME Menu shortcut action will enter at this seam once its UI is approved.
LDFLAGS += -Wl,-u,bb_forwarder_add
LDFLAGS += -Wl,-u,Tex3DS_TextureImportStdio,-u,Tex3DS_GetSubTexture,-u,Tex3DS_TextureFree,-u,fmodf
# The old Controls list's callers are gone; these PlayStation functions stay in the image so the pinned frame code and the cores keep
# their addresses (their removal moved both up one page). No caller, no behavior: they go at the next planned re-layout.
LDFLAGS += -Wl,-u,input_control_cycle,-u,input_controls_help,-u,input_control_label,-u,config_control_overridden
ifeq ($(BB_DEV_REMOTE),0)
# Retain read-only status/getter symbols only referenced by devcontrol/devnet so
# --gc-sections does not shift pinned frame/play-control objects in release builds.
LDFLAGS += -Wl,-u,emu_frontend_stats,-u,gpustereo_status,-u,gs_core_counts,-u,gs_core_queue,-u,input_remote_key,-u,C3D_FrameSync,-u,statsview_emulated,-u,video_stereo_on,-u,video_top_aa,-u,ws_identity
endif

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

FORWARDER_CTRU := $(TOPDIR)/$(BUILD)/libctru.a
LIBS	:= $(CORELIB) -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpng16 -lz $(FORWARDER_CTRU) -lm
ifneq ($(CORE_SYSTEMS),)
LIBS += $(CORE_BLOBS) $(FORWARDER_CTRU) $(foreach s,$(LINKED_CORES),$($(s)_CORE_LIBS)) -lz -lm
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
ifeq ($(filter $(BUILD) $(APP_BUILD),$(notdir $(CURDIR))),)
.DEFAULT_GOAL := all
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

ifeq ($(filter image-only,$(MAKECMDGOALS)),image-only)
_ACTIVE_CFG_NOW := $(strip $(shell cat $(CURDIR)/.active-cfg 2>/dev/null))
ifneq ($(_ACTIVE_CFG_NOW),$(BUILD_CFG))
$(error FAIL image-only: active build config ($(or $(_ACTIVE_CFG_NOW),none)) does not match $(BUILD_CFG); run full 'make' first)
endif
endif

SYSTEM_TABLE := $(CURDIR)/$(BUILD)/systems_table.c
$(shell mkdir -p $(CURDIR)/$(BUILD) $(CURDIR)/generated)
$(shell python3 ../../tools/build/systems-table.py $(SYSTEM_TABLE) $(SYSTEMS))
RESIDENT_PARTS_GEN := $(shell python3 ../../tools/build/menu-overlay.py gen-resident $(CURDIR)/generated)
ifneq ($(strip $(RESIDENT_PARTS_GEN)),ok)
$(error menu-overlay.py gen-resident failed: $(RESIDENT_PARTS_GEN))
endif
# Remote reports read the source revision from RomFS (romfs:/build-rev.txt) instead of
# compiling -DBB_SOURCE_REV into devcontrol.o, so dirty/menu-only edits never relink BreadBox.elf.
# Shipping releases (RELEASE=1 / BB_DEV_REMOTE=0) never write or package build-rev.txt.
# In the container (no .git) tools/build/container.sh passes the host's describe as PSX3D_DESCRIBE.
BB_SOURCE_REV_VAL := $(if $(filter 1,$(BB_DEV_REMOTE)),$(or $(shell git -C $(TOPDIR)/../.. describe --always --abbrev=12 --dirty 2>/dev/null),$(PSX3D_DESCRIBE),unversioned),)
export BUILD_REV_FILE := $(if $(filter 1,$(BB_DEV_REMOTE)),$(TOPDIR)/$(ROMFS)/build-rev.txt,)
HOME_IMAGE_EXTRA_DEFINES := $(if $(filter 1,$(BB_NEW_GAME_FOLDERS)),,-DBB_NEW_GAME_FOLDERS=0) \
	$(if $(strip $(LOADABLE_SYSTEMS)),-DBB_RETRO_SPEED=1) \
	$(if $(filter nes,$(SYSTEMS)),-DBB_DESCRIPTOR_GAME_ROWS=1) \
	$(if $(filter 1,$(BB_HOME_IMAGE_POISON)),-DBB_HOME_IMAGE_POISON=1) \
	$(if $(filter 1,$(BB_EXPERIMENTAL_GB)),-DBB_PICTURE_LOSS_KEEP) \
	$(if $(filter 1,$(HT_TRACE)),-DHT_TRACE -include $(TOPDIR)/../../app/ui/ht_calls.h)
HOME_ALL_GEN := $(shell BB_BUILD_REV_VAL='$(BB_SOURCE_REV_VAL)' BB_HOME_CFLAGS_RAW='$(CFLAGS) $(HOME_IMAGE_EXTRA_DEFINES)' python3 ../../tools/build/menu-overlay.py gen-home-all $(CURDIR)/generated)
ifneq ($(strip $(HOME_ALL_GEN)),ok)
$(error menu-overlay.py gen-home-all failed: $(HOME_ALL_GEN))
endif
include $(CURDIR)/generated/image_sources.mk

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CFILES += folders_bridge.c
# Compile the cold forwarder sources only in its transient overlay.
FORWARDER_OVERLAY_SOURCES := bb_forwarder_arg.c bb_forwarder_identity.c bb_forwarder_icon.c bb_forwarder_sd.c bb_forwarder_search.c bb_forwarder_tx.c \
	forwarder_add.c forwarder_launch.c ps1_forwarder.c ps1_forwarder_disc.c
# Screens living in home.bbh / ingame.bbp come from generated/image_sources.mk.
CFILES := $(filter-out $(FORWARDER_OVERLAY_SOURCES) $(HOME_IMAGE_SOURCES) $(INGAME_IMAGE_SOURCES),$(CFILES))
ifeq ($(filter -DBB_GBA_TRIAL_MIXER -DBB_GBA_TRIAL_MIXER=1,$(gba_speed_flags)),)
CFILES := $(filter-out gba_native_mixer.c gba_mixer_switch.c,$(CFILES))
endif
CFILES += bb_home_exports_keep.c
ifeq ($(strip $(LOADABLE_SYSTEMS)),)
CFILES := $(filter-out gb_mem.c retro_turbo.c,$(CFILES))
endif
ifneq ($(BB_EXPERIMENTAL_SNES),1)
CFILES := $(filter-out core_blob_reader.c,$(CFILES))
endif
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
CFILES := $(filter-out gb_stereo_ctr.c gb_stereo_cpu.c,$(CFILES))
endif
# No developer remote in a shipping release (see apps/breadbox.mk).
ifeq ($(BB_DEV_REMOTE),0)
CFILES := $(filter-out devcontrol.c devnet.c dev_png.c devupdate.c,$(CFILES))
else
CFILES := $(filter-out devremote_stub.c,$(CFILES))
endif
CFILES += systems_table.c
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
ifeq ($(filter -DBB_GBA_TRIAL_MIXER -DBB_GBA_TRIAL_MIXER=1,$(gba_speed_flags)),)
SFILES := $(filter-out gba_mixer_arm.s,$(SFILES))
endif
# Reject collisions across C, C++ and assembly before VPATH selects one.
SOURCE_BASENAMES := $(basename $(CFILES) $(CPPFILES) $(SFILES))
DUPLICATE_SOURCES := $(sort $(foreach f,$(SOURCE_BASENAMES),$(if $(word 2,$(filter $(f),$(SOURCE_BASENAMES))),$(f))))
ifneq ($(strip $(DUPLICATE_SOURCES)),)
$(error Duplicate source basenames: $(DUPLICATE_SOURCES))
endif
PICAFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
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

# picadirect.o, uploadskip.o, display.o and boxart.o link after
# every other frontend object, so they move no existing frontend code
# (docs/building.md); boxart.o runs only in the idle
# library, display.o once per picture. Share PSX3D (qrcode.o, share.o, mp_ui.o)
# and playlog.o (library play history and favourites) follow; the save code
# links last. cmdroom.o's code is PSX3D_COLD (after everything);
# gpustereo_layers.o (New 3DS 3D) comes last.
LATE_OFILES := picadirect.o uploadskip.o display.o boxart.o qrcode.o share.o mp_ui.o playlog.o history.o safefile.o saveid.o savestates.o statefile.o scene.o icons.o cmdroom.o gpustereo_layers.o first_run.o whatsnew.o whatsnew_seen.o whatsnew_model.o whatsnew_ui.o config_scope.o config_customize.o gba_settings.o app_version.o ui_dialog.o ui_card.o ui_card_slide.o shelf_card.o ui_prose.o ui_marquee.o
LATE_OFILES += $(patsubst %.c,%.o,$(filter bb_oldmode.c,$(CFILES)))
LATE_OFILES += bb_launch_budget.o
LATE_OFILES += datapack.o datapack_files.o datapack_manifest.o covers_record.o
LATE_OFILES += bb_later.o older_points.o bb_home_exports_keep.o
# The app links the cover worker bridge. The resident module compiles covers_fetch.c.
COVER_OFILES := $(patsubst covers_fetch.o,covers_worker_bridge.o,$(filter-out covers_worker_bridge.o,$(CFILES:.c=.o)))
export OFILES_SOURCES 	:=	$(CPPFILES:.cpp=.o) $(filter-out $(LATE_OFILES),$(COVER_OFILES)) $(SFILES:.s=.o) $(filter-out $(HOME_IMAGE_SOURCES:.c=.o) $(INGAME_IMAGE_SOURCES:.c=.o),$(LATE_OFILES))

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES)) \
			$(PICAFILES:.v.pica=.shbin.o) $(SHLISTFILES:.shlist=.shbin.o) \
			$(addsuffix .o,$(T3XFILES))

export OFILES_SOURCES := $(filter-out shelf_color_cache.o,$(OFILES_SOURCES)) shelf_color_cache.o

# Link the spine material after the existing frontend objects.
export OFILES_SOURCES := $(filter-out spine_finish.o,$(OFILES_SOURCES)) $(if $(filter spine_finish.c,$(HOME_IMAGE_SOURCES)),,spine_finish.o)

# Keep these cold helpers after the existing objects in the pinned link order.
LATE_ADAPTER_OBJECTS := state_ext.o state_ext_gpu.o ps1_timing.o statsview_release.o ps1_scanout.o
export OFILES_SOURCES := $(filter-out $(LATE_ADAPTER_OBJECTS),$(OFILES_SOURCES)) $(filter $(LATE_ADAPTER_OBJECTS),$(OFILES_SOURCES))

# The page turn's menu objects link last in the gap pool.
PAGE_TURN_OFILES := page_turn_model.o page_curl_draw.o page_turn.o
export OFILES_SOURCES := $(filter-out $(PAGE_TURN_OFILES),$(OFILES_SOURCES)) $(PAGE_TURN_OFILES)
# Bounded network helpers link after the existing menu objects.
export OFILES_SOURCES := $(filter-out bb_dns.o,$(OFILES_SOURCES)) bb_dns.o
export OFILES_SOURCES := $(filter-out bb_paths.o,$(OFILES_SOURCES)) bb_paths.o
# The battery seal (game-folder builds only; an empty object otherwise) links after the path service it uses.
export OFILES_SOURCES := $(filter-out battery_seal.o,$(OFILES_SOURCES)) battery_seal.o
LATE_PROGRESS_OFILES := $(patsubst %.c,%.o,$(filter nes_progress.c,$(CFILES)))
export OFILES_SOURCES := $(filter-out $(LATE_PROGRESS_OFILES),$(OFILES_SOURCES)) $(LATE_PROGRESS_OFILES)
export OFILES_SOURCES := $(filter-out menu_look.o,$(OFILES_SOURCES)) menu_look.o
FIXED_LOADER_OFILES := menu_overlay_image.o bb_fixed_loader.o
MENU_OVERLAY_OFILES := $(FIXED_LOADER_OFILES) menu_overlay_run.o bb_menu_overlay.o
export OFILES_SOURCES := $(filter-out $(MENU_OVERLAY_OFILES),$(OFILES_SOURCES)) $(MENU_OVERLAY_OFILES)
STORAGE_OFILES := bb_storage.o home_continue_worker.o bb_continue_read.o
export OFILES_SOURCES := $(filter-out $(STORAGE_OFILES),$(OFILES_SOURCES)) $(STORAGE_OFILES)
export FORWARDER_OVERLAY_INPUTS := $(foreach f,$(FORWARDER_OVERLAY_SOURCES),$(firstword $(wildcard $(addsuffix /$(f),$(addprefix $(CURDIR)/,$(SOURCES))))))

# Names live in the menu gap pool, after the existing objects.
export OFILES_SOURCES := $(filter-out bb_names.o,$(OFILES_SOURCES)) bb_names.o
# Theme engine and shared bottom-screen chrome link last in the menu gap pool.
THEME_ENGINE_OFILES := theme_pack.o theme_assets.o r15_chrome.o r15_screens.o bb_slot_ui.o
export OFILES_SOURCES := $(filter-out $(THEME_ENGINE_OFILES),$(OFILES_SOURCES)) $(THEME_ENGINE_OFILES)
# Shelf return colours link after the existing menu objects.
export OFILES_SOURCES := $(filter-out shelf_colors.o,$(OFILES_SOURCES)) $(if $(filter shelf_colors.c,$(HOME_IMAGE_SOURCES)),,shelf_colors.o)
REVIEW_FIX_OFILES := $(filter gba_speed_log.o ps1_pause_save.o,$(OFILES_SOURCES))
export OFILES_SOURCES := $(filter-out $(REVIEW_FIX_OFILES),$(OFILES_SOURCES)) $(REVIEW_FIX_OFILES)
export OFILES_SOURCES := $(filter-out pause_panel.o,$(OFILES_SOURCES)) $(if $(filter pause_panel.c,$(INGAME_IMAGE_SOURCES)),,pause_panel.o)
# A first Play's folder behind the running game (game-folder builds; an empty object otherwise) links last.
export OFILES_SOURCES := $(filter-out bb_first_folder.o,$(OFILES_SOURCES)) $(filter bb_first_folder.o,$(OFILES_SOURCES))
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

.PHONY: all clean image-only

#---------------------------------------------------------------------------------

# A converted graphic is stale when the PNG its .t3s names changes, not only the .t3s. (tex3ds -d
# writes the PNG into a .d file, but only the inner make reads those and it converts nothing.)
ifneq ($(GFXBUILD),$(BUILD))
$(foreach t,$(GFXFILES),$(eval $(GFXBUILD)/$(t:.t3s=.t3x) $(BUILD)/$(t:.t3s=.h) : $(addprefix $(CURDIR)/$(GRAPHICS)/,$(filter %.png,$(shell cat $(CURDIR)/$(GRAPHICS)/$(t))))))
endif

all: $(BUILD) $(GFXBUILD) $(DEPSDIR) $(ROMFS_T3XFILES) $(T3XHFILES)
	@if [ -d "$(CURDIR)/$(APP_BUILD)" ] && [ ! -L "$(CURDIR)/$(APP_BUILD)" ]; then rm -rf "$(CURDIR)/$(APP_BUILD)"; fi
	@ln -sfn "$(BUILD)" "$(CURDIR)/$(APP_BUILD)"
	@printf '%s\n' '$(BUILD_CFG)' | cmp -s - "$(CURDIR)/.active-cfg" || printf '%s\n' '$(BUILD_CFG)' > "$(CURDIR)/.active-cfg"
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

image-only: $(BUILD) $(GFXBUILD) $(DEPSDIR) $(ROMFS_T3XFILES) $(T3XHFILES)
	@test -f $(OUTPUT).elf && test -f $(CURDIR)/generated/app-elf-digest.json || { echo "FAIL image-only: baseline $(OUTPUT).elf or generated/app-elf-digest.json missing; run 'make' once first" >&2; exit 1; }
	@test -f "$(CURDIR)/.active-cfg" && printf '%s\n' '$(BUILD_CFG)' | cmp -s - "$(CURDIR)/.active-cfg" || { echo "FAIL image-only: active build config ($$(cat $(CURDIR)/.active-cfg 2>/dev/null || echo none)) does not match $(BUILD_CFG); run full 'make' first" >&2; exit 1; }
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile IMAGE_ONLY=1
	@python3 $(CURDIR)/../../tools/layout/check-home-image-identity.py --check-digest $(CURDIR)/generated/app-elf-digest.json $(OUTPUT).elf --systems "$(SYSTEMS)"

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
	@rm -fr $(APP_BUILD) $(APP_BUILD)-* .active-cfg $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(GFXBUILD) $(CURDIR)/generated/app-elf-digest.json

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
$(OUTPUT).3dsx	:	$(OUTPUT).elf $(_3DSXDEPS) $(TOPDIR)/$(GFXBUILD)/whatsnew.txt $(wildcard $(TOPDIR)/$(ROMFS)/room/*) $(wildcard $(TOPDIR)/$(ROMFS)/font/*) $(wildcard $(TOPDIR)/$(ROMFS)/modules/*.bbm) $(wildcard $(TOPDIR)/$(ROMFS)/overlays/*.bbo) $(wildcard $(TOPDIR)/$(ROMFS)/spines/*)

$(OFILES_SOURCES) : $(HFILES)

$(FORWARDER_CTRU): $(CTRULIB)/lib/libctru.a $(TOPDIR)/../../tools/build/forwarder-libctru.py
	python3 $(TOPDIR)/../../tools/build/forwarder-libctru.py $(PREFIX)objdump $(OBJCOPY) $< $@

# Optional ccache wrapper for object compilation only (LD was fixed by := in the outer make).
ifneq ($(filter 0,$(BB_CCACHE)),0)
ifneq ($(strip $(CCACHE_DIR)),)
CC := $(TOPDIR)/../../tools/build/ccache-arm-gcc
CXX := $(TOPDIR)/../../tools/build/ccache-arm-g++
endif
endif

FRAME_LAYOUT_INPUTS := $(wildcard $(TOPDIR)/../../systems/*/frame-text.ld \
	$(TOPDIR)/../../systems/*/core-text.ld $(TOPDIR)/../../systems/*/core-cold.ld)
$(OUTPUT).elf	:	$(OFILES) $(CORELIB) $(CORE_BLOBS) $(FORWARDER_CTRU) $(SYSTEM_LDSCRIPT) $(TOPDIR)/core-first.ld $(TOPDIR)/core-first.specs $(TOPDIR)/.active-cfg $(FRAME_LAYOUT_INPUTS)

# After the app's link: its identity, then every loadable core, resident module, and menu overlay against it.
LOADABLE_LINK := $(TOPDIR)/../../tools/build/core-loadable.py
OVERLAY_LINK := $(TOPDIR)/../../tools/build/menu-overlay.py
OVERLAY_DEPS := $(OVERLAY_LINK) $(FORWARDER_OVERLAY_INPUTS) \
	$(wildcard $(TOPDIR)/../../modules/*/module.json $(TOPDIR)/../../modules/*/*.c $(TOPDIR)/../../modules/*/*.h $(TOPDIR)/../../modules/*/parts/*) \
	$(wildcard $(TOPDIR)/../../overlays/*/overlay.json $(TOPDIR)/../../overlays/*/*.c $(TOPDIR)/../../overlays/*/*.h $(TOPDIR)/../../overlays/*/*.inc) \
	$(wildcard $(TOPDIR)/../../app/services/bb_slot_store.c $(TOPDIR)/../../app/services/bb_folders_shared.h $(TOPDIR)/../../modules/resident/bb_folders*.inc) \
	$(TOPDIR)/../../app/services/covers_fetch.c $(wildcard $(TOPDIR)/../../app/services/covers_worker*.h $(TOPDIR)/../../app/services/covers_worker*.inc) \
	$(wildcard $(TOPDIR)/../../systems/gb/gb_boxart_aliases.inc $(TOPDIR)/../../systems/gba/gba_boxart_aliases.inc) \
	$(wildcard $(TOPDIR)/../../systems/gba/gba_saveid_folders.inc $(TOPDIR)/../../systems/gba/gba_saveid_record.h $(TOPDIR)/../../systems/gba/gba_left_behind.h) \
	$(HFILES)
ifneq ($(LOADABLE_SYSTEMS),)
$(OUTPUT).elf: $(LOADABLE_BLOBS) $(LOADABLE_LINK) $(TOPDIR)/../../tools/build/core_memory.py
endif
$(OUTPUT).elf: $(OVERLAY_DEPS)

-include $(TOPDIR)/generated/image_sources.mk
IDENTITY_CHECK := $(TOPDIR)/../../tools/layout/check-home-image-identity.py
APP_DIGEST := $(TOPDIR)/generated/app-elf-digest.json
HOME_IMAGE_BIN := $(TOPDIR)/../../assets/romfs/modules/home.bbh
HOME_IMAGE_DEPS := $(OVERLAY_LINK) \
	$(TOPDIR)/generated/home_defines.json \
	$(TOPDIR)/generated/room_shbin.h \
	$(TOPDIR)/generated/hand_shbin.h \
	$(HOME_IMAGE_MANIFEST_DEPS) \
	$(TOPDIR)/../../include/breadbox/home_image.h \
	$(TOPDIR)/../../include/breadbox/fixed_loader.h
INGAME_IMAGE_BIN := $(TOPDIR)/../../assets/romfs/modules/ingame.bbp
INGAME_IMAGE_DEPS := $(OVERLAY_LINK) \
	$(TOPDIR)/generated/home_defines.json \
	$(INGAME_IMAGE_MANIFEST_DEPS) \
	$(TOPDIR)/../../include/breadbox/home_image.h \
	$(TOPDIR)/../../include/breadbox/ingame_image.h \
	$(TOPDIR)/../../include/breadbox/fixed_loader.h

define CHECK_IMAGE_APP_DIGEST
	$(SILENTCMD)if [ "$(IMAGE_ONLY)" = "1" ]; then \
		test -f $(APP_DIGEST) || { echo "FAIL image-only: missing $(APP_DIGEST); run 'make' once first" >&2; exit 1; }; \
		python3 $(IDENTITY_CHECK) --check-digest $(APP_DIGEST) $(OUTPUT).elf --systems "$(SYSTEMS)"; \
	elif [ -f .app-relinked ] && [ ! .app-relinked -ot $(OUTPUT).elf ]; then \
		rm -f .app-relinked; \
	elif [ -f $(APP_DIGEST) ]; then \
		python3 $(IDENTITY_CHECK) --check-digest $(APP_DIGEST) $(OUTPUT).elf --systems "$(SYSTEMS)"; \
	fi
endef

$(TOPDIR)/generated/room_shbin.h: room_shbin.h
	$(SILENTCMD)mkdir -p $(dir $@) && (cmp -s $< $@ || cp $< $@)

$(TOPDIR)/generated/hand_shbin.h: hand_shbin.h
	$(SILENTCMD)mkdir -p $(dir $@) && (cmp -s $< $@ || cp $< $@)

$(HOME_IMAGE_BIN): $(OUTPUT).elf $(HOME_IMAGE_DEPS)
	$(SILENTCMD)python3 $(OVERLAY_LINK) build $(OUTPUT).elf home
	$(CHECK_IMAGE_APP_DIGEST)
-include $(TOPDIR)/../modules/home/home.d

$(INGAME_IMAGE_BIN): $(OUTPUT).elf $(INGAME_IMAGE_DEPS)
	$(SILENTCMD)python3 $(OVERLAY_LINK) build $(OUTPUT).elf ingame
	$(CHECK_IMAGE_APP_DIGEST)
-include $(TOPDIR)/../modules/ingame/ingame.d

.overlay-verified: $(OUTPUT).elf $(HOME_IMAGE_BIN) $(INGAME_IMAGE_BIN) $(wildcard $(TOPDIR)/$(ROMFS)/modules/*.bbm $(TOPDIR)/$(ROMFS)/overlays/*.bbo)
	$(SILENTCMD)python3 $(OVERLAY_LINK) verify $(OUTPUT).elf && touch $@
$(OUTPUT).3dsx: $(HOME_IMAGE_BIN) $(INGAME_IMAGE_BIN) $(BUILD_REV_FILE) .overlay-verified

ifneq ($(LOADABLE_SYSTEMS),)
# The 3DSX carries the RomFS: its core images must be the ones linked against this ELF (identity, CRC).
.loadable-verified: $(OUTPUT).elf $(wildcard $(TOPDIR)/$(ROMFS)/cores/*.bin)
	$(SILENTCMD)python3 $(LOADABLE_LINK) verify $(OUTPUT).elf $(SYSTEMS) && touch $@
$(OUTPUT).3dsx: .loadable-verified
endif

# Loadable cores use the same pinned app layout and receive their own image after this link.
ifeq ($(sort $(LINKED_SYSTEMS)),gba ps1)
LAYOUT_LINK := $(TOPDIR)/../../tools/build/menu-layout.py
$(OUTPUT).elf: $(LAYOUT_LINK) $(TOPDIR)/breadbox.specs $(TOPDIR)/../../systems/gba/core-text.ld
ifeq ($(IMAGE_ONLY),1)
	@echo "FAIL image-only: $(notdir $@) needs relink (changed prerequisites: $?) — app code or exports changed; run full 'make' and layout checks" >&2
	@exit 1
else
	$(SILENTMSG) linking $(notdir $@)
	$(ADD_COMPILE_COMMAND) end
	$(SILENTCMD)python3 $(LAYOUT_LINK) $(SYSTEM_LDSCRIPT) $(OFILES_SOURCES) $(filter box_light.shbin.o,$(OFILES_BIN)) $(CORELIB) $(FORWARDER_CTRU) $(CORE_BLOBS) -- $(LD) $(LDFLAGS) $(OFILES) $(LIBPATHS) $(LIBS) -o $@
	$(SILENTCMD)$(NM) -CSn $@ > $(notdir $*.lst)
	$(SILENTCMD){ python3 $(LOADABLE_LINK) stamp $@ && $(foreach s,$(LOADABLE_SYSTEMS),python3 $(LOADABLE_LINK) link $(s) $@ $(LOADABLE_SYSTEMS) &&) python3 $(OVERLAY_LINK) clean && python3 $(OVERLAY_LINK) build $@ && (test ! -f $(APP_DIGEST) || python3 $(IDENTITY_CHECK) --report-relink $(APP_DIGEST) $@ --systems "$(SYSTEMS)") && python3 $(IDENTITY_CHECK) --write-digest $@ $(APP_DIGEST) --systems "$(SYSTEMS)" && touch .app-relinked; } \
		|| { rm -f $@; exit 1; }   # no ELF without its identity, core images and menu overlays: the next make relinks all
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
	@printf '%s\n' '$(EXTRA_DEFS) $(gba_speed_flags) BB_NEW_GAME_FOLDERS=$(BB_NEW_GAME_FOLDERS) BB_DEV_REMOTE=$(BB_DEV_REMOTE)' | cmp -s - $@ || printf '%s\n' '$(EXTRA_DEFS) $(gba_speed_flags) BB_NEW_GAME_FOLDERS=$(BB_NEW_GAME_FOLDERS) BB_DEV_REMOTE=$(BB_DEV_REMOTE)' > $@
$(OFILES_SOURCES): .extra-defs

# Variants of the Game Boy family (on by default, apps/breadbox.mk): BB_GB_NEW_ONLY=1 makes it a New 3DS system,
# BB_GB_BETA=1 puts "(beta)" in its name. Never set in a default build.
GB_VARIANT := $(if $(filter 1,$(BB_EXPERIMENTAL_GB)),gb )$(if $(filter 1,$(BB_GB_NEW_ONLY)),new-only )$(if $(filter 1,$(BB_GB_BETA)),beta )$(if $(filter 1,$(BB_GB_LAYER3D)),layer3d) $(LOADABLE_SYSTEMS) $(if $(filter 1,$(BB_EXPERIMENTAL_SNES)),$(if $(filter 1,$(BB_SNES_EMULATOR_TEST)),snes-emu)) $(if $(filter 1,$(BB_EXPERIMENTAL_NDS)),$(if $(filter 1,$(BB_NDS_EMULATOR_TEST)),nds-emu))
.PHONY: gb-variant-force
gb-variant-force:
.gb-variant: gb-variant-force
	@printf '%s\n' '$(GB_VARIANT)' | cmp -s - $@ || printf '%s\n' '$(GB_VARIANT)' > $@
# Cheat validation changes a header shared by more than one system.
$(OFILES_SOURCES): .gb-variant
ifneq ($(strip $(LOADABLE_SYSTEMS)),)
# Rewind, fast forward, session memory recovery and gap placement for the shared runner.
# Debug option: poison released Home image pages with ARM udf #0 before MEMOP_FREE.
ifeq ($(BB_HOME_IMAGE_POISON),1)
bb_fixed_loader.o bb_home_image.o: CFLAGS += -DBB_HOME_IMAGE_POISON=1
endif
.PHONY: home-poison-force
.home-poison: home-poison-force
	@printf '%s\n' '$(filter 1,$(BB_HOME_IMAGE_POISON))' | cmp -s - $@ || printf '%s\n' '$(filter 1,$(BB_HOME_IMAGE_POISON))' > $@
bb_fixed_loader.o bb_home_image.o: .home-poison
bb_home_image.o: $(TOPDIR)/generated/bb_home_defines.h

$(LOADABLE_SYSTEMS:%=sys_%.o) retro_ctr.o retro_rewind.o retro_rewind_host.o retro_speed.o bb_controls.o bb_feature_ui.o settings_home_stub.o pause_ingame_stub.o ps1_ingame_stub.o config.o: CFLAGS += -DBB_RETRO_SPEED
retro_ctr.o retro_rewind_host.o retro_speed.o: CFLAGS += -DBB_CORE_MEMORY_RULES
retro_host.o bb_session.o bb_profile.o: CFLAGS += -DBB_RUNNER_GAPS
endif
ifneq ($(word 2,$(LOADABLE_SYSTEMS)),)
$(LOADABLE_SYSTEMS:%=sys_%.o) $(LOADABLE_SYSTEMS:%=%_blob.o): CFLAGS += -DBB_MULTIPLE_LOADABLE_CORES
endif
BUFFERED_SYSTEMS := $(foreach s,$(CORE_SYSTEMS),$(if $(filter 1,$($(s)_CORE_BUFFERED_CONTENT)),$(s)))
ifneq ($(strip $(BUFFERED_SYSTEMS)),)
retro_ctr.o $(BUFFERED_SYSTEMS:%=sys_%.o): CFLAGS += -DBB_RETRO_CONTENT_BUFFER
endif
# Only video.o draws the PS1 scanout. Keep menu and other image calls direct.
video.o: CFLAGS += -DC2D_DrawImage=ps1_draw_scanout
ifeq ($(BB_EXPERIMENTAL_GB),1)
sys_nes.o: CFLAGS += -DBB_NES_GB_MEMORY_HOOKS
# Game Boy and Game Boy Color have separate thumbnail databases: the cover code may name several per system.
covers_worker_bridge.o covers_match.o covers_record.o: CFLAGS += -DBB_COVER_MULTIDB
# A postcard picture that cannot be taken is reported and the older picture file stays (bb_save.c).
bb_save.o bb_pause.o retro_ctr.o: CFLAGS += -DBB_PICTURE_LOSS_KEEP
# A refused Game Boy file says why (main.c asks the adapter).
main.o: CFLAGS += -DBB_REFUSAL_REASONS
# A remote load whose run failed before the game started is answered with the reason (the remote stays open); Game Boy
# builds first (refusal paths are tested there); the shipping build gets it with a layout-checked change.
main.o devcontrol.o devremote_stub.o bb_launch_budget.o: CFLAGS += -DBB_REMOTE_RUN_FAILED_REPLY
# The remote status reports what the last launch had once the menus let go (largest linear and heap blocks), so a remote
# pre-check of a large cartridge sees what a launch really gets, not the library's numbers.
devcontrol.o bb_memprobe.o: CFLAGS += -DBB_REMOTE_LAUNCH_MEMORY
ifeq ($(BB_GB_LAYER3D),1)
retro_ctr.o: CFLAGS += -DBB_RETRO_LAYERED_PICTURE
sys_gb.o: CFLAGS += -DBB_GB_LAYER3D
endif
endif
ifeq ($(BB_EXPERIMENTAL_SNES),1)
# Keep the launch signature and source identical when routing SNES to its bounded list.
retro_ctr.o: CFLAGS += -DBB_RETRO_EXPLICIT_CHEATS -Dbb_cheats_open_with=bb_cheats_open_for_retro -Dbb_cheats_open_game=bb_cheats_open_game_for_retro
bb_cheats.o: CFLAGS += -DBB_CHEAT_FILE_VIEW
retro_host.o: CFLAGS += -DBB_SNES_STATE_LOAD
$(LOADABLE_SYSTEMS:%=%_blob.o): CFLAGS += -DBB_SHARED_CORE_BLOB_READ
core_blob_reader.o snes_blob.o sys_snes.o snes_cheat_menu.o snes_cheat_pause.o: CFLAGS += -Os
ifeq ($(BB_SNES_EMULATOR_TEST),1)
snes_blob.o sys_snes.o: CFLAGS += -DBB_SNES_EMULATOR_TEST
endif
endif
ifeq ($(BB_EXPERIMENTAL_NDS)$(BB_NDS_EMULATOR_TEST),11)
# A test package for the headless emulator (no system access there): the image loads without the arena's execute rights.
nds_blob.o sys_nds.o: CFLAGS += -DBB_NDS_EMULATOR_TEST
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
	$(if $(filter box_light.shbin,$(notdir $<)),$(OBJCOPY) --rename-section .rodata.box_light_shbin=.bb_menu.text.box_light box_light.shbin.o)

# A dependency file names a shader header by absolute path: the same file as $(HFILES)' relative name, made once.
$(DEPSDIR)/%_shbin.h : %_shbin.h ;

# Kept from the presets round: the frontend's code layout (not the core's)
# with it is the one measured on the Old 3DS (docs/building.md).
presets.o: CFLAGS += -Os
# Game data updates run once a day in the library.
datapack.o datapack_files.o datapack_manifest.o: CFLAGS += -Oz
# what the core's states leave out: runs at saves and loads only, kept small
state_ext.o state_ext_gpu.o rewind_vram.o movie.o vram_rows.o: CFLAGS += -Os
# Size-optimize the cold menu paths: import, files, covers and spine logos, cheats, settings, history, save states.
COMPACT_OFILES := bb_cheatdb.o bb_cheats.o boxart.o browser.o doodle.o gba_save_scan.o ui_questions.o bb_feature_ui.o bb_profile.o breadbox_import.o cheat_undo.o cheats.o \
	config.o covers.o covers_disk.o covers_worker_bridge.o covers_jobs.o covers_fill.o covers_match.o covers_png.o covers_spine.o devupdate.o \
	gba_cheat_code.o gba_cheats.o gba_library.o gba_saveid.o gba_settings.o gba_state_bios.o history.o playlog.o \
	postcard_files.o ps1_library_import.o ps1_settings_ui.o safefile.o savestates.o settings_home_stub.o pause_ingame_stub.o ps1_ingame_stub.o onboarding_home_stub.o bb_home_image.o shelf_frame.o shelf_scene_title.o spine_caps.o spine_finish.o spine_kept.o spine_logo.o spine_paper.o spine_recipe.o spine_recipe_load.o \
	statefile.o update_model.o
# Services that never run inside a game's frame: the 0.9.4 GBA progress import, the library index and the
# PlayStation game list, Share and Credits, the menu's save decisions. Not postcards.o (it draws the Room's Continue
# postcard and the postcard board every frame and swizzles their pictures pixel by pixel), and not the
# updater (update.o): built for size, the first game start waited for its network to stop (2026-11-30).
COMPACT_OFILES += bb_index.o bb_names.o bb_platform_saves.o breadbox_credits.o covers_record.o gba_legacy.o library.o share.o
# Saves and postcards: the two functions a game calls every frame keep -O2 by attribute (app/ui/bb_save.c).
COMPACT_OFILES += bb_save.o battery_seal.o box_fallback.o covers_generated_front.o
# Shelf postcard handoff, background reader, and cold cover/shortcut discovery.
COMPACT_OFILES += bb_card_postcards.o postcard_fill.o covers_fetch.o bb_forwarder_arg.o cover_wait.o home_helpers.o
COMPACT_OFILES += nes_blob.o nes_progress.o nes_cart.o bb_paths.o bb_first_folder.o
COMPACT_OFILES += bb_bios.o gba_bios_choice.o ps1_bios.o ps1_bios_files.o gba_bios_files.o
# Keep the shelf and its separate NES carton bake inside the combined-system text budget
# (unconditional so BB_EXPERIMENTAL_NES=0 keeps the same merged string pool as shipping).
COMPACT_OFILES += shelf_scene.o shelf_scene_spines.o
# Continue prompts, drawing-store bindings, release notes and menu text and input.
COMPACT_OFILES += question_press.o doodle_model.o bb_text.o app_version.o first_run.o whatsnew_ui.o whatsnew_seen.o
COMPACT_OFILES += ui_prose.o look_theme.o library_touch.o library_letters.o
COMPACT_OFILES += home_empty.o home_model.o home_presentation.o pause_panel.o place_cards.o ui_mark.o room_home_stub.o room_tv_bake.o room_walls_scan.o shelf_home_stub.o shelf_grain_worker.o
COMPACT_OFILES += bb_setup.o bb_setup_view.o home_setup.o covers_activity.o covers_collection.o setup_save_move.o launch_wait_ui.o
COMPACT_OFILES += bb_storage.o home_continue_worker.o bb_continue_read.o gba_folder_proof.o
COMPACT_OFILES += bb_forwarder.o bb_forwarder_platform.o bb_forwarder_media_3ds.o forwarder_bridge.o \
	gba_forwarder.o gba_forwarder_audio.o ps1_forwarder_ports.o ps1_forwarder_audio.o \
	gb_forwarder_audio.o nes_forwarder_audio.o snes_forwarder_audio.o retro_turbo.o
# Keep qrcode.o at -O2. Its tables precede the pinned input literal and its helpers precede video.
# Cold launch, slot and history routines. Room drawing, battery_pin and play_panel stay at -O2.
# BB_FRAME_SPEED keeps bb_session_tick, bb_save_slots_row, bb_save_slots_epoch,
# bb_later_{idle,state,epoch,done,continue_idle,settings_idle,try_task}, writer
# status checks, history_stream, raw_file_crc and the battery erase scan at -O2.
COMPACT_OFILES += bb_progress_owner.o bb_gen_io.o bb_move_tx.o bb_slot_look.o bb_session.o bb_later.o older_points.o
# Cold menu UI, pause, page turn, cards and system bindings (zero pinned symbols): reclaim .bb_menu.text room.
COMPACT_OFILES += shelf.o shelf_colors.o bb_pause.o page_turn.o notice_bar.o ui_card.o shelf_card.o \
	retro_bindings_nes.o retro_bindings_gb.o gba_settings_model.o controls_diagram_port.o
# Both layouts need compact launch and menu code alongside the Continue service.
COMPACT_OFILES += main.o library_model.o
# Both layouts link Continue and Backups. Keep their fixture links within the text budget.
# These paths run
# during import, first-run setup, look changes, shortcut startup or PS1 library scans.
COMPACT_OFILES += breadbox_import_ui.o welcome.o forwarder_wait.o menu_look.o ps1_disc_groups.o
# Cold launch, slot file I/O, cartridge identification, cover jobs and folder discovery.
COMPACT_OFILES += bb_launch_budget.o bb_memory_mode.o bb_slot_overlay.o breadbox_formats.o breadbox_handoff.o \
	breadbox_picture.o covers_wait.o gb_boxart.o gba_cart.o ps1_folder_calls.o ps1_slot_ports.o \
	bb_after_game.o cover_wait.o doodle_model.o home_helpers.o postcard_fill.o room_board.o
ifeq ($(BB_NEW_GAME_FOLDERS),1)
# Its Game Boy and NES adapters carry the folder routes; nothing in them runs per frame but a one-call hook.
COMPACT_OFILES += sys_gb.o sys_nes.o
# Its PlayStation progress paths: cold (cards.o and bb_controls.o run per frame, gamecfg.o is pinned: none of them).
COMPACT_OFILES += ps1_progress_paths.o
# Keep the developer remote small alongside the folder and slot services.
# Release builds omit these objects. UI fixtures already select them below.
ifeq ($(filter -DBB_UI_FIXTURES -DBB_UI_FIXTURES=1,$(EXTRA_DEFS)),)
COMPACT_OFILES += devcontrol.o devnet.o
endif
endif
# Run once per launch, quit or setting: the exit Continue writer, the DSP firmware dump, GBA cover names, the GBA
# launch sequence and its Preparing figure, the GBA cartridge scan. Not gba_settings_ui.o: built for size, its strings
# change how the merged string pool shares tails, so the Game Boy-off build no longer keeps the shipping pool.
COMPACT_OFILES += bb_final.o dspdump.o gba_boxart.o gba_cart_launch.o gba_launch_progress.o sys_gba_scan.o
# Network and cover workers; game identity, loader and settings I/O; explicit debug commands.
# The QR encoder is cold, but its helpers sit before video frame pins.
COMPACT_OFILES += dev_png.o bb_disc.o bb_dns.o bb_launch_wait.o bb_menu_release.o bb_settings_exit.o benchstate.o \
	config_recovery.o config_scope.o config_customize.o covers_pack.o devswitch.o folder_peek.o gb_blob.o gb_cart.o \
	saveid.o sd_bench.o update_phase.o whatsnew_asset.o \
	bb_fixed_loader.o bb_menu_overlay.o menu_overlay_image.o menu_overlay_run.o \
	theme_pack.o theme_assets.o r15_chrome.o r15_screens.o bb_slot_ui.o

# Fixture builds add remote control, input injection and UI tracing to the same
# fixed executable segment. Keep those additional objects small too, and the list look,
# whose cold drawing code moves to the gaps in fixture builds (its trace calls outgrow the cold window).
ifneq ($(filter -DBB_UI_FIXTURES -DBB_UI_FIXTURES=1,$(EXTRA_DEFS)),)
COMPACT_OFILES += devcontrol.o devnet.o fixture_lifecycle.o input_fixture.o ui_fixture.o ui_trace.o ui_trace_views.o \
	list_look.o ui_fixture_question.o home.o
endif
$(COMPACT_OFILES): CFLAGS += -Oz
$(COMPACT_OFILES): $(TOPDIR)/Makefile
-include $(TOPDIR)/generated/resident_parts.mk
.PHONY: resident-trampolines-force
resident-trampolines-force:
.resident-trampolines: resident-trampolines-force
	@printf '%s\n' '$(RESIDENT_TRAMPOLINE_OFILES)' | cmp -s - $@ || printf '%s\n' '$(RESIDENT_TRAMPOLINE_OFILES)' > $@
$(OFILES_SOURCES): .resident-trampolines
$(RESIDENT_TRAMPOLINE_OFILES): CFLAGS += -DBB_USE_RESIDENT_MODULE=1
FOLDER_MODULE_OFILES := bb_slot_store.o bb_slot_record.o bb_slot_launch.o bb_gen.o bb_move.o bb_move_seed.o bb_move_tx.o bb_progress_owner.o bb_gen_file.o bb_gen_io.o bb_families.o gba_folder_proof.o gba_save_scan.o gba_saveid.o bb_postcard_scan.o postcard_files.o nes_progress.o gb_cart.o progress_cards.o setup_save_move.o ps1_move.o ps1_move_inv.o ps1_progress_paths.o ps1_launch_route.o
vpath folders_bridge.c $(TOPDIR)/../../modules/resident
vpath bb_home_exports_keep.c $(TOPDIR)/generated
folders_bridge.o: CFLAGS += -I$(TOPDIR)/../../systems/gba -I$(TOPDIR)/../../systems/common -I$(TOPDIR)/../../app/services -I$(TOPDIR)/../../systems/ps1 $(SHELL_INCLUDE)
ifeq ($(BB_EXPERIMENTAL_NES),1)
folders_bridge.o: CFLAGS += -DBB_FOLDERS_NES=1 -I$(TOPDIR)/../../systems/nes
endif
ifeq ($(BB_EXPERIMENTAL_GB),1)
folders_bridge.o: CFLAGS += -DBB_FOLDERS_GB=1 -I$(TOPDIR)/../../systems/gb
endif
$(FOLDER_MODULE_OFILES): CFLAGS += -DBB_USE_FOLDERS_MODULE=1
$(FOLDER_MODULE_OFILES): $(TOPDIR)/Makefile
# the core's state layout (statefile.c reads core headers)
statefile.o state_ext.o state_ext_gpu.o ps1_timing.o ps1_bios.o: CFLAGS += -I$(COREDIR)/include
$(SHELL_OFILES): CFLAGS += $(SHELL_INCLUDE)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------

# Diagnostic only; ordinary and release builds contain no trace or new wrappers.
ifeq ($(HT_TRACE),1)
CFLAGS += -DHT_TRACE -include $(TOPDIR)/../../app/ui/ht_calls.h
endif
