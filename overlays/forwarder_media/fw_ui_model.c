#include <string.h>

#include "fw_media_context.h"
#include "fw_ui_model.h"

static const char *art_name(fw_art_source src, bool icon)
{
	switch (src) {
	case FW_ART_DEFAULT:  return icon ? "Front cover" : "Game box";
	case FW_ART_SD:       return "SD picture";
	case FW_ART_SNAPSHOT: return "Game snapshot";
	case FW_ART_CAMERA:   return "Camera photo";
	case FW_ART_QR:       return "QR picture";
	}
	return "";
}

static void format_seconds(unsigned ms, char *buf, size_t cap)
{
	unsigned tenths = (ms + 50u) / 100u;
	FW_FORMAT(buf, cap, "%u.%u s", tenths / 10u, tenths % 10u);
}

static void show_notice(fw_ui_model *m, const char *title, const char *body,
	const char *btn, fw_ui_screen ret, bool exits)
{
	m->notice_title = title;
	m->notice_body = body;
	m->notice_button = btn;
	m->return_screen = ret;
	m->notice_exits = exits;
	m->screen = FW_SCREEN_NOTICE;
}

void fw_ui_init(fw_ui_model *m, bool already_installed, bool homebrew, bool has_snapshot)
{
	if (!m)
		return;
	memset(m, 0, sizeof(*m));
	m->screen = FW_SCREEN_SETUP;
	m->return_screen = FW_SCREEN_SETUP;
	m->already_installed = already_installed;
	m->homebrew = homebrew;
	m->has_snapshot = has_snapshot;
	m->top_source = FW_ART_DEFAULT;
	m->icon_source = FW_ART_DEFAULT;
	m->sound_choice = FW_SND_DEFAULT;
}

const char *fw_ui_screen_title(const fw_ui_model *m)
{
	if (!m) return "";
	switch (m->screen) {
	case FW_SCREEN_SETUP:      return "Home Menu shortcut";
	case FW_SCREEN_PICK_TOP:   return "Top screen";
	case FW_SCREEN_PICK_ICON:  return "Bottom icon";
	case FW_SCREEN_PICK_SOUND: return "Sound";
	case FW_SCREEN_FILE_IMAGE: return "SD picture";
	case FW_SCREEN_FILE_WAV:   return "SD audio";
	case FW_SCREEN_CAMERA:     return "Take photo";
	case FW_SCREEN_QR_SCAN:    return "Scan image QR";
	case FW_SCREEN_QR_CONFIRM: return "Download picture";
	case FW_SCREEN_INSTALLING:
		return m->already_installed ? "Updating Home Menu shortcut" : "Adding to Home Menu";
	case FW_SCREEN_NOTICE:
		return m->notice_title ? m->notice_title : "";
	}
	return "";
}

int fw_ui_row_count(const fw_ui_model *m)
{
	if (!m) return 0;
	switch (m->screen) {
	case FW_SCREEN_SETUP:      return 4;
	case FW_SCREEN_PICK_TOP:
	case FW_SCREEN_PICK_ICON:  return 5;
	case FW_SCREEN_PICK_SOUND: return 4 + (int)m->pulled_count;
	default:                   return 0;
	}
}

const char *fw_ui_row_label(const fw_ui_model *m, int row, char *buf, size_t cap)
{
	if (!m || row < 0) return "";
	switch (m->screen) {
	case FW_SCREEN_SETUP:
		switch (row) {
		case 0: return "Top screen";
		case 1: return "Bottom icon";
		case 2: return "Sound";
		case 3: return m->already_installed ? "Save changes" : "Add to Home Menu";
		}
		break;
	case FW_SCREEN_PICK_TOP:
	case FW_SCREEN_PICK_ICON:
		switch (row) {
		case 0: return m->screen == FW_SCREEN_PICK_ICON ? "Front cover" : "Game box";
		case 1: return "SD picture";
		case 2: return "Game snapshot";
		case 3: return "Take photo";
		case 4: return "Scan image QR";
		}
		break;
	case FW_SCREEN_PICK_SOUND:
		switch (row) {
		case 0: return "Default sound";
		case 1: return "Pull from game";
		case 2: return "No sound";
		case 3: return "SD audio (.wav)";
		default:
			if (row >= 4 && row < 4 + (int)m->pulled_count) {
				FW_FORMAT(buf, cap, "Clip %d", row - 3);
				return buf;
			}
		}
		break;
	default:
		break;
	}
	return "";
}

