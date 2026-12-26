/* Nintendo DS session on the 3DS: runs BreadBox's DS engine and presents both screens with
 * touch input, pause card, battery saves, dual-screen postcards, rewind, and ARDS cheats. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app_log.h"
#include "app_input.h"
#include "app_main.h"
#include "app_paths.h"
#include "audio.h"
#include "audio_boost.h"
#include "bb_cheats.h"
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "bb_save.h"
#include "bb_system.h"
#include "devtools.h"
#include "platform_video.h"
#include "retro_host.h"
#include "ui.h"
#include "statsview.h"
#include "ui_words.h"
#include "nds_blob.h"
#include "nds_cheats.h"
#include "nds_core.h"
#include "nds_gpu2d.h"
#include "nds_gpu3d_pica.h"
#include "nds_pending.h"
#include "nds_rewind.h"
#include "nds_run.h"
#include "nds_stub.h"
#include "safefile.h"
#include "cold_code.h"

/* This file goes to the layout's gaps (BB_MENU_OBJECT) and its zeroed state, where it is large, to the slot behind the
 * engine image (BB_SESSION_BSS): a Nintendo DS build keeps the shipping layout (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;


extern const bb_system_t bb_system_nds;

/* The rows of the settings table (sys_nds.c) this session reads. */
enum { NDS_ROW_SCREEN_SIZE, NDS_ROW_FILTER, NDS_ROW_SHOW_FPS, NDS_ROW_REWIND };

#define FRAMES_TO_LEAVE 30   /* the leave chord, held */
#define ROM_RAM_LIMIT (8u * 1024u * 1024u)
#define DS_REFRESH_HZ 59.8261
#define DS_AUDIO_HZ   32728.5

static bb_nds *active_nds;
static nds_g2d *active_g2d;
static nds_g3d_gpu *active_g3d;
static bb_nds_rewind *active_rw;
static bb_nds_pending_store active_pending BB_SESSION_BSS;
static bool active_pica;
static bool active_audio;
static int compact_fps;   /* Settings: Show FPS: the frame rate in the bottom screen's corner (statsview.h) */
static bb_cheats active_cheats_list BB_SESSION_BSS;
static bb_nds_cheat_engine active_cheat_eng BB_SESSION_BSS;

/* Remote bot input state (buttons + stylus injection via bb_nds_dev_ops). */
static uint32_t remote_keys;
static unsigned remote_key_frames;
static bool     remote_touch;
static unsigned remote_touch_x, remote_touch_y, remote_touch_frames;

static bool nds_dev_state(int slot, bool save)
{
	return active_nds && bb_save_state(slot, save);
}

static bool nds_dev_key(const char *name, unsigned frames)
{
	if (!active_nds || !name || !*name) return false;
	unsigned f = frames ? frames : 6u;
	if (!strcmp(name, "touch=off") || !strcmp(name, "touch=up")) {
		remote_touch = false;
		remote_touch_frames = 0u;
		return true;
	}
	unsigned tx = 0, ty = 0, tf = 0;
	int n = sscanf(name, "touch=%u,%u,%u", &tx, &ty, &tf);
	if (n == 2 || n == 3) {
		remote_touch = true;
		remote_touch_x = (tx < BB_NDS_SCREEN_W) ? tx : (BB_NDS_SCREEN_W - 1u);
		remote_touch_y = (ty < BB_NDS_SCREEN_H) ? ty : (BB_NDS_SCREEN_H - 1u);
		remote_touch_frames = (n == 3 && tf > 0u) ? tf : 8u;
		return true;
	}
	static const struct { const char *n; uint32_t bit; } tbl[] = {
		{"a", BB_NDS_BTN_A}, {"b", BB_NDS_BTN_B}, {"x", BB_NDS_BTN_X}, {"y", BB_NDS_BTN_Y},
		{"up", BB_NDS_BTN_UP}, {"down", BB_NDS_BTN_DOWN}, {"left", BB_NDS_BTN_LEFT}, {"right", BB_NDS_BTN_RIGHT},
		{"l", BB_NDS_BTN_L}, {"r", BB_NDS_BTN_R}, {"start", BB_NDS_BTN_START}, {"select", BB_NDS_BTN_SELECT}
	};
	for (unsigned i = 0; i < sizeof(tbl) / sizeof(tbl[0]); i++) {
		if (!strcmp(name, tbl[i].n)) {
			remote_keys = tbl[i].bit;
			remote_key_frames = f;
			return true;
		}
	}
	return false;
}

static int nds_dev_status(char *json, size_t cap)
{
	unsigned long hw3d = active_g3d ? (unsigned long)active_g3d->stats.hw_frames : 0ul;
	unsigned long sw3d = active_g3d ? (unsigned long)active_g3d->stats.sw_fallback_frames : 0ul;
	return snprintf(json, cap, ",\"nds_pica2d\":%d,\"nds_pica3d\":%d,\"nds_pica3d_hw\":%lu,\"nds_pica3d_sw\":%lu,\"nds_frames\":%lu",
	                active_pica ? 1 : 0, active_g3d ? 1 : 0, hw3d, sw3d,
	                (unsigned long)(active_nds ? bb_nds_frame_count(active_nds) : 0u));
}

const bb_dev_ops bb_nds_dev_ops = {
	.state = nds_dev_state,
	.key = nds_dev_key,
	.status = nds_dev_status
};

