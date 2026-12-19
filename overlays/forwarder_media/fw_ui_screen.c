#include <string.h>

#include "bb_forwarder_media_overlay.h"
#include "fw_clip.h"
#include "fw_jpeg.h"
#include "fw_media_context.h"
#include "fw_ps1_audio.h"
#include "fw_qr.h"
#include "fw_snapshot.h"
#include "fw_ui_model.h"
#include "fw_wav.h"

#define IO (bb_fw_media_io)

enum {
	FW_KEY_A = 1u << 0,
	FW_KEY_B = 1u << 1,
	FW_KEY_X = 1u << 10,

	FW_ICON_NONE = 0,
	FW_ICON_FOLDER = 6,
	FW_ICON_BACK = 7,
	FW_ICON_PLAY = 8,
	FW_ICON_CHECK = 9,
	FW_ICON_OPEN = 17,

	FW_SFX_MOVE = 0,
	FW_SFX_SELECT = 1,
	FW_SFX_BACK = 2,
	FW_SFX_ERROR = 16,

	FW_DIR_CAP = 128,
};

static bool has_ext(const char *name, const char *ext)
{
	size_t nl = strlen(name), el = strlen(ext);
	if (nl <= el) return false;
	const char *p = name + nl - el;
	for (size_t i = 0; i < el; ++i) {
		char a = p[i], b = ext[i];
		if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
		if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
		if (a != b) return false;
	}
	return true;
}

static bool is_image_name(const char *name)
{
	return has_ext(name, ".png") || has_ext(name, ".jpg") || has_ext(name, ".jpeg");
}

static uint8_t *read_file_bounded(const char *path, size_t max_bytes, size_t *out_len)
{
	FILE *f = IO->fopen_fn(path, "rb");
	if (!f) return NULL;
	uint8_t *buf = NULL;
	if (!IO->fseek_fn(f, 0, SEEK_END)) {
		long sz = IO->ftell_fn(f);
		if (sz > 0 && (size_t)sz <= max_bytes && !IO->fseek_fn(f, 0, SEEK_SET)) {
			buf = IO->alloc((size_t)sz);
			if (buf && IO->fread_fn(buf, 1, (size_t)sz, f) == (size_t)sz) {
				*out_len = (size_t)sz;
			} else {
				IO->dealloc(buf);
				buf = NULL;
			}
		}
	}
	IO->fclose_fn(f);
	return buf;
}

static bool apply_rgb565_art(bb_fw_ui_session *s, bool for_icon,
	const uint16_t *px, unsigned w, unsigned h)
{
	if (!px || !w || !h)
		return false;
	if (for_icon) {
		uint16_t *icon = s->icon_pixels ? s->icon_pixels : IO->alloc(BB_FORWARDER_ICON_PIXELS * sizeof(uint16_t));
		if (!icon || !fw_rgb565_to_icon(px, w, h, icon, true)) {
			if (!s->icon_pixels) IO->dealloc(icon);
			return false;
		}
		s->icon_pixels = icon;
		s->icon_custom = true;
		return true;
	}
	uint16_t *copy = IO->alloc((size_t)w * h * sizeof(uint16_t));
	if (!copy)
		return false;
	memcpy(copy, px, (size_t)w * h * sizeof(uint16_t));
	IO->dealloc(s->top_pixels);
	s->top_pixels = copy;
	s->top_w = w;
	s->top_h = h;
	s->top_custom = true;
	return true;
}

static bool decode_image_bytes(const uint8_t *data, size_t len, unsigned max_dim,
	uint16_t **out_px, unsigned *out_w, unsigned *out_h)
{
	if (!data || len < 8)
		return false;
	static const uint8_t png_sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
	if (!memcmp(data, png_sig, 8)) {
		int ow = 0, oh = 0;
		uint32_t *rgba = IO->decode_png(data, len, NULL, (int)max_dim, &ow, &oh);
		if (!rgba || ow <= 0 || oh <= 0) {
			IO->dealloc(rgba);
			return false;
		}
		uint16_t *rgb = IO->alloc((size_t)ow * (size_t)oh * sizeof(uint16_t));
		if (!rgb) {
			IO->dealloc(rgba);
			return false;
		}
		fw_rgba_u32_to_rgb565(rgba, rgb, (unsigned)ow * (unsigned)oh);
		IO->dealloc(rgba);
		*out_px = rgb;
		*out_w = (unsigned)ow;
		*out_h = (unsigned)oh;
		return true;
	}
	if (data[0] == 0xff && data[1] == 0xd8)
		return fw_jpeg_decode_rgb565(data, len, max_dim, IO->alloc, IO->dealloc, out_px, out_w, out_h);
	return false;
}