const char *fw_ui_row_value(const fw_ui_model *m, int row, char *buf, size_t cap)
{
	if (!m || row < 0) return "";
	switch (m->screen) {
	case FW_SCREEN_SETUP:
		switch (row) {
		case 0: return art_name(m->top_source, false);
		case 1: return art_name(m->icon_source, true);
		case 2:
			switch (m->sound_choice) {
			case FW_SND_DEFAULT: return "Default sound";
			case FW_SND_NONE:    return "No sound";
			case FW_SND_WAV:     return "SD audio";
			case FW_SND_CLIP_0:
			case FW_SND_CLIP_1:
			case FW_SND_CLIP_2:
			case FW_SND_CLIP_3: {
				unsigned idx = (unsigned)(m->sound_choice - FW_SND_CLIP_0);
				if (idx < m->pulled_count) {
					unsigned tenths = (m->pulled_ms[idx] + 50u) / 100u;
					FW_FORMAT(buf, cap, "Clip %u (%u.%u s)", idx + 1u, tenths / 10u, tenths % 10u);
					return buf;
				}
				return "Default sound";
			}
			default: return "Default sound";
			}
		case 3: return ">";
		}
		break;
	case FW_SCREEN_PICK_TOP:
	case FW_SCREEN_PICK_ICON:
		if (row == 2 && !m->has_snapshot)
			return "No snapshot";
		return "";
	case FW_SCREEN_PICK_SOUND:
		if (row == 1)
			return m->pulled_count ? "Re-scan" : ">";
		if (row == 3 && m->has_wav) {
			format_seconds(m->wav_ms, buf, cap);
			return buf;
		}
		if (row >= 4 && row < 4 + (int)m->pulled_count) {
			format_seconds(m->pulled_ms[row - 4], buf, cap);
			return buf;
		}
		return "";
	default:
		break;
	}
	return "";
}

bool fw_ui_row_checked(const fw_ui_model *m, int row)
{
	if (!m || row < 0) return false;
	if (m->screen == FW_SCREEN_PICK_TOP || m->screen == FW_SCREEN_PICK_ICON) {
		fw_art_source active = m->screen == FW_SCREEN_PICK_ICON ? m->icon_source : m->top_source;
		return (int)active == row;
	}
	if (m->screen == FW_SCREEN_PICK_SOUND) {
		if (row == 0) return m->sound_choice == FW_SND_DEFAULT;
		if (row == 2) return m->sound_choice == FW_SND_NONE;
		if (row == 3) return m->sound_choice == FW_SND_WAV;
		if (row >= 4 && row < 4 + (int)m->pulled_count)
			return (int)m->sound_choice == (int)FW_SND_CLIP_0 + (row - 4);
	}
	return false;
}

bool fw_ui_row_dim(const fw_ui_model *m, int row)
{
	if (!m) return false;
	if ((m->screen == FW_SCREEN_PICK_TOP || m->screen == FW_SCREEN_PICK_ICON) && row == 2)
		return !m->has_snapshot;
	return false;
}

static int *active_sel(fw_ui_model *m)
{
	switch (m->screen) {
	case FW_SCREEN_SETUP:      return &m->sel_setup;
	case FW_SCREEN_PICK_TOP:
	case FW_SCREEN_PICK_ICON:  return &m->sel_art;
	case FW_SCREEN_PICK_SOUND: return &m->sel_sound;
	default:                   return NULL;
	}
}

int fw_ui_preview_row(const fw_ui_model *m)
{
	int row = m->sel_sound;
	if (m->screen == FW_SCREEN_SETUP && m->sel_setup == 2) {
		if (m->sound_choice == FW_SND_WAV) row = 3;
		else if (m->sound_choice >= FW_SND_CLIP_0)
			row = 4 + (int)(m->sound_choice - FW_SND_CLIP_0);
		else return -1; // The bundled default WAV is silent.
	} else if (m->screen != FW_SCREEN_PICK_SOUND) {
		return -1;
	}
	if (row == 3 && m->has_wav) return row;
	return row >= 4 && row < 4 + (int)m->pulled_count ? row : -1;
}

