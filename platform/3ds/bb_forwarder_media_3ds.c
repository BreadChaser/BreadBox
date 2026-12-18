#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "app_input.h"
#include "app_paths.h"
#include "bb_dns.h"
#include "bb_forwarder_media_overlay.h"
#include "bb_forwarder_platform.h"
#include "bb_paths.h"
#include "bb_slots.h"
#include "bb_wait.h"
#include "cold_code.h"
#include "covers_png.h"
#include "csnd_out.h"
#include "devtools.h"
#include "libui.h"
#include "page_turn.h"
#include "platform_video.h"
#include "r15_screens.h"
#include "theme.h"
#include "ui.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_guard.h"
#include "ui_style.h"
#include "uisound.h"

BB_MENU_OBJECT_TEXT_CONST;

// Shared ephemeral state allocated only while the Add to Home Menu screen is open.
typedef struct {
	void (*top_bg)(void *);
	void *top_ud;
	flist_t list;
	C3D_Tex preview_tex;
	bool preview_tex_ok;
	unsigned preview_w, preview_h;
	bool preview_guide;
	bool has_preview;
	bool prog_can_cancel;
	bool touch_armed;   // a scan saw no finger down with Cancel on screen (ui_touch_armed)
	const char *prog_title, *prog_message;   // the progress card on screen, to draw again with or without Cancel
	// Camera session (only active inside Take photo / Scan QR).
	bool cam_active;
	u32 cam_transfer_bytes;
	// Audio preview buffer (linearAlloc, freed on preview_stop).
	s16 *aud_buf;
	ndspWaveBuf aud_wb;
	bool aud_csnd;
	bool aud_ndsp;
} fw_media_rt;

static fw_media_rt *rt;

// False: no memory for the screen's runtime (every card would stay blank).
bool bb_forwarder_media_3ds_begin(void (*top_bg)(void *), void *top_ud)
{
	if (rt)
		return true;
	rt = calloc(1, sizeof(*rt));
	if (rt) {
		rt->top_bg = top_bg;
		rt->top_ud = top_ud;
	}
	return rt != NULL;
}

static void preview_stop(void);
static void cam_close(void);

void bb_forwarder_media_3ds_release_gpu(void)
{
	if (!rt)
		return;
	preview_stop();
	cam_close();
	if (rt->preview_tex_ok) {
		if (gspHasGpuRight())
			video_gpu_idle();
		C3D_TexDelete(&rt->preview_tex);
		rt->preview_tex_ok = false;
	}
	rt->has_preview = false;
}

void bb_forwarder_media_3ds_end(void)
{
	if (!rt)
		return;
	bb_forwarder_media_3ds_release_gpu();
	free(rt);
	rt = NULL;
}