static bool load_image_file(bb_fw_ui_session *s, const char *path, bool for_icon)
{
	size_t len = 0;
	uint8_t *raw = read_file_bounded(path, BB_FW_IMG_MAX_BYTES, &len);
	if (!raw) return false;
	uint16_t *px = NULL;
	unsigned w = 0, h = 0;
	bool ok = decode_image_bytes(raw, len, for_icon ? BB_FW_ICON_DIM : BB_FW_ART_DIM, &px, &w, &h);
	IO->dealloc(raw);
	if (!ok) return false;
	ok = apply_rgb565_art(s, for_icon, px, w, h);
	IO->dealloc(px);
	return ok;
}

static bool load_snapshot_art(bb_fw_ui_session *s, bool for_icon)
{
	if (!s->has_snapshot || !s->snapshot_path[0])
		return false;
	size_t len = 0;
	uint8_t *raw = read_file_bounded(s->snapshot_path, 256u * 1024u, &len);
	if (!raw) return false;
	uint16_t *px = NULL;
	unsigned w = 0, h = 0;
	bool ok = fw_snapshot_decode(raw, len, for_icon ? BB_FW_ICON_DIM : BB_FW_ART_DIM, IO->alloc, &px, &w, &h);
	IO->dealloc(raw);
	if (!ok) return false;
	ok = apply_rgb565_art(s, for_icon, px, w, h);
	IO->dealloc(px);
	return ok;
}

typedef struct {
	FILE *f;
} file_wav_ctx;

static size_t fwav_read(void *ctx, void *dst, size_t n)
{
	return IO->fread_fn(dst, 1, n, ((file_wav_ctx *)ctx)->f);
}

static bool fwav_seek(void *ctx, size_t off)
{
	return IO->fseek_fn(((file_wav_ctx *)ctx)->f, (long)off, SEEK_SET) == 0;
}

static bool load_wav_file(bb_fw_ui_session *s, const char *path, unsigned *ms_out)
{
	FILE *f = IO->fopen_fn(path, "rb");
	if (!f) return false;
	bool ok = false;
	if (!IO->fseek_fn(f, 0, SEEK_END)) {
		long sz = IO->ftell_fn(f);
		if (sz >= 44 && (size_t)sz <= BB_FW_WAV_MAX_BYTES) {
			file_wav_ctx ctx = { f };
			fw_wav_reader r = { &ctx, fwav_read, fwav_seek, (size_t)sz };
			bb_fw_clip clip = {0};
			if (fw_wav_load_stream(&r, BB_FW_CLIP_RATE, IO->alloc, IO->dealloc, &clip)) {
				IO->dealloc(s->wav_clip.samples);
				s->wav_clip = clip;
				*ms_out = (clip.frames * 1000u) / clip.rate;
				ok = true;
			}
		}
	}
	IO->fclose_fn(f);
	return ok;
}

// --- Disc fast-path audio extraction adapter ---
static int disc_io_tracks(void *ctx, uint8_t tn[2]) { (void)ctx; return IO->disc_tracks(tn); }
static int disc_io_td(void *ctx, int tr, uint8_t msf[3]) { (void)ctx; return IO->disc_track_time(tr, msf); }
static bool disc_io_read(void *ctx, uint32_t lba, uint8_t raw[2352])
{
	(void)ctx;
	lba += 150u;
	uint8_t msf[3] = { (uint8_t)(lba / 4500u), (uint8_t)(lba / 75u % 60u), (uint8_t)(lba % 75u) };
	return IO->disc_read_raw(msf, raw) == 0;
}
static bool disc_io_canceled(void *ctx) { (void)ctx; return IO->disc_canceled && IO->disc_canceled(); }