fw_ui_command fw_ui_handle(fw_ui_model *m, fw_ui_event ev)
{
	if (!m || ev == FW_EV_NONE)
		return FW_CMD_NONE;

	if (m->screen == FW_SCREEN_NOTICE) {
		if (ev == FW_EV_ACCEPT || ev == FW_EV_BACK) {
			if (m->notice_exits)
				return FW_CMD_CLOSE;
			m->screen = m->return_screen;
		}
		return FW_CMD_NONE;
	}

	if (m->screen == FW_SCREEN_QR_CONFIRM) {
		if (ev == FW_EV_ACCEPT)
			return FW_CMD_DOWNLOAD_QR;
		if (ev == FW_EV_BACK)
			m->screen = m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP;
		return FW_CMD_NONE;
	}

	if (ev == FW_EV_UP || ev == FW_EV_DOWN) {
		int *sel = active_sel(m);
		int count = fw_ui_row_count(m);
		if (sel && count > 0) {
			if (ev == FW_EV_UP)
				*sel = (*sel + count - 1) % count;
			else
				*sel = (*sel + 1) % count;
			if (m->previewing) {
				m->previewing = false;
				return FW_CMD_PREVIEW_STOP;
			}
		}
		return FW_CMD_NONE;
	}

	if (ev == FW_EV_BACK) {
		if (m->previewing) {
			m->previewing = false;
			if (m->screen == FW_SCREEN_PICK_SOUND) {
				m->screen = FW_SCREEN_SETUP;
				return FW_CMD_PREVIEW_STOP;
			}
		}
		if (m->screen == FW_SCREEN_SETUP)
			return FW_CMD_CLOSE;
		m->screen = FW_SCREEN_SETUP;
		return FW_CMD_NONE;
	}

	if (ev == FW_EV_PREVIEW && fw_ui_preview_row(m) >= 0) {
		m->previewing = !m->previewing;
		return m->previewing ? FW_CMD_PREVIEW_PLAY : FW_CMD_PREVIEW_STOP;
	}

	if (ev != FW_EV_ACCEPT)
		return FW_CMD_NONE;

	switch (m->screen) {
	case FW_SCREEN_SETUP:
		if (m->sel_setup == 0) {
			m->target_is_icon = false;
			m->sel_art = (int)m->top_source;
			m->screen = FW_SCREEN_PICK_TOP;
			return FW_CMD_NONE;
		}
		if (m->sel_setup == 1) {
			m->target_is_icon = true;
			m->sel_art = (int)m->icon_source;
			m->screen = FW_SCREEN_PICK_ICON;
			return FW_CMD_NONE;
		}
		if (m->sel_setup == 2) {
			m->screen = FW_SCREEN_PICK_SOUND;
			if (m->sound_choice == FW_SND_DEFAULT) m->sel_sound = 0;
			else if (m->sound_choice == FW_SND_NONE) m->sel_sound = 2;
			else if (m->sound_choice == FW_SND_WAV) m->sel_sound = 3;
			else if (m->sound_choice >= FW_SND_CLIP_0) m->sel_sound = 4 + (int)(m->sound_choice - FW_SND_CLIP_0);
			return FW_CMD_NONE;
		}
		if (m->sel_setup == 3) {
			if (m->homebrew) {
				show_notice(m, "Install BreadBox first",
					"Add games from the installed BreadBox app.", "OK", FW_SCREEN_SETUP, false);
				return FW_CMD_NONE;
			}
			m->screen = FW_SCREEN_INSTALLING;
			return FW_CMD_INSTALL;
		}
		break;

	case FW_SCREEN_PICK_TOP:
	case FW_SCREEN_PICK_ICON:
		m->target_is_icon = (m->screen == FW_SCREEN_PICK_ICON);
		switch (m->sel_art) {
		case 0:
			fw_ui_on_art_picked(m, FW_ART_DEFAULT);
			return FW_CMD_NONE;
		case 1:
			m->screen = FW_SCREEN_FILE_IMAGE;
			return FW_CMD_OPEN_FILE_BROWSER;
		case 2:
			if (!m->has_snapshot)
				return FW_CMD_NONE;
			return FW_CMD_LOAD_SNAPSHOT;
		case 3:
			m->screen = FW_SCREEN_CAMERA;
			return FW_CMD_START_CAMERA;
		case 4:
			m->screen = FW_SCREEN_QR_SCAN;
			return FW_CMD_START_QR;
		}
		break;

	case FW_SCREEN_PICK_SOUND:
		m->previewing = false;
		if (m->sel_sound == 0) {
			m->sound_choice = FW_SND_DEFAULT;
			m->screen = FW_SCREEN_SETUP;
			return FW_CMD_PREVIEW_STOP;
		}
		if (m->sel_sound == 1)
			return FW_CMD_PULL_AUDIO;
		if (m->sel_sound == 2) {
			m->sound_choice = FW_SND_NONE;
			m->screen = FW_SCREEN_SETUP;
			return FW_CMD_PREVIEW_STOP;
		}
		if (m->sel_sound == 3) {
			m->screen = FW_SCREEN_FILE_WAV;
			return FW_CMD_OPEN_FILE_BROWSER;
		}
		if (m->sel_sound >= 4 && m->sel_sound < 4 + (int)m->pulled_count) {
			m->sound_choice = (fw_sound_choice)(FW_SND_CLIP_0 + (m->sel_sound - 4));
			m->screen = FW_SCREEN_SETUP;
			return FW_CMD_PREVIEW_STOP;
		}
		break;

	default:
		break;
	}
	return FW_CMD_NONE;
}

void fw_ui_on_art_picked(fw_ui_model *m, fw_art_source src)
{
	if (!m) return;
	if (m->target_is_icon)
		m->icon_source = src;
	else
		m->top_source = src;
	m->screen = FW_SCREEN_SETUP;
}

