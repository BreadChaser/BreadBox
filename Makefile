# Stable compiler timestamps even without env.sh or Git (source archives).
# Release builders may override this with their frozen source epoch.
SOURCE_DATE_EPOCH ?= $(or $(shell git log -1 --format=%ct 2>/dev/null),0)
export SOURCE_DATE_EPOCH

# BreadBox is the only product (PSX3D was frozen at v0.5.2, docs/building.md).
# apps/breadbox.mk holds its metadata and compile-time identity.
ifneq ($(filter-out breadbox,$(APP)),)
$(error APP=$(APP) no longer exists: PSX3D is retired, plain make builds BreadBox)
endif
include apps/breadbox.mk
.DEFAULT_GOAL := all

# Builds the PCSX-ReARMed core as a static library, then the BreadBox app.
.PHONY: all core app image-only cia cxi clean sdk-check host-tests title-version-check print-title-version source-epoch-check

all: app

# The private citro3d code (platform/3ds/renderqueue.c, gpu_cache.c) needs the pinned SDK:
# stop before compiling anything when libcitro3d, its headers or libctru differ from
# tools/build/toolchain.lock. SDK_CHECK=0 skips it (deliberate SDK upgrades only).
SDK_CHECK ?= 1
sdk-check:
	@python3 tools/build/toolchain.py check --abi
ifeq ($(SDK_CHECK),1)
core: sdk-check
endif

# Every host check that needs no ROM, BIOS or console (what CI runs).
host-tests:
	bash tools/build/host-tests.sh

# The hardware-validated renderer layout. Other layouts belong in host research tools.
ifneq ($(filter-out split,$(PICA_LAYOUT)),)
$(error Only the validated split renderer layout is supported)
endif
export PICA_LAYOUT_CFLAGS := -DPICA_LAYOUT_SPLIT

# Private disc profiling; absent from ordinary builds.
ifeq ($(BB_DISC_TIMING),1)
export EXTRA_DEFS += -DBB_DISC_TIMING
export CFLAGS_LAST += -DBB_DISC_TIMING
endif

EXTERN_SYMS := psx3d_depth_get psx3d_depth_frame psx3d_overlay_get psx3d_ov_seq psx3d_set_strength \
	psx3d_right_get psx3d_stats psx3d_set_half3d psx3d_prof_t psx3d_prof_c psx3d_prof_on new_dynarec_print_stats \
	psx3d_irq_t psx3d_irq_c CdromId