static void nds_cheat_reset_cb(void) { bb_nds_cheats_reset(&active_cheat_eng); }
static void nds_cheat_set_cb(unsigned idx, bool on, const char *code)
{
	bb_nds_cheats_set(&active_cheat_eng, idx, on, code);
}
static size_t nds_save_state_size(void) { return active_nds ? bb_nds_state_size(active_nds) : 0u; }
static bool nds_save_state_save(void *buf, size_t cap, size_t *len)
{
	return active_nds && bb_nds_state_save(active_nds, buf, cap, len);
}
static bb_state_result nds_save_state_load(const void *buf, size_t len, bool keep_battery)
{
	(void)keep_battery;
	if (!active_nds) return BB_STATE_DAMAGED;
	/* SAVE SAFETY RULE: Postcards never roll back cartridge battery memory or restore
	 * stale backup SPI write-enable / transaction state; bb_save preserves the newest battery. */
	int r = bb_nds_state_load(active_nds, buf, len, /*keep_battery=*/true);
	if (r == 0) {
		if (active_g2d) nds_g2d_reset(active_g2d);
		if (active_rw) bb_nds_rewind_reset(active_rw);
	} else if (bb_nds_backup_has_pending(active_nds) && active_pending.last_flush_failed) {
		bb_pause_notice(UI_RWSAVE_POSTCARD_NOT_LOADED);
	}
	return (bb_state_result)r;
}
static bool nds_save_battery(void **data, size_t *size)
{
	return active_nds && bb_nds_battery_data(active_nds, data, size);
}
static uint32_t nds_save_battery_gen(void)
{
	return active_nds ? bb_nds_battery_generation(active_nds) : 0u;
}
static bool nds_save_battery_native(size_t bytes)
{
	return active_nds && bb_nds_battery_native_size(bytes);
}
const bb_save_ops bb_nds_save_ops = {
	.state_size = nds_save_state_size,
	.state_save = nds_save_state_save,
	.state_load = nds_save_state_load,
	.battery = nds_save_battery,
	.battery_generation = nds_save_battery_gen,
	.battery_native = nds_save_battery_native,
	.battery_fill = 0xFFu,
	.state_magic = "BBNDS001"
};

static bool nds_picture_rgb565(uint16_t *rgb565, unsigned *w, unsigned *h)
{
	if (!active_nds || !rgb565 || !w || !h) return false;
	const uint16_t *top, *bot;
	if (active_pica && active_g2d) {
		nds_g2d_render_sw(active_nds, active_g2d);
		top = nds_g2d_top_fb(active_nds, active_g2d);
		bot = nds_g2d_bottom_fb(active_nds, active_g2d);
	} else {
		top = bb_nds_top_fb(active_nds);
		bot = bb_nds_bottom_fb(active_nds);
	}
	return bb_nds_make_dual_thumbnail(top, bot, rgb565, w, h);
}

static void nds_pause_audio(bool paused)
{
	/* Flush any post-restore branch save atomically to <save>.pending before Pause, Sleep, or HOME. */
	if (paused && active_nds)
		(void)bb_nds_pending_flush(&active_pending, active_nds);
	if (active_audio) audio_pause(paused);
}

static bool nds_resize_and_flush(void)
{
	return bb_save_resize_battery() && bb_save_flush();
}

static bool nds_confirm_cb(void *ctx, const char *title, const char *body, const char *accept_label)
{
	(void)ctx;
	return bb_pause_confirm(title, body, accept_label);
}

static void nds_pending_startup_prompt(const bb_launch *launch, bb_nds *nds, bool *save_resize_failed)
{
	if (launch->remote) return;
	void *bp = NULL, *disk_pending = NULL;
	size_t bs = 0, ps = 0;
	if (!bb_nds_pending_probe_size(&active_pending, &ps)) {
		if (!bb_nds_battery_data(nds, &bp, &bs)) return;
		ps = bs;
	}
	if (!bb_nds_pending_load_startup(&active_pending, ps, &disk_pending))
		return;
	bool use_p = nds_confirm_cb(NULL, UI_RWSAVE_ASK_TITLE, UI_RWSAVE_ASK_BODY, UI_RWSAVE_ASK_ACCEPT);
	if (aptMainLoop()) {
		bool ok = bb_nds_pending_resolve_startup(&active_pending, nds, disk_pending, ps,
		                                         use_p, nds_resize_and_flush);
		if (!ok) {
			if (use_p && !bb_save_resize_battery()) {
				if (save_resize_failed) *save_resize_failed = true;
				bb_save_invalidate();
			}
			bb_pause_notice(UI_RWSAVE_BOTH_KEPT);
		}
	}
	safe_release(disk_pending);
}

typedef struct {
	bool     noticed_pending;
	bool     noticed_oom;
	bool     last_flush_ok;
	uint32_t last_pending_gen;
	unsigned retry_cooldown;
} nds_pending_ui_state;

static void nds_pending_after_frame(bb_nds *nds, nds_pending_ui_state *st)
{
	if (!st->noticed_oom && bb_nds_backup_pending_oom(nds)) {
		st->noticed_oom = true;
		bb_pause_notice(UI_RWSAVE_LOW_MEMORY);
	}
	if (!bb_nds_backup_has_pending(nds)) {
		st->retry_cooldown = 0u;
		return;
	}
	uint32_t pgen = bb_nds_backup_pending_generation(nds);
	bool changed = (pgen != st->last_pending_gen);
	if (!changed && active_pending.last_flush_failed && st->retry_cooldown > 0u) {
		st->retry_cooldown--;
		return;
	}
	bool ok = bb_nds_pending_flush(&active_pending, nds);
	st->last_pending_gen = pgen;
	st->retry_cooldown = ok ? 0u : 60u;
	if (!st->noticed_pending) {
		st->noticed_pending = true;
		st->last_flush_ok = ok;
		log_printf("nds: newer battery save kept; post-restore save stored in .pending (ok=%d)\n", ok ? 1 : 0);
		log_soon();
		bb_pause_notice(ok ? UI_RWSAVE_APART
		                   : UI_RWSAVE_APART_FAILED);
	} else if (st->last_flush_ok && !ok) {
		st->last_flush_ok = false;
		log_printf("nds: later .pending flush failed; kept in memory\n");
		log_soon();
		bb_pause_notice(UI_RWSAVE_KEPT_IN_MEMORY);
	} else if (!st->last_flush_ok && ok) {
		st->last_flush_ok = true;
		bb_pause_notice(UI_RWSAVE_APART_AGAIN);
	}
}