static bool try_disc_fast_audio(bb_fw_ui_session *s)
{
	if (!s->has_disc_audio || !IO->disc_open || !IO->disc_read_raw)
		return false;
	IO->present_progress("Pulling sound from game", s->title, true);
	if (IO->disc_open(s->game_path) != 0)
		return false;
	fw_ps1_disc_io dio = { NULL, disc_io_tracks, disc_io_td, disc_io_read, disc_io_canceled };
	bb_fw_clip_set set = {0};
	unsigned n = fw_ps1_extract_audio(&dio, BB_FW_CLIP_RATE, 3, IO->alloc, IO->dealloc, &set);
	IO->disc_close();
	if (set.canceled) {
		fw_clip_set_free(&set, IO->dealloc);
		s->turbo_canceled = true;
		return true; // Do not fall back to turbo boot if player pressed B!
	}
	if (n > 0) {
		fw_clip_set_free(&s->pulled_clips, IO->dealloc);
		s->pulled_clips = set;
		return true;
	}
	fw_clip_set_free(&set, IO->dealloc);
	return false;
}

// --- SD file browser (PNG/JPG or WAV) ---
static bool run_file_browser(bb_fw_ui_session *s, fw_ui_model *m, bool wav_mode)
{
	char dir[512];
	IO->format(dir, sizeof(dir), "sdmc:/");
	bb_fw_dir_entry *all = IO->alloc(FW_DIR_CAP * sizeof(*all));
	bb_fw_card_row *rows = IO->alloc((FW_DIR_CAP + 1) * sizeof(*rows));
	if (!all || !rows) {
		IO->dealloc(all);
		IO->dealloc(rows);
		return false;
	}

	bool picked = false;
	bool reload = true;
	bool reset_scroll = true;
	int nentries = 0, sel = 0;
	bool has_parent = false;
	const bb_fw_button bar[2] = {
		{ FW_KEY_B, "Back", FW_ICON_BACK },
		{ FW_KEY_A, "Choose", FW_ICON_OPEN },
	};

	while (IO->apt_loop()) {
		if (reload) {
			has_parent = strcmp(dir, "sdmc:/") != 0;
			int raw_n = IO->list_dir(dir, all, FW_DIR_CAP, wav_mode ? BB_FW_DIR_WAV : BB_FW_DIR_IMAGES);
			nentries = 0;
			if (has_parent) {
				rows[nentries++] = (bb_fw_card_row){ "..", "Up", FW_ICON_FOLDER, 0, false, false };
			}
			// Filter to folders + matching extensions.
			int kept = 0;
			for (int i = 0; i < raw_n; ++i) {
				if (all[i].is_dir || (wav_mode ? has_ext(all[i].name, ".wav") : is_image_name(all[i].name))) {
					if (kept != i) all[kept] = all[i];
					rows[nentries++] = (bb_fw_card_row){
						all[kept].name, all[kept].is_dir ? ">" : "",
						all[kept].is_dir ? FW_ICON_FOLDER : FW_ICON_NONE, 0, false, false
					};
					++kept;
				}
			}
			sel = 0;
			reload = false;
			reset_scroll = true;
		}
		const char *notice = nentries == (has_parent ? 1 : 0)
			? (wav_mode ? "No .wav files in this folder" : "No PNG or JPG files in this folder")
			: NULL;
		uint32_t k = IO->present_card(wav_mode ? "SD audio" : "SD picture", dir, notice,
			rows, nentries, &sel, bar, 2, NULL, 0, 0, false, reset_scroll);
		reset_scroll = false;
		if (k & FW_KEY_B) {
			IO->sfx(FW_SFX_BACK);
			break;
		}
		if ((k & FW_KEY_A) && nentries > 0) {
			if (has_parent && sel == 0) {
				size_t len = strlen(dir);
				if (len > 6 && dir[len - 1] == '/') dir[--len] = '\0';
				char *sl = strrchr(dir, '/');
				if (sl && sl > dir + 5) sl[1] = '\0';
				else IO->format(dir, sizeof(dir), "sdmc:/");
				reload = true;
				IO->sfx(FW_SFX_SELECT);
				continue;
			}
			const bb_fw_dir_entry *e = &all[sel - (has_parent ? 1 : 0)];
			char next[512];
			int n = IO->format(next, sizeof(next), "%s%s%s", dir, e->name, e->is_dir ? "/" : "");
			if (n < 0 || (size_t)n >= sizeof(next))
				continue;
			if (e->is_dir) {
				memcpy(dir, next, (size_t)n + 1);
				reload = true;
				IO->sfx(FW_SFX_SELECT);
			} else if (wav_mode) {
				unsigned ms = 0;
				if (load_wav_file(s, next, &ms)) {
					fw_ui_on_wav_loaded(m, ms);
					picked = true;
				} else {
					fw_ui_on_wav_failed(m);
				}
				break;
			} else {
				if (load_image_file(s, next, m->target_is_icon)) {
					fw_ui_on_art_picked(m, FW_ART_SD);
					picked = true;
				} else {
					fw_ui_on_art_failed(m);
				}
				break;
			}
		}
	}
	IO->dealloc(rows);
	IO->dealloc(all);
	if (!picked && m->screen != FW_SCREEN_NOTICE)
		m->screen = wav_mode ? FW_SCREEN_PICK_SOUND : (m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP);
	return picked;
}