EXTERN_SYMS += CdromExeHash psx3d_widescreen_hook psx3d_widescreen_state_hook psx3d_patch_clear
EXTERN_SYMS += ISOopen ISOclose ISOgetTN ISOgetTD ISOreadTrack cdrIsoMultidiskCount cdrIsoMultidiskSelect
EXTERN_SYMS += Mcd1Data Mcd2Data psx3d_clip_prepare padAnalogMode padToggleAnalog
EXTERN_SYMS += SaveFuncs LoadMcd Config psxMemReset
# state_ext.c reads and puts back what the core's save state leaves out (existing data, nothing moves)
EXTERN_SYMS += psxRegs rcnts McdFlag McdDisable
EXTERN_SYMS += cdra_read_thread pcsxr_native_thread
ifeq ($(BB_DISC_TIMING),1)
EXTERN_SYMS += cdt_enabled cdt_reader cdt_reads
endif
# Already used by the PS1 core: expose their existing sections for the library
# probe (rfopen/rfclose: the core reads CHDs through libretro file streams, see
# app/ui/bb_disc.c). Keep bindings identical across APP switches without moving core code.
EXTERN_SYMS += chd_open_file chd_close chd_read chd_get_header rfopen rfclose
# core-internal calls that go to PSX3D (the core's code stays as it is)
WRAP_SYMS := LoadMcd Apply_Hacks_Cdrom psxMemReset
EXTERN_SYMS += Apply_Hacks_Cdrom __real_Apply_Hacks_Cdrom
EXTERN_SYMS += psx3d_idle_skip psx3d_idle_pointer psx3d_idle_delay
EXTERN_SYMS += psx3d_spu_worker_ticks psx3d_spu_worker_items psx3d_skip pica_display_changed
# Real 3D (systems/ps1/gpustereo.c): the frontend takes over two core hooks
# (--wrap inside the core's partial link; -u __real_ keeps the originals in place)
# and reads the GTE depth table and gpulib's drawing registers.
STEREO_WRAP_SYMS := psx3d_depth_cmd psx3d_stereo_set
WRAP_SYMS += $(STEREO_WRAP_SYMS)
EXTERN_SYMS += $(STEREO_WRAP_SYMS) $(addprefix __real_,$(STEREO_WRAP_SYMS)) psx3d_stereo_enabled psx3d_ztable psx3d_zframe gpu
# Uploads that change nothing stop at software VRAM (systems/ps1/uploadskip.c)
UPLOAD_WRAP_SYMS := pica_settle_rect renderer_update_caches
WRAP_SYMS += $(UPLOAD_WRAP_SYMS)
EXTERN_SYMS += $(UPLOAD_WRAP_SYMS) pica_drawn_blocks pica_drawn_tiles pica_rtt_detected
# Movies: no work for the render target, no picture shown twice (systems/ps1/movie.c)
MOVIE_WRAP_SYMS := renderer_do_cmd_list renderer_notify_screen_change pica_vram_copy pica_readback_rect pica_prepare_cpu_scanout vout_set_config vout_finish
WRAP_SYMS += $(MOVIE_WRAP_SYMS)
EXTERN_SYMS += $(MOVIE_WRAP_SYMS) pl_rearmed_cbs
# Transfers to VRAM copy their rows in blocks (systems/ps1/vram_rows.c)
WRAP_SYMS += GPUwriteDataMem
EXTERN_SYMS += GPUwriteDataMem psx3d_vram2
# Rewind captures GPU VRAM through the renderer's existing ordered queue.
WRAP_SYMS += pica_readback_all
EXTERN_SYMS += pica_readback_all pica_readback_all_sync pica_vram_target pica_pending_uploads renderer_flush_queues
EXTERN_SYMS += pica_init pica_exit pica_game_begin pica_game_end pica_flush_vertices pica_frame_started pica_frame_ended \
	pica_texmask pica_texmemo psx3d_skipgate pica_thread_call pica_thread_sync pica_state_lost pica_prepare_present pica_picture pica_stats pica_probe pica_debug pica_vertices pica_submit pica_prims pica_pmu pica_open_frame pica_async pica_double_buffer pica_wait_frame pica_frame_pending pica_dump_vram

source-epoch-check:
	+python3 tools/build/source-epoch.py

# Optional ccache single-token compiler wrapper for core compilation (active only when CCACHE_DIR is set and BB_CCACHE != 0).
ifneq ($(filter 0,$(BB_CCACHE)),0)
ifneq ($(strip $(CCACHE_DIR)),)
CORE_CC_ARGS := CC="$(CURDIR)/tools/build/ccache-arm-gcc" CXX="$(CURDIR)/tools/build/ccache-arm-g++"
endif
endif