static bool nds_can_exit_pending(const bb_launch *launch, bb_nds *nds)
{
	if (!bb_nds_backup_has_pending(nds)) return true;
	if (launch->remote || !aptMainLoop()) {
		(void)bb_nds_pending_flush(&active_pending, nds);
		return true;
	}
	return bb_nds_pending_exit_step(&active_pending, nds, nds_confirm_cb, NULL,
	                                nds_resize_and_flush, aptMainLoop) == BB_NDS_EXIT_PROCEED;
}

static void nds_pending_on_exit(const bb_launch *launch, bb_nds *nds, bb_run_result res, bool back)
{
	if (!bb_nds_backup_has_pending(nds)) return;
	(void)bb_nds_pending_flush(&active_pending, nds);
	if (back || launch->remote || res != BB_RUN_QUIT || !aptMainLoop()) return;
	while (aptMainLoop() && bb_nds_backup_has_pending(nds)) {
		if (bb_nds_pending_exit_step(&active_pending, nds, nds_confirm_cb, NULL,
		                             nds_resize_and_flush, aptMainLoop) == BB_NDS_EXIT_PROCEED)
			break;
	}
}

static void nds_audio_restored(void)
{
	if (active_nds) bb_nds_audio_clear(active_nds);
}

static void nds_pause_reset_cb(void)
{
	if (active_nds) bb_nds_reset(active_nds);
	if (active_g2d) nds_g2d_reset(active_g2d);
	if (active_rw) bb_nds_rewind_reset(active_rw);
}

static void nds_draw_pause_top(void *ud)
{
	if (active_pica) nds_g2d_pica_draw_top(ud);
	else {
		extern void nds_draw_top_sw(void *u);
		nds_draw_top_sw(ud);
	}
}

static uint32_t fb_hash32(const uint16_t *fb)
{
	uint32_t h = 2166136261u;
	for (unsigned i = 0; i < BB_NDS_SCREEN_W * BB_NDS_SCREEN_H; i++)
		h = (h ^ fb[i]) * 16777619u;
	return h;
}

typedef struct {
	bool active;
	unsigned interp_frames;
	unsigned jit_frames;
	unsigned max_ms;
} bench_cfg;

static bench_cfg read_bench_cfg(const char *rom_path)
{
	bench_cfg cfg = {0};
	const char *slash = strrchr(rom_path, '/');
	if (!slash) return cfg;
	size_t dir_len = (size_t)(slash - rom_path);
	if (dir_len + 16 >= 512) return cfg;
	char path[512];
	memcpy(path, rom_path, dir_len);
	snprintf(path + dir_len, sizeof(path) - dir_len, "/nds_bench.cfg");
	FILE *f = fopen(path, "r");
	if (!f) return cfg;
	cfg.active = true;
	cfg.interp_frames = 30;
	cfg.jit_frames = 120;
	cfg.max_ms = 8000;
	char line[128];
	while (fgets(line, sizeof(line), f)) {
		unsigned v = 0;
		if (sscanf(line, "interp_frames=%u", &v) == 1 && v > 0) cfg.interp_frames = v;
		else if (sscanf(line, "jit_frames=%u", &v) == 1 && v > 0) cfg.jit_frames = v;
		else if (sscanf(line, "max_ms=%u", &v) == 1 && v >= 500) cfg.max_ms = v;
	}
	fclose(f);
	return cfg;
}

static bool run_bench_phase(bb_nds *nds, const char *rom_name, const char *mode_name,
                            bool use_jit, unsigned target_frames, unsigned max_ms)
{
	bb_nds_set_skip_video(nds, true);
	bb_nds_set_jit_enabled(nds, use_jit);
	bb_nds_reset(nds);

	/* Warmup 2 frames (compiles hot blocks in JIT mode, stabilizes state in both modes). */
	for (unsigned w = 0; w < 2; w++) {
		if (!aptMainLoop() || dev_tick(true)) return false;
		bb_nds_run_frame(nds);
	}
	bb_nds_reset_stats(nds);

	uint64_t t0 = svcGetSystemTick();
	uint64_t limit_ticks = (uint64_t)max_ms * (SYSCLOCK_ARM11 / 1000ULL);
	unsigned done = 0;
	while (done < target_frames) {
		if (!aptMainLoop() || dev_tick(true)) return false;
		bb_nds_run_frame(nds);
		done++;
		if (done >= 5 && (svcGetSystemTick() - t0) >= limit_ticks)
			break;
	}
	uint64_t ticks = svcGetSystemTick() - t0;
	double ms = (double)ticks * 1000.0 / (double)SYSCLOCK_ARM11;
	double fps = ms > 0.0 ? ((double)done * 1000.0 / ms) : 0.0;
	double pct = fps * 100.0 / DS_REFRESH_HZ;
	bb_nds_stats st;
	bb_nds_get_stats(nds, &st);
	log_printf("nds-bench: rom=%s mode=%s frames=%u ms=%.1f fps=%.2f pct=%.1f "
	           "a9_cyc=%llu a7_cyc=%llu blks=%lu/%lu flushes=%lu/%lu fb=%llu/%llu "
	           "m0=%08lX m1=%lu m3=%08lX m4=%lu m6=%08lX\n",
	           rom_name, mode_name, done, ms, fps, pct,
	           (unsigned long long)st.arm9_cycles, (unsigned long long)st.arm7_cycles,
	           (unsigned long)st.arm9_blocks, (unsigned long)st.arm7_blocks,
	           (unsigned long)st.arm9_flushes, (unsigned long)st.arm7_flushes,
	           (unsigned long long)st.arm9_fallbacks, (unsigned long long)st.arm7_fallbacks,
	           (unsigned long)bb_nds_read_main_ram32(nds, 0x200000),
	           (unsigned long)bb_nds_read_main_ram32(nds, 0x200004),
	           (unsigned long)bb_nds_read_main_ram32(nds, 0x20000C),
	           (unsigned long)bb_nds_read_main_ram32(nds, 0x200010),
	           (unsigned long)bb_nds_read_main_ram32(nds, 0x200018));
	log_soon();
	return true;
}