// --- 3DS Camera photo capture & QR scanner (camera always shut down before return!) ---
static void run_camera_screen(bb_fw_ui_session *s, fw_ui_model *m, bool qr_mode)
{
	unsigned cw = 0, ch = 0;
	if (!IO->cam_open || !IO->cam_capture || !IO->cam_open(&cw, &ch) || !cw || !ch) {
		fw_ui_on_camera_unavailable(m);
		return;
	}
	uint16_t *frame = IO->alloc((size_t)cw * ch * sizeof(uint16_t));
	if (!frame) {
		IO->cam_close();
		fw_ui_on_camera_unavailable(m);
		return;
	}

	bool frozen = false;
	int sel = 0;
	bool reset_scroll = true;
	char qr_url[FW_QR_MAX_TEXT];
	char qr_host[FW_QR_MAX_HOST];
	bool qr_found = false;
	bool qr_valid = false;
	unsigned frame_tick = 0;

	while (IO->apt_loop()) {
		if (!frozen) {
			if (!IO->cam_capture(frame, cw, ch)) {
				IO->cam_close();
				IO->dealloc(frame);
				fw_ui_on_camera_unavailable(m);
				return;
			}
			if (qr_mode && (++frame_tick % 4u) == 0u) {
				char raw[FW_QR_MAX_TEXT];
				if (fw_qr_decode_rgb565(frame, cw, ch, IO->alloc, IO->dealloc, raw)) {
					qr_found = true;
					qr_valid = fw_qr_validate_url(raw, qr_url, qr_host);
					break;
				}
			}
		}
		const bb_fw_card_row rows_live[1] = {
			{ qr_mode ? "Point camera at image QR" : "Take photo", "", FW_ICON_NONE, 0, false, false },
		};
		const bb_fw_card_row rows_frozen[2] = {
			{ "Use photo", "", FW_ICON_CHECK, 0, false, false },
			{ "Retake", "", FW_ICON_BACK, 0, false, false },
		};
		const bb_fw_button bar_live[2] = {
			{ FW_KEY_B, "Back", FW_ICON_BACK },
			{ FW_KEY_A, qr_mode ? "Back" : "Take photo", qr_mode ? FW_ICON_BACK : FW_ICON_CHECK },
		};
		const bb_fw_button bar_frozen[2] = {
			{ FW_KEY_B, "Retake", FW_ICON_BACK },
			{ FW_KEY_A, "Use photo", FW_ICON_CHECK },
		};
		uint32_t k = IO->present_card(
			qr_mode ? "Scan image QR" : "Take photo", s->title, NULL,
			frozen ? rows_frozen : rows_live, frozen ? 2 : 1, &sel,
			frozen ? bar_frozen : bar_live, qr_mode ? 1 : 2,
			frame, cw, ch, true, reset_scroll);
		reset_scroll = false;
		if (k & FW_KEY_B) {
			if (frozen) {
				frozen = false;
				sel = 0;
				reset_scroll = true;
				IO->sfx(FW_SFX_BACK);
				continue;
			}
			IO->sfx(FW_SFX_BACK);
			m->screen = m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP;
			break;
		}
		if (!qr_mode && (k & FW_KEY_A)) {
			if (!frozen) {
				frozen = true;
				sel = 0;
				reset_scroll = true;
				IO->sfx(FW_SFX_SELECT);
			} else if (sel == 0) {
				// Center square crop from camera frame and resize to target art.
				unsigned side = cw < ch ? cw : ch;
				unsigned dim = m->target_is_icon ? BB_FW_ICON_DIM : BB_FW_ART_DIM;
				uint16_t *crop = IO->alloc((size_t)dim * dim * sizeof(uint16_t));
				unsigned ox = (cw - side) / 2u, oy = (ch - side) / 2u;
				if (crop) {
					for (unsigned y = 0; y < dim; ++y) {
						unsigned sy = oy + (2u * y + 1u) * side / (2u * dim);
						for (unsigned x = 0; x < dim; ++x) {
							unsigned sx = ox + (2u * x + 1u) * side / (2u * dim);
							crop[y * dim + x] = frame[sy * cw + sx];
						}
					}
					if (apply_rgb565_art(s, m->target_is_icon, crop, dim, dim))
						fw_ui_on_art_picked(m, FW_ART_CAMERA);
					else
						fw_ui_on_art_failed(m);
					IO->dealloc(crop);
				} else {
					fw_ui_on_art_failed(m);
				}
				break;
			} else {
				frozen = false;
				sel = 0;
				reset_scroll = true;
				IO->sfx(FW_SFX_BACK);
			}
		}
	}

	IO->cam_close();
	IO->dealloc(frame);

	if (qr_found) {
		fw_ui_on_qr_scanned(m, qr_valid, qr_valid ? qr_host : NULL);
		if (qr_valid) {
			char body[192];
			IO->format(body, sizeof(body), "Download picture from %s?", qr_host);
			if (IO->ask_choice("Download picture", body, "Download", "Cancel")) {
				IO->present_progress("Downloading picture", qr_host, true);
				size_t len = 0;
				uint8_t *bytes = IO->http_get ? IO->http_get(qr_url, BB_FW_QR_IMG_MAX_BYTES, &len) : NULL;
				uint16_t *px = NULL;
				unsigned pw = 0, ph = 0;
				bool ok = bytes && decode_image_bytes(bytes, len,
					m->target_is_icon ? BB_FW_ICON_DIM : BB_FW_ART_DIM, &px, &pw, &ph);
				IO->dealloc(bytes);
				if (ok && apply_rgb565_art(s, m->target_is_icon, px, pw, ph))
					fw_ui_on_art_picked(m, FW_ART_QR);
				else
					fw_ui_on_qr_download_failed(m);
				IO->dealloc(px);
			} else {
				m->screen = m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP;
			}
		}
	}
}