# The core archive is rebuilt only when an object changes. A changed symbol list must
# rebuild it too, or an old archive keeps the old bindings (silently, for a wrap).
CORE_SYMS_STAMP := core/.breadbox-core-syms
core: source-epoch-check
	@printf '%s\n' "$(EXTERN_SYMS) | $(WRAP_SYMS)" | cmp -s - $(CORE_SYMS_STAMP) || { \
		rm -f core/pcsx_rearmed_libretro_ctr.a core/pcsx_rearmed_libretro_ctr.o core/pcsx_rearmed_libretro_ctr1.o; \
		rm -f core/libpcsxcore/cdriso.o core/libpcsxcore/cdrom-async.o \
			build/3ds/$(APP_BUILD)/emu.o build/3ds/$(APP_BUILD)/disc_timing.o build/3ds/$(APP_BUILD)/devnet.o \
			build/3ds/$(APP_BUILD)-*/emu.o build/3ds/$(APP_BUILD)-*/disc_timing.o build/3ds/$(APP_BUILD)-*/devnet.o; \
		printf '%s\n' "$(EXTERN_SYMS) | $(WRAP_SYMS)" > $(CORE_SYMS_STAMP); }
	$(MAKE) -C core -f Makefile.libretro platform=ctr CTR_GPU=pica EXTRA_EXTERN_SYMS="$(EXTERN_SYMS)" EXTRA_WRAP_SYMS="$(WRAP_SYMS)" $(CORE_CC_ARGS)

# Presets and defaults.ini (docs/settings.md section 6): a changed default stops
# the build until every tested preset pins it or is retested.
# Systems with their own core (systems/<id>/core.mk) build it into a namespaced
# blob that borrows the PS1 dynarec's idle executable arena; the PS1 archive
# copy then exposes that arena and the linker profile gets each system's overlay.
CORE_SYSTEMS := $(patsubst systems/%/core.mk,%,$(wildcard $(SYSTEMS:%=systems/%/core.mk)))
ifneq ($(CORE_SYSTEMS),)
.PHONY: system-cores
system-cores: core
	+python3 tools/build/core-blob.py $(CORE_SYSTEMS)
	python3 tools/build/ps1-arena.py
	python3 tools/build/system-linker.py $(if $(BB_LAYOUT_CANDIDATE),--link-layout "$(BB_LAYOUT_CANDIDATE)") $(SYSTEMS)
app: system-cores
endif

app: changelog-header title-version-check core
	@python3 tools/presets/check.py
	@python3 tools/build/core-loadable.py clean $(SYSTEMS)
	@# Retire the shared RomFS artifact from older forwarder builds.
	@rm -f assets/romfs/forwarder/template.cia
	@if test -d assets/romfs/forwarder; then rmdir --ignore-fail-on-non-empty assets/romfs/forwarder; fi
	$(MAKE) -C build/3ds $(if $(filter release,$(MAKECMDGOALS)),RELEASE=1)

image-only:
	$(MAKE) -C build/3ds image-only

.PHONY: changelog-header
changelog-header:
	python3 tools/build/changelog.py CHANGELOG.md $(APP_VERSION_HEADER) build/3ds/generated/whatsnew_text.h \
		--asset assets/romfs/gfx/whatsnew.txt

# Installable CIA. Needs makerom (Project_CTR) and bannertool on PATH,
# or MAKEROM=/path/to/makerom BANNERTOOL=/path/to/bannertool.
MAKEROM    ?= makerom
BANNERTOOL ?= bannertool
# Title numbers follow tools/build/title-version.py. Only `make release` packages the release number of
# BB_VERSION, computed inside its own recipe: no variable, goal or environment reaches it. Every other CIA
# (cia, cxi, cia-development, breadbox) needs VERSION=N, a test number: any number above the last published
# release that is not a release number (title-version.py check-test, next-test). Test numbers are for test
# consoles only: a console on one is not offered the releases below it. The number is verified against the
# packed TMD (stock makerom corrupts values such as 5136).
ifneq ($(filter command line environment,$(origin TITLE_VERSION)),)
$(error TITLE_VERSION is derived: give a test number with VERSION=N, or use make release)
endif
ifneq ($(filter release,$(MAKECMDGOALS)),)
ifneq ($(VERSION),)
$(error make release takes no VERSION: it packages the release number of BB_VERSION)
endif
ifneq ($(filter-out release,$(MAKECMDGOALS)),)
$(error make release runs alone)
endif
endif
ifneq ($(filter cia cxi cia-development breadbox,$(MAKECMDGOALS)),)
ifeq ($(VERSION),)
$(error A test CIA needs VERSION=N, a test number (tools/build/title-version.py next-test); a release CIA comes from make release)
endif
ifneq ($(shell python3 tools/build/title-version.py check-test '$(VERSION)' >/dev/null 2>&1 && echo ok),ok)
$(error VERSION=$(VERSION) is not a test number (tools/build/title-version.py check-test))
endif
endif
override TITLE_VERSION := $(VERSION)