static bool run_bench_suite(bb_nds *nds, const char *rom_path, const bench_cfg *cfg, bool has_jit)
{
	const char *base = strrchr(rom_path, '/');
	const char *rom_name = base ? base + 1 : rom_path;

	if (has_jit) {
		if (!run_bench_phase(nds, rom_name, "jit", true, cfg->jit_frames, cfg->max_ms))
			return false;
	}
	if (!run_bench_phase(nds, rom_name, "interp", false, cfg->interp_frames, cfg->max_ms))
		return false;

	/* Full machine-state parity check on hardware (12 frames: checkpoints at frames 6 and 12). */
	if (has_jit) {
		bb_nds_digest rd[2], jd[2];
		uint32_t rt[2], rb[2], jt[2], jb[2];
		bb_nds_set_skip_video(nds, false);
		bb_nds_set_jit_enabled(nds, false);
		bb_nds_reset(nds);
		for (unsigned i = 1; i <= 12; i++) {
			if (!aptMainLoop() || dev_tick(true)) return false;
			bb_nds_run_frame(nds);
			if (i == 6 || i == 12) {
				unsigned s = (i == 6) ? 0u : 1u;
				bb_nds_digest_state(nds, &rd[s]);
				rt[s] = fb_hash32(bb_nds_top_fb(nds));
				rb[s] = fb_hash32(bb_nds_bottom_fb(nds));
			}
		}

		bb_nds_set_jit_enabled(nds, true);
		bb_nds_reset(nds);
		for (unsigned i = 1; i <= 12; i++) {
			if (!aptMainLoop() || dev_tick(true)) return false;
			bb_nds_run_frame(nds);
			if (i == 6 || i == 12) {
				unsigned s = (i == 6) ? 0u : 1u;
				bb_nds_digest_state(nds, &jd[s]);
				jt[s] = fb_hash32(bb_nds_top_fb(nds));
				jb[s] = fb_hash32(bb_nds_bottom_fb(nds));
			}
		}
		bool ok = true;
		for (unsigned s = 0; s < 2; s++) {
			bool sm = (rt[s] == jt[s] && rb[s] == jb[s]
			           && memcmp(&rd[s], &jd[s], sizeof(rd[s])) == 0);
			if (!sm) ok = false;
			log_printf("nds-parity: rom=%s f=%u top=%08lX/%08lX bot=%08lX/%08lX "
			           "cpu9=%08lX/%08lX cpu7=%08lX/%08lX sys=%08lX/%08lX ram=%08lX/%08lX "
			           "cyc=%llu/%llu:%llu/%llu insn=%llu/%llu:%llu/%llu match=%d\n",
			           rom_name, (s == 0) ? 6u : 12u,
			           (unsigned long)rt[s], (unsigned long)jt[s],
			           (unsigned long)rb[s], (unsigned long)jb[s],
			           (unsigned long)rd[s].cpu9_hash, (unsigned long)jd[s].cpu9_hash,
			           (unsigned long)rd[s].cpu7_hash, (unsigned long)jd[s].cpu7_hash,
			           (unsigned long)rd[s].sys_hash, (unsigned long)jd[s].sys_hash,
			           (unsigned long)rd[s].ram_hash, (unsigned long)jd[s].ram_hash,
			           (unsigned long long)rd[s].arm9_cycles, (unsigned long long)jd[s].arm9_cycles,
			           (unsigned long long)rd[s].arm7_cycles, (unsigned long long)jd[s].arm7_cycles,
			           (unsigned long long)rd[s].arm9_insns, (unsigned long long)jd[s].arm9_insns,
			           (unsigned long long)rd[s].arm7_insns, (unsigned long long)jd[s].arm7_insns,
			           sm ? 1 : 0);
		}
		(void)ok;
		log_soon();
	} else {
		bb_nds_set_skip_video(nds, false);
		bb_nds_reset(nds);
	}
	log_printf("nds-bench: done rom=%s\n", rom_name);
	log_soon();
	return true;
}

static C3D_Tex texture[2] BB_SESSION_BSS;
static Tex3DS_SubTexture sub[2] BB_SESSION_BSS;
static bool ready;

static size_t file_rom_read(void *ctx, uint32_t offset, void *dst, size_t len)
{
	FILE *f = ctx;
	if (fseek(f, (long)offset, SEEK_SET) != 0)
		return 0;
	return fread(dst, 1, len, f);
}