// --- Top-screen RGB565 preview upload (Morton 8x8 tiles into 512x256 texture) ---
static void upload_preview(const uint16_t *px, unsigned w, unsigned h)
{
	if (!rt || !px || !w || !h || w > 512u || h > 256u) {
		if (rt) rt->has_preview = false;
		return;
	}
	if (!rt->preview_tex_ok) {
		if (!C3D_TexInit(&rt->preview_tex, 512, 256, GPU_RGB565)) {
			rt->has_preview = false;
			return;
		}
		C3D_TexSetFilter(&rt->preview_tex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&rt->preview_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		rt->preview_tex_ok = true;
	}
	if (gspHasGpuRight())
		video_gpu_idle();
	u16 *dst = rt->preview_tex.data;
	for (unsigned y = 0; y < h; ++y) {
		for (unsigned x = 0; x < w; ++x) {
			u32 tile = ((y >> 3) * (512u >> 3) + (x >> 3)) << 6;
			u32 idx = tile | (x & 1u) | ((y & 1u) << 1) | ((x & 2u) << 1) |
			          ((y & 2u) << 2) | ((x & 4u) << 2) | ((y & 4u) << 3);
			dst[idx] = px[y * w + x];
		}
	}
	C3D_TexFlush(&rt->preview_tex);
	rt->preview_w = w;
	rt->preview_h = h;
	rt->has_preview = true;
}

typedef struct {
	const char *title;
	const char *eyebrow;
	const char *notice;
	const bb_fw_card_row *rows;
	int nrows;
	int sel;
	const ui_button_t *bar;
	int nbar;
} fw_card_draw_ctx;

typedef struct {
	const char *title;
	const char *message;
	bool can_cancel;
} fw_prog_ctx;

static void fw_r15_row_cb(int index, void *ud, r15_row_view *out)
{
	const fw_card_draw_ctx *c = ud;
	if (index < 0 || index >= c->nrows)
		return;
	const bb_fw_card_row *r = &c->rows[index];
	*out = (r15_row_view){
		.label = r->label, .value = r->value,
		.dim = r->dim, .accent_value = r->tone == UI_TONE_BLUE,
	};
}

#include "components/forwarder_media.inc"

static uint32_t present_card(const char *title, const char *eyebrow, const char *notice,
	const bb_fw_card_row *rows, int nrows, int *sel,
	const bb_fw_button *bar, int nbar,
	const uint16_t *preview_rgb565, unsigned pw, unsigned ph, bool camera_guide,
	bool reset_scroll)
{
	if (!rt || !aptMainLoop())
		return 0;
	rt->prog_can_cancel = false;
	rt->prog_title = NULL;
	if (dev_tick(false) || dev_ui_pending())
		return KEY_B;
	if (reset_scroll)
		ui_card_snap(&rt->list, sel ? *sel : 0, nrows);
	rt->preview_guide = camera_guide;
	if (preview_rgb565 && pw && ph)
		upload_preview(preview_rgb565, pw, ph);
	else
		rt->has_preview = false;

	ui_button_t ubar[UI_BAR_MAX];
	int un = nbar > UI_BAR_MAX ? UI_BAR_MAX : nbar;
	for (int i = 0; i < un; ++i)
		ubar[i] = (ui_button_t){ .key = bar[i].key, .label = bar[i].label, .icon = bar[i].icon };

	fw_card_draw_ctx ctx = {
		.title = title, .eyebrow = eyebrow, .notice = notice,
		.rows = rows, .nrows = nrows, .sel = sel ? *sel : 0,
		.bar = ubar, .nbar = un,
	};
	music_update();
	ui_begin();
	ui_page_present(false, draw_top_screen, draw_bottom_screen, &ctx);
	input_poll();
	int s = sel ? *sel : 0;
	u32 keys = r15_bar_card_touch(ubar, un, notice && notice[0], nrows, nrows > 0 ? &s : NULL, input_keys_down());
	u32 out = nrows > 0 ? ui_card_input(&rt->list, nrows, &s, keys) : keys;
	if (sel) *sel = s;
	if (nrows > 0)
		ui_card_update(&rt->list, s, nrows);
	return out;
}

void bb_forwarder_media_progress(const char *title, const char *message, bool can_cancel)
{
	if (!rt || !aptMainLoop())
		return;
	rt->has_preview = false;
	rt->prog_can_cancel = can_cancel;
	rt->touch_armed = false;
	rt->prog_title = title;
	rt->prog_message = message;
	fw_prog_ctx ctx = { title, message, can_cancel };
	ui_begin();
	ui_page_present(false, draw_top_screen, draw_progress_bottom, &ctx);
}

static void show_notice(const char *title, const char *body, const char *button_label)
{
	char act[32];
	snprintf(act, sizeof(act), "A  %s", button_label ? button_label : "OK");
	ui_confirm_action(title, body ? body : "", act, false);
}

static bool ask_choice(const char *title, const char *body, const char *yes_label, const char *no_label)
{
	return ui_confirm_pick(title, body ? body : "", yes_label ? yes_label : "Yes", no_label ? no_label : "Cancel");
}

static void sfx_cb(int event) { sfx_play(event); }

// --- Directory listing (filter extensions before capping at cap entries) ---
static bool match_ext(const char *name, const char *ext)
{
	size_t nl = strlen(name), el = strlen(ext);
	return nl > el && strcasecmp(name + nl - el, ext) == 0;
}

static bool dir_filter_accept(const char *name, bb_fw_dir_filter filter)
{
	if (filter == BB_FW_DIR_IMAGES)
		return match_ext(name, ".png") || match_ext(name, ".jpg") || match_ext(name, ".jpeg");
	if (filter == BB_FW_DIR_WAV)
		return match_ext(name, ".wav");
	return true;
}

static int cmp_dir_entry(const void *a, const void *b)
{
	const bb_fw_dir_entry *x = a, *y = b;
	if (x->is_dir != y->is_dir)
		return x->is_dir ? -1 : 1;
	return strcasecmp(x->name, y->name);
}

static int list_dir(const char *dir, bb_fw_dir_entry *out, int cap, bb_fw_dir_filter filter)
{
	if (!dir || !out || cap <= 0)
		return 0;
	DIR *d = opendir(dir);
	if (!d) return 0;
	int n = 0;
	struct dirent *de;
	while ((de = readdir(d)) && n < cap) {
		if (de->d_name[0] == '.')
			continue;
		bool is_dir = (de->d_type == DT_DIR);
		if (!is_dir && !dir_filter_accept(de->d_name, filter))
			continue;
		size_t len = strlen(de->d_name);
		if (len >= sizeof(out[n].name))
			continue;
		memcpy(out[n].name, de->d_name, len + 1);
		out[n].is_dir = is_dir;
		++n;
	}
	closedir(d);
	if (n > 1)
		qsort(out, (size_t)n, sizeof(*out), cmp_dir_entry);
	return n;
}

// --- 3DS Camera (only initialized inside camera/QR screen, strictly cleaned up!) ---
static bool cam_open(unsigned *w, unsigned *h)
{
	if (!rt || !w || !h)
		return false;
	cam_close();
	if (R_FAILED(camInit()))
		return false;
	Result rc = CAMU_SetSize(SELECT_OUT1, SIZE_QVGA, CONTEXT_A);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_15);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetNoiseFilter(SELECT_OUT1, true);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetAutoExposure(SELECT_OUT1, true);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetTrimming(PORT_CAM1, false);
	if (R_SUCCEEDED(rc)) rc = CAMU_GetMaxBytes(&rt->cam_transfer_bytes, 320, 240);
	if (R_SUCCEEDED(rc)) rc = CAMU_SetTransferBytes(PORT_CAM1, rt->cam_transfer_bytes, 320, 240);
	if (R_SUCCEEDED(rc)) rc = CAMU_Activate(SELECT_OUT1);
	if (R_SUCCEEDED(rc)) rc = CAMU_ClearBuffer(PORT_CAM1);
	if (R_SUCCEEDED(rc)) rc = CAMU_StartCapture(PORT_CAM1);
	if (R_FAILED(rc)) {
		CAMU_StopCapture(PORT_CAM1);
		CAMU_Activate(SELECT_NONE);
		camExit();
		return false;
	}
	rt->cam_active = true;
	*w = 320;
	*h = 240;
	return true;
}