static void sync_session_sound(bb_fw_ui_session *s, const fw_ui_model *m)
{
	switch (m->sound_choice) {
	case FW_SND_DEFAULT:
		s->sound_mode = BB_FW_SOUND_DEFAULT;
		s->selected_clip = -1;
		break;
	case FW_SND_NONE:
		s->sound_mode = BB_FW_SOUND_NONE;
		s->selected_clip = -1;
		break;
	case FW_SND_WAV:
		s->sound_mode = s->wav_clip.samples ? BB_FW_SOUND_PCM16 : BB_FW_SOUND_DEFAULT;
		s->selected_clip = -1;
		break;
	case FW_SND_CLIP_0:
	case FW_SND_CLIP_1:
	case FW_SND_CLIP_2:
	case FW_SND_CLIP_3: {
		int idx = (int)(m->sound_choice - FW_SND_CLIP_0);
		if (idx >= 0 && (unsigned)idx < s->pulled_clips.count && s->pulled_clips.clips[idx].samples) {
			s->sound_mode = BB_FW_SOUND_PCM16;
			s->selected_clip = idx;
		} else {
			s->sound_mode = BB_FW_SOUND_DEFAULT;
			s->selected_clip = -1;
		}
		break;
	}
	default:
		s->sound_mode = BB_FW_SOUND_DEFAULT;
		break;
	}
}