static bool BB_FRAME_CODE(nds) upload_pair(const uint16_t *top, const uint16_t *bottom)
{
	if (!gspHasGpuRight())
		return false;
	video_gpu_frame_begin();
	video_gpu_wait_previous();
	if (!ready) {
		for (int i = 0; i < 2; i++) {
			if (!C3D_TexInit(&texture[i], BB_NDS_W, 256, GPU_RGB565)) {
				for (int j = 0; j < i; j++)
					C3D_TexDelete(&texture[j]);
				return false;
			}
			memset(texture[i].data, 0, texture[i].size);
			C3D_TexSetWrap(&texture[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		}
		ready = true;
	}
	const GPU_TEXTURE_FILTER_PARAM filter = bb_nds_view_smooth() ? GPU_LINEAR : GPU_NEAREST;
	for (int i = 0; i < 2; i++)
		C3D_TexSetFilter(&texture[i], filter, filter);
	const uint16_t *picture[2] = {top, bottom};
	for (int i = 0; i < 2; i++) {
		if (!bb_retro_upload(texture[i].data, BB_NDS_W, 256, picture[i], BB_NDS_W, BB_NDS_H, BB_NDS_W * 2, RETRO_PIXEL_FORMAT_RGB565))
			return false;
		sub[i] = (Tex3DS_SubTexture){BB_NDS_W, BB_NDS_H, 0, 1, 1.0f, 1.0f - (float)BB_NDS_H / 256};
		GSPGPU_FlushDataCache(texture[i].data, texture[i].size);
	}
	C2D_Prepare();
	return true;
}

/* The two game pictures, centered at 1x. Only these two draw functions are exempt from the shared-component rule
 * (tests/ui_consistency/check.py): they draw the game frame, not a frontend surface. */
BB_FRAME_CODE(nds) static void draw_top(void *unused)
{
	(void)unused;
	if (!ready)
		return;
	const float scale = bb_nds_view_scale();
	C2D_Image image = {&texture[0], &sub[0]};
	C2D_DrawImageAt(image, (400.0f - BB_NDS_W * scale) / 2, (240.0f - BB_NDS_H * scale) / 2, .5f, NULL, scale, scale);
}

void nds_draw_top_sw(void *unused) { draw_top(unused); }

BB_FRAME_CODE(nds) static void draw_bottom(void *unused)
{
	(void)unused;
	if (!ready)
		return;
	const float scale = bb_nds_view_scale();
	C2D_Image image = {&texture[1], &sub[1]};
	C2D_DrawImageAt(image, (320.0f - BB_NDS_W * scale) / 2, (240.0f - BB_NDS_H * scale) / 2, .5f, NULL, scale, scale);
	if (compact_fps)
		statsview_draw_corner();
}

/* The shared Button mappings page (Settings: Button mappings) says which 3DS key presses each DS button. */
static uint32_t pad_map[16];

static uint32_t ds_keys(uint32_t held)
{
	static const struct { unsigned id, bit; } ds[] = {
		{RETRO_DEVICE_ID_JOYPAD_A, BB_NDS_A}, {RETRO_DEVICE_ID_JOYPAD_B, BB_NDS_B}, {RETRO_DEVICE_ID_JOYPAD_X, BB_NDS_X},
		{RETRO_DEVICE_ID_JOYPAD_Y, BB_NDS_Y}, {RETRO_DEVICE_ID_JOYPAD_L, BB_NDS_L}, {RETRO_DEVICE_ID_JOYPAD_R, BB_NDS_R},
		{RETRO_DEVICE_ID_JOYPAD_START, BB_NDS_START}, {RETRO_DEVICE_ID_JOYPAD_SELECT, BB_NDS_SELECT},
		{RETRO_DEVICE_ID_JOYPAD_UP, BB_NDS_UP}, {RETRO_DEVICE_ID_JOYPAD_DOWN, BB_NDS_DOWN},
		{RETRO_DEVICE_ID_JOYPAD_LEFT, BB_NDS_LEFT}, {RETRO_DEVICE_ID_JOYPAD_RIGHT, BB_NDS_RIGHT}
	};
	uint32_t out = 0;
	for (unsigned i = 0; i < sizeof(ds) / sizeof(*ds); i++)
		if (held & pad_map[ds[i].id])
			out |= ds[i].bit;
	return out;
}

static void BB_FRAME_CODE(nds) drain_nds_audio(bb_nds *nds)
{
	if (!active_audio) return;
	int16_t buf[512 * 2];
	size_t n;
	while ((n = bb_nds_audio_read(nds, buf, 512u)) > 0u)
		audio_write(buf, n);
}

static bool nds_pica3d_on_swap(bb_nds *nds, nds_gpu3d *g)
{
	nds_g3d_gpu *g3d = (nds_g3d_gpu *)nds->gpu3d_ctx;
	return g3d ? nds_g3d_gpu_prepare(g3d, nds, g) : false;
}

static void nds_pica3d_materialize_sw(bb_nds *nds, nds_gpu3d *g)
{
	nds_g3d_gpu *g3d = (nds_g3d_gpu *)nds->gpu3d_ctx;
	if (g3d && g) nds_g3d_gpu_exec_sw_model(g3d, g->color, g->alpha);
}

static bool nds_pica_session_start(bb_nds *nds, nds_g2d **g2d_out, nds_g3d_gpu **g3d_out, bool *use_3d_out)
{
	*g2d_out = NULL; *g3d_out = NULL; *use_3d_out = false;
	if (!nds_g2d_pica_init()) return false;
	nds_g2d *g2d = nds_g2d_create(nds);
	if (!g2d) { nds_g2d_pica_exit(); return false; }
	*g2d_out = g2d;
	if (nds_g3d_pica_init()) {
		nds_g3d_gpu *g3d = nds_g3d_gpu_create();
		if (g3d) {
			nds->gpu3d_ctx = g3d;
			nds->gpu3d_on_swap = nds_pica3d_on_swap;
			nds->gpu3d_materialize_sw = nds_pica3d_materialize_sw;
			nds_g2d_pica_set_3d(g3d);
			*g3d_out = g3d;
			*use_3d_out = true;
		} else {
			nds_g3d_pica_exit();
		}
	}
	return true;
}

static void nds_pica_session_stop(bb_nds *nds, nds_g2d *g2d, nds_g3d_gpu *g3d, bool use_pica, bool use_3d)
{
	if (use_3d) {
		nds_g2d_pica_set_3d(NULL);
		nds->gpu3d_hw_ready = false;
		nds->gpu3d_ctx = NULL;
		nds->gpu3d_on_swap = NULL;
		nds->gpu3d_materialize_sw = NULL;
		nds_g3d_pica_exit();
		nds_g3d_gpu_destroy(g3d);
	}
	if (use_pica) {
		nds_g2d_pica_exit();
		nds_g2d_destroy(nds, g2d);
	}
}

static bb_nds_input BB_FRAME_CODE(nds) nds_collect_input(uint32_t held)
{
	bb_nds_input in = {.keys = ds_keys(held)};
	if (held & KEY_TOUCH) {
		touchPosition touch;
		hidTouchRead(&touch);
		in.touching = bb_nds_touch_to_screen(touch.px, touch.py, &in.touch_x, &in.touch_y);
	}
	if (remote_key_frames > 0u) {
		in.keys |= remote_keys;
		if (--remote_key_frames == 0u) remote_keys = 0u;
	}
	if (remote_touch && remote_touch_frames > 0u) {
		in.touching = true;
		in.touch_x = remote_touch_x;
		in.touch_y = remote_touch_y;
		if (--remote_touch_frames == 0u) remote_touch = false;
	}
	return in;
}

static void nds_sync_battery_size(bb_nds *nds, size_t *known_bytes, bool *failed)
{
	(void)bb_nds_sync_battery_size(nds, known_bytes, failed,
	                               bb_save_resize_battery, bb_save_queue,
	                               bb_save_invalidate, bb_pause_notice);
}

static void BB_FRAME_CODE(nds) draw_bottom_pica(void *unused)
{
	nds_g2d_pica_draw_bottom(unused);
	if (compact_fps)
		statsview_draw_corner();
}

static bool BB_FRAME_CODE(nds) nds_present_frame(bb_nds *nds, nds_g2d *g2d, bool use_pica, bool log_stats,
                              char *error, size_t cap)
{
	if (use_pica) {
		nds_g2d_prepare_frame(nds, g2d);
		if (!nds_g2d_pica_render(nds, g2d)) {
			log_printf("nds: pica 2d render failed\n");
			snprintf(error, cap, UI_DS_NO_MEMORY_VIDEO);
			return false;
		}
		if (log_stats) {
			nds_g2d_stats gst;
			nds_g2d_get_stats(g2d, &gst);
			log_printf("nds: pica2d stats f=%llu bands=%llu native=%llu fallback_lines=%llu bg=%llu/%llu obj=%llu/%llu\n",
			           (unsigned long long)gst.frames, (unsigned long long)gst.gpu_bands,
			           (unsigned long long)gst.pica_native_bands, (unsigned long long)gst.cpu_fallback_lines,
			           (unsigned long long)gst.bg_hits, (unsigned long long)gst.bg_rebuilds,
			           (unsigned long long)gst.obj_hits, (unsigned long long)gst.obj_rebuilds);
			log_soon();
		}
		ui_begin();
		video_present(false, nds_g2d_pica_draw_top, draw_bottom_pica, NULL);
		return true;
	}
	if (!upload_pair(bb_nds_top_fb(nds), bb_nds_bottom_fb(nds))) {
		log_printf("nds: could not make the picture textures\n");
		snprintf(error, cap, UI_DS_NO_MEMORY_VIDEO);
		return false;
	}
	ui_begin();
	video_present(false, draw_top, draw_bottom, NULL);
	return true;
}

/* The session's settings: the pad mapping, the view, the frame-rate counter (the rows of sys_nds.c). */
static void nds_session_settings(const bb_launch *launch)
{
	if (bb_system_nds.settings_open) bb_system_nds.settings_open(launch->id.key);
	bb_controls_device_open(&bb_active_controls, "nds", launch->id.key, true);
	uint32_t turbo_a, turbo_b;
	bb_controls_map(&bb_active_controls, pad_map, &turbo_a, &turbo_b);
	bb_nds_view_set(bb_setting(&bb_system_nds, NDS_ROW_SCREEN_SIZE) == 1, bb_setting(&bb_system_nds, NDS_ROW_FILTER) > 0);
	compact_fps = bb_setting(&bb_system_nds, NDS_ROW_SHOW_FPS);
	if (compact_fps) {
		statsview_context(&compact_fps, false, NULL);
		statsview_begin(bb_system_nds.name);
	}
}

typedef struct { unsigned frames; uint64_t start; } nds_fps;

/* One emulated frame counted; each second the counter's sample goes to statsview. */
static void nds_fps_frame(nds_fps *f)
{
	f->frames++;
	uint64_t now = svcGetSystemTick();
	if (now - f->start < SYSCLOCK_ARM11)
		return;
	statsview_sample sample = {.elapsed = (unsigned)((now - f->start) / (SYSCLOCK_ARM11 / 1000)),
	                           .target = (float)DS_REFRESH_HZ, .frames = f->frames, .shown = f->frames};
	statsview_update(&sample);
	f->frames = 0;
	f->start = now;
}

/* Keep the frame loop in its fixed slot when called from cold session setup. */
static bb_run_result BB_FRAME_CODE(nds) __attribute__((noinline))
run_live_loop(const bb_launch *launch, bb_nds *nds, bool *save_resize_failed, char *error, size_t cap)
{
	nds_g2d *g2d = NULL;
	nds_g3d_gpu *g3d = NULL;
	bool use_pica3d = false;
	bool use_pica = nds_pica_session_start(nds, &g2d, &g3d, &use_pica3d);
	active_g2d = g2d;
	active_g3d = g3d;
	active_pica = use_pica;
	active_rw = NULL;
	if (bb_setting(&bb_system_nds, NDS_ROW_REWIND)) {   /* Settings: Rewind, read once here */
		active_rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
		if (!active_rw) active_rw = bb_nds_rewind_create(2u * 1024u * 1024u);
		if (!active_rw) active_rw = bb_nds_rewind_create(1u * 1024u * 1024u);
	}
	active_audio = audio_init(DS_AUDIO_HZ);
	if (active_audio) { audio_boost_sync(); audio_pause(false); }
	log_printf("nds: pica2d=%d pica3d=%d audio=%d rewind=%d\n", use_pica ? 1 : 0,
	           use_pica3d ? 1 : 0, active_audio ? 1 : 0, active_rw ? 1 : 0);
	log_soon();

	nds_session_settings(launch);
	bb_nds_cheats_reset(&active_cheat_eng);
	bb_cheats_open(&active_cheats_list, "nds", launch->id.key, nds_cheat_reset_cb, nds_cheat_set_cb, NULL, NULL, 0);
	bb_active_cheats = &active_cheats_list;   /* the pause card's Cheats page reads this file (bb_file_cheats) */

	bb_pause_config pcfg = {
		.system = &bb_system_nds,
		.title = (launch->entry && launch->entry->title[0]) ? launch->entry->title : launch->id.key,
		.draw_game = nds_draw_pause_top,
		.pause = nds_pause_audio,
		.reset = nds_pause_reset_cb
	};
	bb_pause_begin(&pcfg);
	nds_pending_startup_prompt(launch, nds, save_resize_failed);
	size_t save_bat_bytes = 0;
	bool noticed_save_fail = false;
	{ void *bp = NULL; if (!bb_nds_battery_data(nds, &bp, &save_bat_bytes)) save_bat_bytes = 0; }
	int ans = (!launch->remote && !launch->resume && bb_save_exists(BB_SLOT_CONTINUE)) ? bb_pause_prompt() : BB_CONTINUE_ASK;
	bool back = (ans == BB_CONTINUE_BACK);
	if (!back && !launch->remote && (launch->resume || ans == BB_CONTINUE_YES))
		bb_save_state(BB_SLOT_CONTINUE, false);

	const uint64_t period = (uint64_t)(SYSCLOCK_ARM11 / DS_REFRESH_HZ);
	uint64_t deadline = svcGetSystemTick();
	unsigned leave = 0;
	bb_nds_frame_cadence cadence;
	bb_nds_cadence_reset(&cadence);
	nds_pending_ui_state pui = {0};
	nds_fps fps = {.start = svcGetSystemTick()};
	remote_keys = 0u; remote_key_frames = 0u;
	remote_touch = false; remote_touch_frames = 0u;
	bb_run_result res = BB_RUN_QUIT;

	while (!back && bb_save_runnable() && aptMainLoop() && leave < FRAMES_TO_LEAVE) {
		if (dev_tick(true))
			break;
		bb_nds_check_save_failed(bb_save_failed, &noticed_save_fail, bb_pause_notice);
		input_poll();
		uint32_t held = input_keys_held();
		uint32_t down = input_keys_down();
		if ((held & KEY_L) && (held & KEY_R) && (down & KEY_SELECT)) {
			if (bb_nds_backup_has_pending(nds)) {
				bool ok = bb_nds_pending_flush(&active_pending, nds);
				bb_pause_notice(ok ? UI_RWSAVE_APART
				                   : UI_RWSAVE_STILL_IN_MEMORY);
			}
			if (bb_pause_run()) {
				if (nds_can_exit_pending(launch, nds)) break;
			}
			if (!bb_nds_backup_has_pending(nds)) pui.noticed_pending = false;
			deadline = svcGetSystemTick();
			continue;
		}
		leave = (held & KEY_START) && (held & KEY_SELECT) ? leave + 1 : 0;
		if (leave >= FRAMES_TO_LEAVE && !nds_can_exit_pending(launch, nds)) {
			leave = 0;
			deadline = svcGetSystemTick();
			continue;
		}
		bb_nds_frame_actions act = bb_nds_cadence_step(&cadence, input_rewind(), active_rw != NULL);
		bool need_present = true;
		if (act.do_rewind_pop) {
			if (bb_nds_rewind_pop(active_rw, nds)) {
				if (g2d) nds_g2d_reset(g2d);
				if (g3d) nds_g3d_gpu_reset(g3d);
				bb_nds_audio_clear(nds);
				pui.noticed_pending = false;
			} else if (bb_nds_backup_has_pending(nds) && active_pending.last_flush_failed) {
				bb_pause_notice(UI_RWSAVE_REWIND_CANCELLED);
			}
		} else if (act.do_emulate_frame) {
			bb_nds_input in = nds_collect_input(held);
			bb_nds_set_input(nds, in.keys, in.touching, in.touch_x, in.touch_y);
			bb_nds_cheats_apply(&active_cheat_eng, nds);
			bb_nds_run_frame(nds);
			if (bb_nds_handle_save_mismatch(nds, bb_save_invalidate, bb_pause_notice, error, cap)) {
				res = BB_RUN_FAILED;
				break;
			}
			nds_sync_battery_size(nds, &save_bat_bytes, save_resize_failed);
			nds_pending_after_frame(nds, &pui);
			if (act.do_rewind_push)
				bb_nds_rewind_push(active_rw, nds);
			drain_nds_audio(nds);
		}
		if (need_present && !nds_present_frame(nds, g2d, use_pica,
		                                       cadence.live_frames == 5u && act.do_emulate_frame,
		                                       error, cap)) {
			res = BB_RUN_FAILED;
			break;
		}
		if (act.do_save_queue) bb_save_queue();
		bb_session_tick();
		if (compact_fps && act.do_emulate_frame)
			nds_fps_frame(&fps);
		if (input_fast_forward()) {
			deadline = svcGetSystemTick();
		} else {
			deadline += period;
			uint64_t now = svcGetSystemTick();
			if (now < deadline)
				svcSleepThread((deadline - now) * 1000000000ULL / SYSCLOCK_ARM11);
			else
				deadline = now;
		}
	}
	nds_pending_on_exit(launch, nds, res, back);
	bb_active_cheats = NULL;
	bb_cheats_close(&active_cheats_list);
	if (active_audio) { audio_pause(true); audio_exit(); active_audio = false; }
	if (active_rw) { bb_nds_rewind_destroy(active_rw); active_rw = NULL; }
	nds_pica_session_stop(nds, g2d, g3d, use_pica, use_pica3d);
	active_g2d = NULL;
	active_g3d = NULL;
	active_pica = false;
	return res;
}

static bb_run_result run_session(const bb_launch *launch, char *error, size_t cap)
{
	FILE *f = fopen(launch->path, "rb");
	if (!f) {
		snprintf(error, cap, UI_DS_OPEN_FAILED);
		return BB_RUN_FAILED;
	}
	long fsz = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
	if (fsz <= 0 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		snprintf(error, cap, UI_DS_READ_FAILED);
		return BB_RUN_FAILED;
	}
	bb_nds *nds = bb_nds_create();
	if (!nds) {
		fclose(f);
		snprintf(error, cap, UI_DS_NO_MEMORY);
		return BB_RUN_FAILED;
	}
	uint8_t *rom_buf = NULL;
	bool loaded = false;
	if ((uint64_t)fsz <= ROM_RAM_LIMIT) {
		rom_buf = malloc((size_t)fsz);
		if (rom_buf && fread(rom_buf, 1, (size_t)fsz, f) == (size_t)fsz) {
			fclose(f);
			f = NULL;
			loaded = bb_nds_load_rom(nds, rom_buf, (uint32_t)fsz);
		}
	}
	if (!loaded && f) {
		free(rom_buf);
		rom_buf = NULL;
		bb_nds_rom_source src = {.ctx = f, .read = file_rom_read, .size = (uint32_t)fsz};
		loaded = bb_nds_load_source(nds, &src);
	}
	if (!loaded) {
		bb_nds_destroy(nds);
		free(rom_buf);
		if (f) fclose(f);
		snprintf(error, cap, UI_DS_NOT_VALID);
		return BB_RUN_FAILED;
	}

	size_t exec_bytes = 0;
	void *exec_base = (bb_session_system() == &bb_system_nds) ? bb_exec_arena(&exec_bytes) : NULL;
	bool has_jit = exec_base && bb_nds_attach_jit(nds, exec_base, exec_bytes);
	log_printf("nds: jit start active=%d arena=%u rom=%s\n", has_jit ? 1 : 0, (unsigned)exec_bytes, launch->path);
	log_soon();

	ready = false;
	ui_wants_3d = false;
	dev_game_started(launch->path, true);

	bench_cfg bcfg = read_bench_cfg(launch->path);
	bool bench_ok = true;
	if (bcfg.active)
		bench_ok = run_bench_suite(nds, launch->path, &bcfg, has_jit);

	active_nds = nds;
	const char *save_dir = launch->save_dir ? launch->save_dir : APP_SD_ROOT "/saves/nds";
	mkdir(APP_SD_ROOT "/saves", 0777);
	mkdir(save_dir, 0777);
	mkdir(APP_SD_ROOT "/states", 0777);
	mkdir(APP_SD_ROOT "/states/nds", 0777);
	char bat_path[512], state_base[512];
	snprintf(bat_path, sizeof(bat_path), "%s/%s.sav", save_dir, launch->id.key);
	snprintf(state_base, sizeof(state_base), APP_SD_ROOT "/states/nds/%s", launch->id.key);
	/* Adopt any existing valid DS save image size BEFORE bb_save_begin so it is loaded intact. */
	bool adopt_ok = true;
	if (bench_ok && !bb_nds_adopt_existing_battery(nds, bat_path)) {
		snprintf(error, cap, UI_DS_NO_MEMORY_SAVE);
		adopt_ok = false;
	}
	void *pic_buf = linearAlloc(BB_THUMB_BYTES);
	bb_save_config scfg = {
		.system = &bb_system_nds, .key = launch->id.key,
		.battery_path = bat_path, .state_base = state_base,
		.identity = launch->id.crc, .content_bytes = (uint32_t)fsz,
		.writer_core = 2, .notice = bb_pause_notice, .restored = nds_audio_restored,
		.picture = pic_buf ? nds_picture_rgb565 : NULL, .picture_buffer = pic_buf
	};
	bool save_on = bench_ok && adopt_ok && bb_save_begin(&scfg, error, cap);
	bool mismatch_abort = false;
	if (save_on) {
		char hist_group[160];
		snprintf(hist_group, sizeof(hist_group), "nds-%s", launch->id.key);
		bb_nds_pending_init(&active_pending, nds, bat_path, hist_group, bb_save_barrier);
		/* Run 1 proof frame after loading the player's battery save so frame 0 sees it. */
		bb_nds_run_frame(nds);
		if (bb_nds_handle_save_mismatch(nds, bb_save_invalidate, bb_pause_notice, error, cap))
			mismatch_abort = true;
		bb_nds_stats st;
		bb_nds_get_stats(nds, &st);
		log_printf("nds: jit past-start active=%d blks=%lu/%lu a9_cyc=%llu a7_cyc=%llu\n",
		           has_jit ? 1 : 0, (unsigned long)st.arm9_blocks, (unsigned long)st.arm7_blocks,
		           (unsigned long long)st.arm9_cycles, (unsigned long long)st.arm7_cycles);
		log_soon();
	}
	bool save_resize_failed = false;
	bb_run_result res = !bench_ok ? BB_RUN_QUIT
	                  : (save_on && !mismatch_abort) ? run_live_loop(launch, nds, &save_resize_failed, error, cap)
	                  : BB_RUN_FAILED;
	bool saved = true;
	if (save_on) {
		bool execution_ok = bb_save_runnable();
		saved = bb_save_end(res == BB_RUN_QUIT && !launch->remote && execution_ok);
		if (!bb_nds_finish_session(res != BB_RUN_FAILED, save_resize_failed, execution_ok, saved, error, cap))
			res = BB_RUN_FAILED;
	}
	if (pic_buf) linearFree(pic_buf);
	active_nds = NULL;
	if (gspHasGpuRight()) {
		video_gpu_idle();
		if (ready)
			for (int i = 0; i < 2; i++)
				C3D_TexDelete(&texture[i]);
	}
	ready = false;
	bb_nds_destroy(nds);
	free(rom_buf);
	if (f) fclose(f);
	dev_game_ended(saved && res != BB_RUN_FAILED);
	return res;
}

/* The engine is a loadable image in the executable arena (core.mk, nds_blob.c): in memory only while a game runs. */
bb_run_result bb_nds_run(const bb_launch *launch, char *error, size_t cap)
{
	if (!bb_nds_blob_load(error, cap))
		return BB_RUN_FAILED;
	bb_run_result result = run_session(launch, error, cap);
	bb_nds_blob_unload();
	return result;
}
