#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bb_forwarder_media_overlay.h"
#include "fw_media_context.h"
#include "fw_ui_model.h"

const bb_forwarder_media_platform *bb_fw_media_io;
bb_fw_step_action fw_ui_run_step(bb_fw_ui_session *s);
void fw_ui_free_session(bb_fw_ui_session *s);

enum {
	MOCK_KEY_A = 1u << 0,
	MOCK_KEY_X = 1u << 10,
	MOCK_KEY_B = 1u << 1,
};

typedef struct {
	const char *expect_title;
	int set_sel; // -1 = leave *sel unchanged
	uint32_t return_key;
	int expect_sel; // -1 = ignore
	int expect_preview; // -1 = ignore, 0 = expect NULL, 1 = expect non-NULL
	int expect_reset_scroll; // -1 = ignore, 0 = false, 1 = true
} mock_step;

static const mock_step *steps;
static unsigned step_idx, step_count;
static bool cam_is_open;
static unsigned cam_opens, cam_closes;
static bb_fw_dir_filter last_dir_filter;
static unsigned dir_calls;

static bool mock_apt_loop(void) { return step_idx < step_count; }
static uint64_t now;
static unsigned plays, stops;
static const char *play_bar;
static uint64_t mock_time(void) { return now; }
static void mock_play(const int16_t *samples, unsigned frames, unsigned rate)
{
	assert(samples && frames && rate);
	++plays;
}
static void mock_stop(void) { ++stops; }
static void mock_sfx(int ev) { (void)ev; }
static void mock_progress(const char *t, const char *m, bool c) { (void)t; (void)m; (void)c; }
static void mock_notice(const char *t, const char *b, const char *btn) { (void)t; (void)b; (void)btn; }
static bool mock_choice(const char *t, const char *b, const char *y, const char *n)
{
	(void)t; (void)b; (void)y; (void)n;
	return false;
}

static uint32_t mock_present_card(const char *title, const char *eyebrow, const char *notice,
	const bb_fw_card_row *rows, int nrows, int *sel,
	const bb_fw_button *bar, int nbar,
	const uint16_t *preview_rgb565, unsigned pw, unsigned ph, bool camera_guide,
	bool reset_scroll)
{
	(void)eyebrow; (void)notice; (void)rows; (void)nrows; (void)bar; (void)nbar;
	(void)pw; (void)ph; (void)camera_guide;
	assert(step_idx < step_count);
	if (play_bar) {
		bool shown = play_bar[step_idx] == 'X';
		assert(nbar == (shown ? 3 : 2));
		assert(bar[0].key == MOCK_KEY_B && bar[nbar - 1].key == MOCK_KEY_A);
		if (shown) {
			assert(bar[1].key == MOCK_KEY_X && bar[1].icon == 8);
			assert(strcmp(bar[1].label, "Play") == 0);
		}
		if (step_idx == 5) now += 4000;
	}
	const mock_step *st = &steps[step_idx++];
	if (st->expect_title)
		assert(strcmp(title, st->expect_title) == 0);
	if (st->expect_sel >= 0)
		assert(*sel == st->expect_sel);
	if (st->expect_preview == 0)
		assert(preview_rgb565 == NULL);
	else if (st->expect_preview == 1)
		assert(preview_rgb565 != NULL);
	if (st->expect_reset_scroll == 0)
		assert(!reset_scroll);
	else if (st->expect_reset_scroll == 1)
		assert(reset_scroll);
	if (st->set_sel >= 0)
		*sel = st->set_sel;
	return st->return_key;
}

static int mock_list_dir(const char *dir, bb_fw_dir_entry *out, int cap, bb_fw_dir_filter filter)
{
	last_dir_filter = filter;
	++dir_calls;
	if (cap < 1) return 0;
	if (strcmp(dir, "sdmc:/") == 0) {
		strcpy(out[0].name, "DCIM");
		out[0].is_dir = true;
		return 1;
	}
	return 0;
}

static bool mock_cam_open(unsigned *w, unsigned *h)
{
	assert(!cam_is_open);
	cam_is_open = true;
	++cam_opens;
	*w = 320;
	*h = 240;
	return true;
}