# The title number a test CIA would carry (tests/title_version/check.py).
print-title-version:
	@echo $(TITLE_VERSION)

title-version-check:
	@python3 tools/build/title-version.py header --check
	@python3 tools/build/title-version.py check $(APP_VERSION_HEADER) '$(VERSION)'

# Application memory an Old 3DS is asked for (exheader SystemMode; a New 3DS reads SystemModeExt instead and is not
# affected). 80MB is the extended mode (default for 0.9.6): the console restarts into it when the app starts and
# again when it quits. 64MB is the normal fallback mode. The executable is the same for both: it reads the memory
# it was given at run time. Usage: make cia OLD_MEMORY_MODE=64MB ...
OLD_MEMORY_MODE ?= 80MB
ifneq ($(OLD_MEMORY_MODE),64MB)
ifneq ($(OLD_MEMORY_MODE),80MB)
$(error OLD_MEMORY_MODE must be 64MB or 80MB)
endif
endif

# $(1): the title number; $(2): how it is checked (check-test, or check-release HEADER); $(3): the release
# ELF's own version check (the shown version must encode to $(1)), or `true` for a test build. The checks and
# makerom run as ONE shell command (`check && makerom`), so no goal, variable, environment or `make -i` can
# package an unchecked number. Nothing here can be overridden. The CXI is the executable container
# inside the CIA; the CIA carries a randomized ticket, so two CIAs of one build differ while two CXIs of one
# commit are byte-identical (docs/building.md).
override define package_cia
	$(BANNERTOOL) makebanner -i $(APP_META)/banner.png -a $(APP_META)/banner.wav -o build/3ds/$(APP_BUILD)/banner.bnr
	$(BANNERTOOL) makesmdh -s "$(APP_OUTPUT)" -l "$(APP_DESCRIPTION)" -p "BreadChaser" \
		-i $(APP_META)/icon.png -o build/3ds/$(APP_BUILD)/icon.icn
	python3 tools/art/smdh24.py build/3ds/$(APP_BUILD)/icon.icn $(APP_META)/icon24.png
	python3 tools/build/title-version.py $(2) "$(1)" && $(3) \
		&& python3 tools/build/core-loadable.py verify build/3ds/$(APP_OUTPUT).elf $(SYSTEMS) \
		&& python3 tools/build/menu-overlay.py verify build/3ds/$(APP_OUTPUT).elf \
		&& $${MAKE:-make} -s forwarder-template OLD_MEMORY_MODE=$(OLD_MEMORY_MODE) \
		&& python3 tools/build/forwarder-romfs.py $(APP_META)/app.rsf build/3ds/$(APP_BUILD) $(OLD_MEMORY_MODE) \
		&& $(MAKEROM) -f cia -o build/3ds/$(APP_OUTPUT).cia -elf build/3ds/$(APP_OUTPUT).elf -rsf build/3ds/$(APP_BUILD)/package.rsf -DBB_OLD_SYSTEM_MODE=$(OLD_MEMORY_MODE) \
		-icon build/3ds/$(APP_BUILD)/icon.icn -banner build/3ds/$(APP_BUILD)/banner.bnr -target t -ver $(1) \
		&& python3 tools/build/title-version.py verify-cia build/3ds/$(APP_OUTPUT).cia "$(1)" --title-id '$(APP_TITLE_ID)'