static void sync_pulled_into_model(bb_fw_ui_session *s, fw_ui_model *m)
{
	unsigned ms[4] = {0};
	for (unsigned i = 0; i < s->pulled_clips.count && i < 4; ++i) {
		const bb_fw_clip *c = &s->pulled_clips.clips[i];
		ms[i] = c->rate ? (c->frames * 1000u) / c->rate : 0;
	}
	fw_ui_on_audio_pulled(m, s->pulled_clips.count, ms, s->turbo_canceled);
}

bb_fw_step_action fw_ui_run_step(bb_fw_ui_session *s)
{
	fw_ui_model *m = s->ui_state;
	if (!m) {
		m = IO->alloc(sizeof(*m));
		if (!m) return BB_FW_STEP_EXIT;
		fw_ui_init(m, s->already_installed, s->homebrew, s->has_snapshot);
		s->ui_state = m;
	}

	if (s->have_install_result) {
		s->have_install_result = false;
		fw_ui_on_install_result(m, s->install_result);
		s->already_installed = m->already_installed;
	} else if (s->turbo_attempted) {
		s->turbo_attempted = false;
		if (!s->turbo_canceled && s->turbo_pcm && s->turbo_frames && s->turbo_rate) {
			fw_clip_collector col;
			if (fw_clip_collector_init(&col, BB_FW_CLIP_RATE, 3, IO->alloc, IO->dealloc)) {
				fw_clip_collector_push(&col, s->turbo_pcm, s->turbo_frames, 1, s->turbo_rate);
				fw_clip_set_free(&s->pulled_clips, IO->dealloc);
				fw_clip_collector_finish(&col, &s->pulled_clips);
			}
		}
		IO->dealloc(s->turbo_pcm);
		s->turbo_pcm = NULL;
		s->turbo_frames = 0;
		s->turbo_rate = 0;
		sync_pulled_into_model(s, m);
		s->turbo_canceled = false;
	}

	uint64_t preview_end = 0;
	fw_ui_screen prev_screen = (fw_ui_screen)-1;
	while (IO->apt_loop()) {
		if (m->screen == FW_SCREEN_NOTICE) {
			if (IO->preview_stop) IO->preview_stop();
			IO->show_notice(m->notice_title, m->notice_body ? m->notice_body : s->title,
				m->notice_button ? m->notice_button : "OK");
			if (fw_ui_handle(m, FW_EV_ACCEPT) == FW_CMD_CLOSE)
				return BB_FW_STEP_EXIT;
			prev_screen = (fw_ui_screen)-1;
			continue;
		}

		int nrows = fw_ui_row_count(m);
		bb_fw_card_row rows[10];
		char labels[10][48], values[10][64];
		for (int i = 0; i < nrows && i < 10; ++i) {
			labels[i][0] = values[i][0] = '\0';
			const char *l = fw_ui_row_label(m, i, labels[i], sizeof(labels[i]));
			const char *v = fw_ui_row_value(m, i, values[i], sizeof(values[i]));
			bool chk = fw_ui_row_checked(m, i);
			rows[i] = (bb_fw_card_row){
				.label = l, .value = v,
				.icon = chk ? FW_ICON_CHECK : FW_ICON_NONE,
				.dim = fw_ui_row_dim(m, i), .checked = chk,
			};
		}

		int *sel = m->screen == FW_SCREEN_SETUP ? &m->sel_setup :
		           m->screen == FW_SCREEN_PICK_SOUND ? &m->sel_sound : &m->sel_art;
		int prev_sel = *sel;

		bb_fw_button bar[3];
		int nbar = 0;
		bar[nbar++] = (bb_fw_button){ FW_KEY_B, "Back", FW_ICON_BACK };
		int row = fw_ui_preview_row(m);
		const bb_fw_clip *clip = row == 3 ? &s->wav_clip :
			(row >= 4 && (unsigned)(row - 4) < s->pulled_clips.count ?
			 &s->pulled_clips.clips[row - 4] : NULL);
		bool playable = clip && clip->samples && clip->frames && clip->rate && IO->preview_play;
		if (playable)
			bar[nbar++] = (bb_fw_button){ FW_KEY_X, "Play", FW_ICON_PLAY };
		bar[nbar++] = (bb_fw_button){ FW_KEY_A, "Choose", FW_ICON_CHECK };

		if (m->top_source == FW_ART_DEFAULT) s->top_custom = false;
		if (m->icon_source == FW_ART_DEFAULT) s->icon_custom = false;

		const uint16_t *prev_px = NULL;
		unsigned pw = 0, ph = 0;
		if (m->screen == FW_SCREEN_PICK_ICON || (m->screen == FW_SCREEN_SETUP && *sel == 1)) {
			if (s->icon_custom && s->icon_pixels) {
				prev_px = s->icon_pixels;
				pw = ph = BB_FW_ICON_DIM;
			}
		} else if (s->top_custom && s->top_pixels) {
			prev_px = s->top_pixels;
			pw = s->top_w;
			ph = s->top_h;
		}

		bool reset_scroll = (prev_screen != m->screen);
		prev_screen = m->screen;
		uint32_t k = IO->present_card(fw_ui_screen_title(m), s->title, NULL,
			rows, nrows, sel, bar, nbar, prev_px, pw, ph, false, reset_scroll);
		if (m->previewing && (*sel != prev_sel || (k & FW_KEY_A) ||
		    IO->time_ms() >= preview_end)) {
			m->previewing = false;
			if (IO->preview_stop) IO->preview_stop();
		}

		fw_ui_event ev = FW_EV_NONE;
		if (k & FW_KEY_B) ev = FW_EV_BACK;
		else if ((k & FW_KEY_X) && playable && *sel == prev_sel) ev = FW_EV_PREVIEW;
		else if (k & FW_KEY_A) ev = FW_EV_ACCEPT;
		if (ev == FW_EV_NONE)
			continue;

		fw_ui_command cmd = fw_ui_handle(m, ev);
		if (cmd == FW_CMD_CLOSE) {
			if (IO->preview_stop) IO->preview_stop();
			return BB_FW_STEP_EXIT;
		}
		if (cmd == FW_CMD_PREVIEW_STOP) {
			if (IO->preview_stop) IO->preview_stop();
		} else if (cmd == FW_CMD_PREVIEW_PLAY) {
			IO->preview_play(clip->samples, clip->frames, clip->rate);
			preview_end = IO->time_ms() + clip->frames * 1000u / clip->rate;
		} else if (cmd == FW_CMD_LOAD_SNAPSHOT) {
			if (load_snapshot_art(s, m->target_is_icon))
				fw_ui_on_art_picked(m, FW_ART_SNAPSHOT);
			else
				fw_ui_on_art_failed(m);
		} else if (cmd == FW_CMD_OPEN_FILE_BROWSER) {
			run_file_browser(s, m, m->screen == FW_SCREEN_FILE_WAV);
		} else if (cmd == FW_CMD_START_CAMERA) {
			run_camera_screen(s, m, false);
		} else if (cmd == FW_CMD_START_QR) {
			run_camera_screen(s, m, true);
		} else if (cmd == FW_CMD_PULL_AUDIO) {
			if (IO->preview_stop) IO->preview_stop();
			s->turbo_canceled = false;
			if (try_disc_fast_audio(s)) {
				sync_pulled_into_model(s, m);
				s->turbo_canceled = false;
			} else {
				return BB_FW_STEP_TURBO_AUDIO;
			}
		} else if (cmd == FW_CMD_INSTALL) {
			if (IO->preview_stop) IO->preview_stop();
			if (m->top_source == FW_ART_DEFAULT) s->top_custom = false;
			if (m->icon_source == FW_ART_DEFAULT) s->icon_custom = false;
			sync_session_sound(s, m);
			return BB_FW_STEP_INSTALL;
		}
	}
	if (IO->preview_stop) IO->preview_stop();
	return BB_FW_STEP_EXIT;
}

void fw_ui_free_session(bb_fw_ui_session *s)
{
	if (!s) return;
	if (IO->preview_stop) IO->preview_stop();
	IO->dealloc(s->top_pixels);
	IO->dealloc(s->icon_pixels);
	fw_clip_set_free(&s->pulled_clips, IO->dealloc);
	IO->dealloc(s->wav_clip.samples);
	IO->dealloc(s->turbo_pcm);
	IO->dealloc(s->ui_state);
	memset(s, 0, sizeof(*s));
}
