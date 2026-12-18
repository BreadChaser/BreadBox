#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bb_forwarder_tx.h"

typedef enum {
	FW_SCREEN_SETUP = 0,
	FW_SCREEN_PICK_TOP,
	FW_SCREEN_PICK_ICON,
	FW_SCREEN_PICK_SOUND,
	FW_SCREEN_FILE_IMAGE,
	FW_SCREEN_FILE_WAV,
	FW_SCREEN_CAMERA,
	FW_SCREEN_QR_SCAN,
	FW_SCREEN_QR_CONFIRM,
	FW_SCREEN_INSTALLING,
	FW_SCREEN_NOTICE,
} fw_ui_screen;

typedef enum {
	FW_ART_DEFAULT = 0,
	FW_ART_SD,
	FW_ART_SNAPSHOT,
	FW_ART_CAMERA,
	FW_ART_QR,
} fw_art_source;

typedef enum {
	FW_SND_DEFAULT = 0,
	FW_SND_PULL,
	FW_SND_NONE,
	FW_SND_WAV,
	FW_SND_CLIP_0,
	FW_SND_CLIP_1,
	FW_SND_CLIP_2,
	FW_SND_CLIP_3,
} fw_sound_choice;

typedef enum {
	FW_EV_NONE = 0,
	FW_EV_UP,
	FW_EV_DOWN,
	FW_EV_ACCEPT,
	FW_EV_BACK,
	FW_EV_PREVIEW,
} fw_ui_event;

typedef enum {
	FW_CMD_NONE = 0,
	FW_CMD_CLOSE,
	FW_CMD_LOAD_SNAPSHOT,
	FW_CMD_OPEN_FILE_BROWSER,
	FW_CMD_START_CAMERA,
	FW_CMD_START_QR,
	FW_CMD_DOWNLOAD_QR,
	FW_CMD_PULL_AUDIO,
	FW_CMD_PREVIEW_PLAY,
	FW_CMD_PREVIEW_STOP,
	FW_CMD_INSTALL,
} fw_ui_command;

typedef struct {
	fw_ui_screen screen;
	fw_ui_screen return_screen;
	bool already_installed;
	bool homebrew;
	bool has_snapshot;
	bool has_wav;
	bool target_is_icon; // true when picking/browsing for Bottom icon, false for Top screen

	fw_art_source top_source;
	fw_art_source icon_source;
	fw_sound_choice sound_choice;

	unsigned pulled_count;
	unsigned pulled_ms[4];
	unsigned wav_ms;
	bool previewing;

	int sel_setup;
	int sel_art;
	int sel_sound;

	// Active notice dialog fields (exact DESIGN-R4 copy).
	const char *notice_title;
	const char *notice_body;
	const char *notice_button;
	bool notice_exits;

	// Pending QR host for confirmation screen.
	char qr_host[128];
} fw_ui_model;

void fw_ui_init(fw_ui_model *m, bool already_installed, bool homebrew, bool has_snapshot);

const char *fw_ui_screen_title(const fw_ui_model *m);
int fw_ui_row_count(const fw_ui_model *m);
const char *fw_ui_row_label(const fw_ui_model *m, int row, char *buf, size_t cap);
const char *fw_ui_row_value(const fw_ui_model *m, int row, char *buf, size_t cap);
bool fw_ui_row_checked(const fw_ui_model *m, int row);
bool fw_ui_row_dim(const fw_ui_model *m, int row);

// Apply one navigation/action event; returns command for caller to execute (or FW_CMD_NONE).
int fw_ui_preview_row(const fw_ui_model *m);
fw_ui_command fw_ui_handle(fw_ui_model *m, fw_ui_event ev);

// Notify model of external operation completion/errors.
void fw_ui_on_art_picked(fw_ui_model *m, fw_art_source src);
void fw_ui_on_art_failed(fw_ui_model *m);
void fw_ui_on_camera_unavailable(fw_ui_model *m);
void fw_ui_on_qr_scanned(fw_ui_model *m, bool valid_url, const char *host);
void fw_ui_on_qr_download_failed(fw_ui_model *m);
void fw_ui_on_wav_loaded(fw_ui_model *m, unsigned duration_ms);
void fw_ui_on_wav_failed(fw_ui_model *m);
void fw_ui_on_audio_pulled(fw_ui_model *m, unsigned clip_count, const unsigned clip_ms[4], bool canceled);
void fw_ui_on_install_result(fw_ui_model *m, bb_forwarder_result result);