endef
override define package_cxi
	python3 tools/build/title-version.py $(2) "$(1)" && $(3) \
		&& python3 tools/build/core-loadable.py verify build/3ds/$(APP_OUTPUT).elf $(SYSTEMS) \
		&& python3 tools/build/menu-overlay.py verify build/3ds/$(APP_OUTPUT).elf \
		&& $${MAKE:-make} -s forwarder-template OLD_MEMORY_MODE=$(OLD_MEMORY_MODE) \
		&& python3 tools/build/forwarder-romfs.py $(APP_META)/app.rsf build/3ds/$(APP_BUILD) $(OLD_MEMORY_MODE) \
		&& $(MAKEROM) -f cxi -o build/3ds/$(APP_OUTPUT).cxi -elf build/3ds/$(APP_OUTPUT).elf -rsf build/3ds/$(APP_BUILD)/package.rsf -DBB_OLD_SYSTEM_MODE=$(OLD_MEMORY_MODE) \
		-icon build/3ds/$(APP_BUILD)/icon.icn -banner build/3ds/$(APP_BUILD)/banner.bnr -target t -ver $(1)
endef
override RELEASE_ELF_CHECK = python3 tools/build/update-release-check.py build/3ds/$(APP_OUTPUT).elf --title-version
override RELEASE_NUMBER = $$(python3 tools/build/title-version.py encode $(APP_VERSION_HEADER))

cia: app
	@python3 tools/build/title-version.py check-test "$(TITLE_VERSION)"
	@python3 tools/build/update-release-check.py build/3ds/$(APP_OUTPUT).elf --private $(if $(UPDATE_DEVELOPMENT_PACKAGE),--development-package)
	$(call package_cia,$(TITLE_VERSION),check-test,true)

cxi: cia
	@python3 tools/build/title-version.py check-test "$(TITLE_VERSION)"
	$(call package_cxi,$(TITLE_VERSION),check-test,true)

clean:
	$(MAKE) -C core -f Makefile.libretro platform=ctr CTR_GPU=pica EXTRA_EXTERN_SYMS="$(EXTERN_SYMS)" clean
	$(MAKE) -C build/3ds clean
	rm -f $(CORE_SYMS_STAMP)
	rm -rf build/systems build/modules build/overlays build/3ds/forwarder assets/romfs/modules assets/romfs/overlays
	rm -f build/3ds/core-first-breadbox.ld build/3ds/$(APP_OUTPUT).cia build/3ds/$(APP_OUTPUT).cxi build/3ds/$(APP_OUTPUT).map build/3ds/$(APP_OUTPUT).modules.json build/3ds/$(APP_OUTPUT).smdh assets/romfs/forwarder/template.cia assets/romfs/build-rev.txt

.PHONY: breadbox
breadbox: cia

# Explicit private emulator packaging. Never use this target for distribution.
.PHONY: cia-development release
release: export RELEASE := 1   # shipping build: the developer remote is compiled out
cia-development:
	$(MAKE) cia UPDATE_DEVELOPMENT_PACKAGE=1
# The release CIA and CXI: exactly the version's release number, computed in this recipe (CI builds it).
release: app
	@python3 tools/build/title-version.py check-release $(APP_VERSION_HEADER) "$(RELEASE_NUMBER)"
	@python3 tools/build/update-release-check.py build/3ds/$(APP_OUTPUT).elf --private
	$(call package_cia,$(RELEASE_NUMBER),check-release $(APP_VERSION_HEADER),$(RELEASE_ELF_CHECK) "$(RELEASE_NUMBER)")
	$(call package_cxi,$(RELEASE_NUMBER),check-release $(APP_VERSION_HEADER),$(RELEASE_ELF_CHECK) "$(RELEASE_NUMBER)")


# Standalone Home Menu chainloader and its installable template.
.PHONY: forwarder-stub forwarder-template
forwarder-stub: sdk-check
	$(MAKE) -C apps/forwarder stub
forwarder-template: sdk-check
	$(MAKE) -C apps/forwarder template OLD_MEMORY_MODE=$(OLD_MEMORY_MODE) MAKEROM="$(MAKEROM)" BANNERTOOL="$(BANNERTOOL)"