static bool mock_cam_capture(uint16_t *rgb565_out, unsigned w, unsigned h)
{
	assert(cam_is_open);
	memset(rgb565_out, 0xaa, (size_t)w * h * sizeof(uint16_t));
	return true;
}

static void mock_cam_close(void)
{
	if (cam_is_open) {
		cam_is_open = false;
		++cam_closes;
	}
}

static const bb_forwarder_media_platform mock_io = {
	.alloc = malloc,
	.dealloc = free,
	.format = snprintf,
	.apt_loop = mock_apt_loop,
	.time_ms = mock_time,
	.preview_play = mock_play,
	.preview_stop = mock_stop,
	.sfx = mock_sfx,
	.present_card = mock_present_card,
	.present_progress = mock_progress,
	.show_notice = mock_notice,
	.ask_choice = mock_choice,
	.fopen_fn = fopen,
	.fseek_fn = fseek,
	.ftell_fn = ftell,
	.fread_fn = fread,
	.fclose_fn = fclose,
	.list_dir = mock_list_dir,
	.cam_open = mock_cam_open,
	.cam_capture = mock_cam_capture,
	.cam_close = mock_cam_close,
};

int main(void)
{
	bb_fw_media_io = &mock_io;
	bb_fw_ui_session s = {0};
	strcpy(s.system_id, "ps1");
	strcpy(s.title, "Test Game");
	s.has_snapshot = false;

	// Script exercises:
	// 1. Setup -> Top screen -> Take photo (row 3 when has_snapshot=false -> wait: row 0=Default,1=Snapshot(dim),2=SD,3=Take photo).
	// 2. Camera live -> A freezes -> move sel=1 ("Retake"), verify next frame preserves sel==1 -> A unfreezes (sel resets to 0).
	// 3. Camera live -> A freezes -> verify sel==0 ("Use photo") -> A captures photo & returns to Setup with preview != NULL!
	// 4. Setup (preview != NULL) -> Top screen -> select row 0 (Default) -> back on Setup verify preview == NULL!
	// 5. Setup -> Top screen -> SD card (row 2) -> verify list_dir received BB_FW_DIR_IMAGES & reset_scroll==1 on open and dir enter!
	static const mock_step script[] = {
		{ "Home Menu shortcut", 0, MOCK_KEY_A, 0,  0, 1 },
		{ "Top screen",         3, MOCK_KEY_A, 0,  0, 1 }, // row 3 = Take photo
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // live -> freeze
		{ "Take photo",         1, 0,          0,  1, 1 }, // frozen, move cursor to row 1 (Retake)
		{ "Take photo",        -1, MOCK_KEY_A, 1,  1, 0 }, // frozen, sel==1 preserved -> press A (Retake!)
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // live again, sel reset to 0 -> freeze
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // frozen, sel==0 -> press A (Use photo!)
		{ "Home Menu shortcut", 0, MOCK_KEY_A, 0,  1, 1 }, // custom preview active -> re-open Top screen
		{ "Top screen",         0, MOCK_KEY_A, 3,  1, 1 }, // choose Default (row 0)
		{ "Home Menu shortcut", 0, MOCK_KEY_A, 0,  0, 1 }, // custom preview CLEARED! Re-open Top screen
		{ "Top screen",         1, MOCK_KEY_A, 0,  0, 1 }, // choose SD picture (row 1)
		{ "SD picture",         0, MOCK_KEY_A, 0,  0, 1 }, // enter DCIM/ subdir
		{ "SD picture",        -1, MOCK_KEY_B, 0,  0, 1 }, // inside DCIM/, scroll reset to 1 -> Back
		{ "Top screen",        -1, MOCK_KEY_B, 1,  0, 0 }, // back to Setup (note: prev_screen was PICK_TOP!)
		{ "Home Menu shortcut",-1, MOCK_KEY_B, 0,  0, 1 }, // exit
	};

	steps = script;
	step_count = (unsigned)(sizeof(script) / sizeof(script[0]));
	step_idx = 0;

	assert(fw_ui_run_step(&s) == BB_FW_STEP_EXIT);
	assert(step_idx == step_count);
	assert(!cam_is_open && cam_opens == 1 && cam_closes == 1);
	assert(!s.top_custom);
	assert(last_dir_filter == BB_FW_DIR_IMAGES && dir_calls == 2);
	fw_ui_free_session(&s);

	fw_ui_model model;
	fw_ui_init(&model, false, false, false);
	model.sel_setup = 2;
	unsigned lengths[4] = {3000};
	fw_ui_on_audio_pulled(&model, 1, lengths, false);
	model.has_wav = true;
	int16_t pcm[1] = {100};
	bb_fw_clip clip = { .samples = pcm, .rate = 16000, .frames = 16000 };
	s = (bb_fw_ui_session){ .ui_state = &model, .wav_clip = clip };
	s.pulled_clips.count = 1;
	s.pulled_clips.clips[0] = clip;
	const mock_step sound[] = {
		{ "Sound", -1, MOCK_KEY_X, 4, 0, 1 },
		{ "Sound", -1, MOCK_KEY_X, 4, 0, 0 },
		{ "Sound", -1, MOCK_KEY_A, 4, 0, 0 },
		{ "Home Menu shortcut", -1, MOCK_KEY_X, 2, 0, 1 },
		{ NULL, -1, 0, 2, 0, 0 },
		{ NULL, -1, MOCK_KEY_X, 2, 0, 0 },
		{ NULL, -1, MOCK_KEY_A, 2, 0, 0 },
		{ "Sound", 3, 0, 4, 0, 1 },
		{ NULL, 2, 0, 3, 0, 0 },
		{ NULL, 1, 0, 2, 0, 0 },
		{ NULL, 0, 0, 1, 0, 0 },
		{ NULL, -1, MOCK_KEY_B, 0, 0, 0 },
		{ NULL, 1, 0, 2, 0, 1 },
		{ NULL, -1, MOCK_KEY_B, 1, 0, 0 },
	};
	play_bar = "XXXXXXXXX---X-";
	steps = sound;
	step_idx = stops = 0;
	step_count = sizeof(sound) / sizeof(sound[0]);
	assert(fw_ui_run_step(&s) == BB_FW_STEP_EXIT);
	assert(step_idx == step_count && plays == 3 && stops == 5);
	fw_ui_on_wav_loaded(&model, 2200);
	model.sel_setup = 2;
	assert(fw_ui_preview_row(&model) == 3);

	// Back-to-back camera capture: Top screen -> Take photo -> Use photo -> Bottom icon -> Take photo -> Use photo.
	// Verifies camera closes cleanly between captures and both custom arts populate.
	bb_fw_ui_session cam2 = {0};
	strcpy(cam2.system_id, "nes");
	strcpy(cam2.title, "Adventure Island");
	cam2.has_snapshot = false;
	play_bar = NULL;
	cam_opens = cam_closes = 0;
	cam_is_open = false;
	static const mock_step back_to_back[] = {
		{ "Home Menu shortcut", 0, MOCK_KEY_A, 0,  0, 1 }, // open Top screen
		{ "Top screen",         3, MOCK_KEY_A, 0,  0, 1 }, // Take photo #1
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // freeze #1
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // Use photo #1 -> Setup
		{ "Home Menu shortcut", 1, MOCK_KEY_A, 0,  1, 1 }, // move to row 1 (Bottom icon) and open
		{ "Bottom icon",        3, MOCK_KEY_A, 0,  0, 1 }, // Take photo #2 (immediate reopen)
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // freeze #2
		{ "Take photo",        -1, MOCK_KEY_A, 0,  1, 1 }, // Use photo #2 -> Setup
		{ "Home Menu shortcut",-1, MOCK_KEY_B, 1,  1, 1 }, // icon preview active -> exit
	};
	steps = back_to_back;
	step_count = (unsigned)(sizeof(back_to_back) / sizeof(back_to_back[0]));
	step_idx = 0;
	assert(fw_ui_run_step(&cam2) == BB_FW_STEP_EXIT);
	assert(step_idx == step_count);
	assert(!cam_is_open && cam_opens == 2 && cam_closes == 2);
	assert(cam2.top_custom && cam2.top_pixels != NULL);
	assert(cam2.icon_custom && cam2.icon_pixels != NULL);
	fw_ui_free_session(&cam2);

	printf("forwarder UI screen regression tests (camera sel, back-to-back photos, default preview clear, SD filter/scroll) PASS\n");
	return 0;
}
