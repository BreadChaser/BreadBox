#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "bb_forwarder_media.h"
#include "bb_forwarder_tx.h"
#include "menu_overlay.h"

struct bb_system;

enum { BB_FORWARDER_MEDIA_ABI = 2 };

typedef enum {
	BB_FW_MEDIA_OP_UI_STEP = 1,
	BB_FW_MEDIA_OP_FREE_SESSION = 2,
} bb_fw_media_op;

typedef enum {
	BB_FW_STEP_EXIT = 0,
	BB_FW_STEP_INSTALL = 1,
	BB_FW_STEP_TURBO_AUDIO = 2,
} bb_fw_step_action;

typedef enum {
	BB_FW_DIR_ALL = 0,
	BB_FW_DIR_IMAGES = 1,
	BB_FW_DIR_WAV = 2,
} bb_fw_dir_filter;

// Directory entry handed from app to overlay file browser.
typedef struct {
	char name[128];
	bool is_dir;
} bb_fw_dir_entry;

// Card row descriptor (mirrors ui_card_row_t without pulling 3DS GPU headers into host builds).
typedef struct {
	const char *label;
	const char *value;
	uint8_t icon;
	uint8_t tone;
	bool dim;
	bool checked;
} bb_fw_card_row;

// Action button descriptor (mirrors ui_button_t).
typedef struct {
	uint32_t key;
	const char *label;
	uint8_t icon;
} bb_fw_button;

// Persistent heap-allocated session shared between app bridge and overlay across steps.
typedef struct {
	const struct bb_system *system;
	int row;
	char system_id[16];
	char title[96];
	char game_path[512];
	char game_key[256];
	int cover_id;
	bool has_disc_audio;
	bool homebrew;
	bool already_installed;
	bool has_snapshot;
	char snapshot_path[512];

	// Draft art buffers (owned by session, freed on exit).
	uint16_t *top_pixels;
	unsigned top_w, top_h;
	bool top_custom;
	uint16_t *icon_pixels; // 48x48 RGB565 when icon_custom is true
	bool icon_custom;

	// Draft sound clips (owned by session, freed on exit).
	bb_fw_clip_set pulled_clips;
	bb_fw_clip wav_clip;
	bb_forwarder_sound sound_mode;
	int selected_clip; // -1 = wav_clip, 0..3 = pulled_clips[i]
	int16_t *turbo_pcm;
	unsigned turbo_frames;
	unsigned turbo_rate;
	bool turbo_attempted;
	bool turbo_canceled;

	// Result of the last install attempt (set by bridge before re-entering overlay).
	bool have_install_result;
	bb_forwarder_result install_result;

	// Opaque UI model state blob owned by overlay (sized in fw_ui_model.h).
	void *ui_state;
} bb_fw_ui_session;

typedef struct {
	bb_fw_media_op op;
	bb_fw_ui_session *session;
} bb_fw_media_request;

// Hardware & UI import table supplied by platform/3ds/bb_forwarder_media_3ds.c.
typedef struct {
	// Memory & formatting
	void *(*alloc)(size_t);
	void (*dealloc)(void *);
	int (*format)(char *, size_t, const char *, ...);

	// Lifecycle & input
	bool (*apt_loop)(void);
	uint64_t (*time_ms)(void);
	void (*sfx)(int event);

	// Shared 3-look card UI presentation (Notebook, PSX3D, Simple)
	// Draws top preview (optional RGB565 frame) + bottom ruled card + button bar, returns gated keys.
	uint32_t (*present_card)(const char *title, const char *eyebrow, const char *notice,
		const bb_fw_card_row *rows, int nrows, int *sel,
		const bb_fw_button *bar, int nbar,
		const uint16_t *preview_rgb565, unsigned pw, unsigned ph, bool camera_guide,
		bool reset_scroll);
	void (*present_progress)(const char *title, const char *message, bool can_cancel);
	void (*show_notice)(const char *title, const char *body, const char *button_label);
	bool (*ask_choice)(const char *title, const char *body, const char *yes_label, const char *no_label);

	// File I/O & directory listing
	FILE *(*fopen_fn)(const char *, const char *);
	int (*fseek_fn)(FILE *, long, int);
	long (*ftell_fn)(FILE *);
	size_t (*fread_fn)(void *, size_t, size_t, FILE *);
	int (*fclose_fn)(FILE *);
	int (*list_dir)(const char *dir, bb_fw_dir_entry *out, int cap, bb_fw_dir_filter filter);

	// PNG decode via app's existing streaming libpng decoder (covers_png_decode)
	uint32_t *(*decode_png)(const void *data, size_t len, const char *file, int max, int *ow, int *oh);

	// 3DS Camera (only initialized while camera/QR screen is open!)
	bool (*cam_open)(unsigned *w, unsigned *h);
	bool (*cam_capture)(uint16_t *rgb565_out, unsigned w, unsigned h);
	void (*cam_close)(void);

	// Bounded HTTP/HTTPS image download (bb_dns + libcurl, 2 MiB cap, B cancel)
	uint8_t *(*http_get)(const char *url, size_t max_bytes, size_t *out_len);

	// Short audio preview playback (mono PCM16 @ 22050/16000 Hz)
	void (*preview_play)(const int16_t *samples, unsigned frames, unsigned rate);
	void (*preview_stop)(void);

	// Disc fast-path audio I/O (borrowed only while no game is running)
	int (*disc_open)(const char *path);
	int (*disc_close)(void);
	int (*disc_tracks)(unsigned char *tn);
	int (*disc_track_time)(int track, unsigned char *msf);
	int (*disc_read_raw)(const unsigned char *msf, void *raw2352);
	bool (*disc_canceled)(void);
} bb_forwarder_media_platform;

#ifdef __arm__
_Static_assert(sizeof(bb_forwarder_media_platform) == 116u, "ARM32 forwarder_media overlay import table size");
#endif

extern const bb_forwarder_media_platform bb_forwarder_media_platform_3ds;

unsigned bb_forwarder_media_entry(const bb_overlay_imports *imports, void *arg);