void fw_ui_on_art_failed(fw_ui_model *m)
{
	if (!m) return;
	show_notice(m, "Picture couldn't be opened", "Choose another picture.",
		"Back", m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP, false);
}

void fw_ui_on_camera_unavailable(fw_ui_model *m)
{
	if (!m) return;
	show_notice(m, "Camera couldn't open", "Choose another picture source.",
		"Back", m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP, false);
}

void fw_ui_on_qr_scanned(fw_ui_model *m, bool valid_url, const char *host)
{
	if (!m) return;
	if (!valid_url || !host || !host[0]) {
		show_notice(m, "Image link needed", "Scan a QR code with an image link.",
			"Back", m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP, false);
		return;
	}
	size_t len = strlen(host);
	if (len >= sizeof(m->qr_host))
		len = sizeof(m->qr_host) - 1;
	memcpy(m->qr_host, host, len);
	m->qr_host[len] = '\0';
	m->screen = FW_SCREEN_QR_CONFIRM;
}

void fw_ui_on_qr_download_failed(fw_ui_model *m)
{
	if (!m) return;
	show_notice(m, "Picture couldn't download", "Check Wi-Fi or try another link.",
		"Back", m->target_is_icon ? FW_SCREEN_PICK_ICON : FW_SCREEN_PICK_TOP, false);
}

void fw_ui_on_wav_loaded(fw_ui_model *m, unsigned duration_ms)
{
	if (!m) return;
	m->has_wav = true;
	m->wav_ms = duration_ms;
	m->sound_choice = FW_SND_WAV;
	m->screen = FW_SCREEN_SETUP;
}

void fw_ui_on_wav_failed(fw_ui_model *m)
{
	if (!m) return;
	show_notice(m, "Sound couldn't be opened", "Choose another clip or No sound.",
		"Back", FW_SCREEN_PICK_SOUND, false);
}

void fw_ui_on_audio_pulled(fw_ui_model *m, unsigned clip_count, const unsigned clip_ms[4], bool canceled)
{
	if (!m) return;
	if (canceled) {
		m->screen = FW_SCREEN_PICK_SOUND;
		return;
	}
	if (clip_count > 4)
		clip_count = 4;
	m->pulled_count = clip_count;
	for (unsigned i = 0; i < clip_count; ++i)
		m->pulled_ms[i] = clip_ms ? clip_ms[i] : 0;
	if (clip_count > 0) {
		m->screen = FW_SCREEN_PICK_SOUND;
		m->sel_sound = 4; // Focus Clip 1 ready for X Preview or A Use!
	} else {
		show_notice(m, "No game audio found",
			"Try Default sound, No sound, or an SD .wav file.",
			"Back", FW_SCREEN_PICK_SOUND, false);
	}
}

void fw_ui_on_install_result(fw_ui_model *m, bb_forwarder_result result)
{
	if (!m) return;
	switch (result) {
	case BB_FW_OK: {
		bool updated = m->already_installed;
		m->already_installed = true;
		show_notice(m, updated ? "Home Menu shortcut updated" : "Added to Home Menu",
			NULL, "OK", FW_SCREEN_SETUP, true);
		return;
	}
	case BB_FW_CANCELED:
		m->screen = FW_SCREEN_SETUP;
		return;
	case BB_FW_FULL:
	case BB_FW_NO_SLOT:
		show_notice(m, "Home Menu is full",
			"Remove a title in System Settings, then try again.",
			"OK", FW_SCREEN_SETUP, false);
		return;
	case BB_FW_STORAGE:
		show_notice(m, "SD card is full",
			"Free some space, then try again.",
			"OK", FW_SCREEN_SETUP, false);
		return;
	case BB_FW_NO_MEMORY:
		show_notice(m,
			m->already_installed ? "Couldn't update shortcut" : "Couldn't add to Home Menu",
			"Not enough memory", "OK", FW_SCREEN_SETUP, false);
		return;
	case BB_FW_UNREADABLE:   /* the notice says what to check: the game, the app or the card */
	case BB_FW_BAD_PACKAGE:
		show_notice(m,
			m->already_installed ? "Couldn't update shortcut" : "Couldn't add to Home Menu",
			result == BB_FW_UNREADABLE ? "Check that the game is still on the SD card." :
			"Reinstall BreadBox, then try again.",
			"OK", FW_SCREEN_SETUP, false);
		return;
	case BB_FW_UNAVAILABLE:
		if (m->homebrew) {
			show_notice(m, "Install BreadBox first",
				"Add games from the installed BreadBox app.",
				"OK", FW_SCREEN_SETUP, false);
			return;
		}
		/* fall through */
	default:
		show_notice(m,
			m->already_installed ? "Couldn't update shortcut" : "Couldn't add to Home Menu",
			"Check the SD card and try again.",
			"OK", FW_SCREEN_SETUP, false);
		return;
	}
}