static bool cam_capture(uint16_t *rgb565_out, unsigned w, unsigned h)
{
	if (!rt || !rt->cam_active || !rgb565_out || w != 320u || h != 240u)
		return false;
	CAMU_ClearBuffer(PORT_CAM1);
	Handle ev = 0;
	u32 bytes = w * h * 2u;
	Result rc = CAMU_SetReceiving(&ev, rgb565_out, PORT_CAM1, bytes, (s16)rt->cam_transfer_bytes);
	if (R_FAILED(rc))
		return false;
	// A stalled camera times out (a positive result that R_SUCCEEDED accepts): no frame arrived.
	return bb_wait_event_close(ev, 1000000000LL);
}

static void cam_close(void)
{
	if (!rt || !rt->cam_active)
		return;
	CAMU_StopCapture(PORT_CAM1);
	CAMU_Activate(SELECT_NONE);
	camExit();
	rt->cam_active = false;
}

// --- Bounded HTTP/HTTPS image download (QR image URL) ---
typedef struct {
	uint8_t *buf;
	size_t len, cap, max_bytes;
	bool overflow;
} http_buf;

static size_t http_write_cb(void *p, size_t sz, size_t nm, void *ud)
{
	http_buf *b = ud;
	size_t n = sz * nm;
	if (!n) return 0;
	if (b->len + n > b->max_bytes) {
		b->overflow = true;
		return 0;
	}
	if (b->len + n > b->cap) {
		size_t next = b->cap ? b->cap * 2u : 32768u;
		while (next < b->len + n) next *= 2u;
		if (next > b->max_bytes) next = b->max_bytes;
		uint8_t *m = realloc(b->buf, next);
		if (!m) {
			b->overflow = true;
			return 0;
		}
		b->buf = m;
		b->cap = next;
	}
	memcpy(b->buf + b->len, p, n);
	b->len += n;
	return n;
}

// One scan: B, or a tap on the Cancel button while a progress card that shows one is up: the same answer. A finger
// already down when the card came up is no tap: touch counts once a scan has seen it lifted.
bool bb_forwarder_media_cancel_scan(void)
{
	hidScanInput();
	u32 down = hidKeysDown();
	if (down & KEY_B)
		return true;
	if (!rt || !rt->prog_can_cancel)
		return false;
	bool armed = ui_touch_armed(&rt->touch_armed, (hidKeysHeld() & KEY_TOUCH) != 0);
	return armed && (down & KEY_TOUCH) && (r15_progress_touch(down) & KEY_B) != 0;
}

// The card on screen shows Cancel only while the work can still be stopped.
void bb_forwarder_media_cancelable(bool on)
{
	if (rt && rt->prog_title && rt->prog_can_cancel != on)
		bb_forwarder_media_progress(rt->prog_title, rt->prog_message, on);
}

static bool progress_cancel_pressed(void)
{
	if (!aptMainLoop() || aptShouldClose())
		return true;
	if (!rt || !rt->prog_can_cancel)
		return false;
	return bb_forwarder_media_cancel_scan();
}

static bool http_stop_cb(void *ud)
{
	(void)ud;
	return progress_cancel_pressed();
}

static int http_xfer_cb(void *ud, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un)
{
	(void)dt; (void)dn; (void)ut; (void)un;
	return http_stop_cb(ud) ? 1 : 0;
}

static uint8_t *http_get(const char *url, size_t max_bytes, size_t *out_len)
{
	if (!url || !out_len || !max_bytes || max_bytes > BB_FW_QR_IMG_MAX_BYTES)
		return NULL;
	*out_len = 0;
	CURL *c = curl_easy_init();
	if (!c) return NULL;
	struct curl_slist *resolve = NULL;
	bb_dns_result dres = BB_DNS_FAILED;
	if (!bb_dns_curl(c, url, NULL, 0, http_stop_cb, NULL, &resolve, &dres)) {
		curl_easy_cleanup(c);
		return NULL;
	}
	http_buf hb = { .max_bytes = max_bytes };
	bool set_ok =
		curl_easy_setopt(c, CURLOPT_URL, url) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https") == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_CAINFO, "romfs:/certs.pem") == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, http_write_cb) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_WRITEDATA, &hb) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L) == CURLE_OK &&
		curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, http_xfer_cb) == CURLE_OK;

	CURLcode rc = set_ok ? curl_easy_perform(c) : CURLE_FAILED_INIT;
	long code = 0;
	if (rc == CURLE_OK)
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
	bb_dns_curl_done(c, resolve, rc);
	curl_easy_cleanup(c);

	if (rc != CURLE_OK || code != 200 || hb.overflow || !hb.len) {
		free(hb.buf);
		return NULL;
	}
	*out_len = hb.len;
	return hb.buf;
}

// --- Short PCM16 clip preview playback (NDSP channel 5 / CSND channel 6) ---
enum { FW_NDSP_CH = 5, FW_CSND_CH = 6 };

static void preview_stop(void)
{
	if (!rt || !rt->aud_buf)
		return;
	if (rt->aud_csnd) {
		int chn = csnd_channel(FW_CSND_CH);
		if (chn >= 0) {
			CSND_SetPlayState(chn, 0);
			csndExecCmds(true);
		}
		rt->aud_csnd = false;
	} else if (rt->aud_ndsp) {
		ndspChnWaveBufClear(FW_NDSP_CH);
		ndspExit();
		rt->aud_ndsp = false;
	}
	linearFree(rt->aud_buf);
	rt->aud_buf = NULL;
}

static void preview_play(const int16_t *samples, unsigned frames, unsigned rate)
{
	if (!rt || !samples || !frames || !rate)
		return;
	preview_stop();
	size_t bytes = (size_t)frames * sizeof(int16_t);
	rt->aud_buf = linearAlloc(bytes);
	if (!rt->aud_buf)
		return;
	memcpy(rt->aud_buf, samples, bytes);

	if (csnd_channel(0) >= 0) {
		int csnd_ch = csnd_channel(FW_CSND_CH);
		if (csnd_ch < 0) {
			linearFree(rt->aud_buf);
			rt->aud_buf = NULL;
			return;
		}
		rt->aud_csnd = true;
		GSPGPU_FlushDataCache(rt->aud_buf, bytes);
		csnd_setup(csnd_ch, false, rate, 0.85f, 0.0f, rt->aud_buf, (u32)bytes);
		csndExecCmds(true);
	} else if (R_SUCCEEDED(ndspInit())) {
		rt->aud_ndsp = true;
		DSP_FlushDataCache(rt->aud_buf, bytes);
		ndspChnReset(FW_NDSP_CH);
		ndspChnSetInterp(FW_NDSP_CH, NDSP_INTERP_POLYPHASE);
		ndspChnSetRate(FW_NDSP_CH, (float)rate);
		ndspChnSetFormat(FW_NDSP_CH, NDSP_FORMAT_MONO_PCM16);
		float mix[12] = { 0.85f, 0.85f };
		ndspChnSetMix(FW_NDSP_CH, mix);
		memset(&rt->aud_wb, 0, sizeof(rt->aud_wb));
		rt->aud_wb.data_pcm16 = rt->aud_buf;
		rt->aud_wb.nsamples = frames;
		ndspChnWaveBufAdd(FW_NDSP_CH, &rt->aud_wb);
	} else {
		linearFree(rt->aud_buf);
		rt->aud_buf = NULL;
	}
}

// --- Disc fast-path forwarding via existing platform table ---
static int disc_open(const char *p) { return bb_forwarder_platform_3ds.ps1->open(p); }
static int disc_close(void) { return bb_forwarder_platform_3ds.ps1->close(); }
static int disc_tracks(unsigned char *t) { return bb_forwarder_platform_3ds.ps1->tracks(t); }
static int disc_td(int tr, unsigned char *m) { return bb_forwarder_platform_3ds.ps1->track_time(tr, m); }
static int disc_read(const unsigned char *m, void *b) { return bb_forwarder_platform_3ds.ps1->read_track(m, b); }
static bool disc_cancel(void)
{
	return progress_cancel_pressed();
}

// --- Game snapshot lookup (shared Continue/Postcard .thm + per-system adapter) ---
extern bool bb_forwarder_snapshot_adapter(const bb_system_t *, const char *, const char *, char *, size_t);

static bool reg_file(const char *path)
{
	struct stat st;
	return path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 12;
}

bool bb_forwarder_find_snapshot(const bb_system_t *sys, const char *path, const char *key,
	char *out, size_t cap)
{
	if (!sys || !out || !cap)
		return false;
	out[0] = '\0';
	if (bb_forwarder_snapshot_adapter(sys, path, key, out, cap))
		return true;
	if (!key || !key[0])
		return false;
	bbp_game g = { .system = sys->id, .key = key };
	char cand[512];
	if (bbp_path(cand, sizeof(cand), BBP_CONTINUE, &g, 0, ".thm") > 0 && reg_file(cand)) {
		snprintf(out, cap, "%s", cand);
		return true;
	}
	for (unsigned slot = 1; slot <= BB_SLOT_LAST; ++slot) {
		if (bbp_path(cand, sizeof(cand), BBP_POSTCARD, &g, slot, ".thm") > 0 && reg_file(cand)) {
			snprintf(out, cap, "%s", cand);
			return true;
		}
	}
	return false;
}

const bb_forwarder_media_platform bb_forwarder_media_platform_3ds = {
	.alloc = malloc,
	.dealloc = free,
	.format = snprintf,
	.apt_loop = aptMainLoop,
	.time_ms = osGetTime,
	.sfx = sfx_cb,
	.present_card = present_card,
	.present_progress = bb_forwarder_media_progress,
	.show_notice = show_notice,
	.ask_choice = ask_choice,
	.fopen_fn = fopen,
	.fseek_fn = fseek,
	.ftell_fn = ftell,
	.fread_fn = fread,
	.fclose_fn = fclose,
	.list_dir = list_dir,
	.decode_png = covers_png_decode,
	.cam_open = cam_open,
	.cam_capture = cam_capture,
	.cam_close = cam_close,
	.http_get = http_get,
	.preview_play = preview_play,
	.preview_stop = preview_stop,
	.disc_open = disc_open,
	.disc_close = disc_close,
	.disc_tracks = disc_tracks,
	.disc_track_time = disc_td,
	.disc_read_raw = disc_read,
	.disc_canceled = disc_cancel,
};
