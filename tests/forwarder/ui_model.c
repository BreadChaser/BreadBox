#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "fw_ui_model.h"

int main(void)
{
	char lbuf[64], vbuf[64];
	fw_ui_model m;

	// 1. Fresh add defaults.
	fw_ui_init(&m, false, false, false);
	assert(m.screen == FW_SCREEN_SETUP);
	assert(fw_ui_row_count(&m) == 4);
	assert(strcmp(fw_ui_row_label(&m, 0, lbuf, sizeof(lbuf)), "Top screen") == 0);
	assert(strcmp(fw_ui_row_value(&m, 0, vbuf, sizeof(vbuf)), "Game box") == 0);
	assert(strcmp(fw_ui_row_label(&m, 1, lbuf, sizeof(lbuf)), "Bottom icon") == 0);
	assert(strcmp(fw_ui_row_value(&m, 1, vbuf, sizeof(vbuf)), "Front cover") == 0);
	assert(strcmp(fw_ui_row_label(&m, 2, lbuf, sizeof(lbuf)), "Sound") == 0);
	assert(strcmp(fw_ui_row_value(&m, 2, vbuf, sizeof(vbuf)), "Default sound") == 0);
	assert(strcmp(fw_ui_row_label(&m, 3, lbuf, sizeof(lbuf)), "Add to Home Menu") == 0);

	// 2. Art source switching (Top screen -> SD picture; Bottom stays Front cover).
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE);
	assert(m.screen == FW_SCREEN_PICK_TOP);
	assert(fw_ui_row_checked(&m, 0));
	// Snapshot unavailable -> dimmed & "No snapshot" & A is a no-op.
	assert(fw_ui_row_dim(&m, 2));
	assert(strcmp(fw_ui_row_value(&m, 2, vbuf, sizeof(vbuf)), "No snapshot") == 0);
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // row 1 = SD picture
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_OPEN_FILE_BROWSER);
	fw_ui_on_art_picked(&m, FW_ART_SD);
	assert(m.screen == FW_SCREEN_SETUP);
	assert(strcmp(fw_ui_row_value(&m, 0, vbuf, sizeof(vbuf)), "SD picture") == 0);
	assert(strcmp(fw_ui_row_value(&m, 1, vbuf, sizeof(vbuf)), "Front cover") == 0);

	// 3. Camera unavailable & QR scan + host confirm + download error.
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // row 1 = Bottom icon
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE);
	assert(m.screen == FW_SCREEN_PICK_ICON);
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // 1
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // 2 (snapshot)
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE); // unavailable -> no-op
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // 3 (Take photo)
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_START_CAMERA);
	fw_ui_on_camera_unavailable(&m);
	assert(m.screen == FW_SCREEN_NOTICE);
	assert(strcmp(m.notice_title, "Camera couldn't open") == 0);
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE);
	assert(m.screen == FW_SCREEN_PICK_ICON);

	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // 4 (Scan image QR)
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_START_QR);
	fw_ui_on_qr_scanned(&m, false, NULL);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Image link needed") == 0);
	fw_ui_handle(&m, FW_EV_BACK);
	assert(m.screen == FW_SCREEN_PICK_ICON);

	fw_ui_on_qr_scanned(&m, true, "cdn.example.com");
	assert(m.screen == FW_SCREEN_QR_CONFIRM && strcmp(m.qr_host, "cdn.example.com") == 0);
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_DOWNLOAD_QR);
	fw_ui_on_qr_download_failed(&m);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Picture couldn't download") == 0);
	fw_ui_handle(&m, FW_EV_ACCEPT);
	fw_ui_on_art_picked(&m, FW_ART_QR);
	assert(m.screen == FW_SCREEN_SETUP);
	assert(strcmp(fw_ui_row_value(&m, 1, vbuf, sizeof(vbuf)), "QR picture") == 0);

	// 4. Sound picker: B-to-cancel during extraction, pulled clips + preview play/stop, No sound, WAV.
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // row 2 = Sound
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE);
	assert(m.screen == FW_SCREEN_PICK_SOUND);
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // row 1 = Pull from game
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_PULL_AUDIO);
	// Canceled during extraction -> returns cleanly to Sound picker, no error dialog.
	fw_ui_on_audio_pulled(&m, 0, NULL, true);
	assert(m.screen == FW_SCREEN_PICK_SOUND);

	// Successful pull with 3 clips -> focuses Clip 1, X plays preview, Down stops preview.
	const unsigned lens[4] = { 3000, 2400, 3000, 0 };
	fw_ui_on_audio_pulled(&m, 3, lens, false);
	assert(m.screen == FW_SCREEN_PICK_SOUND);
	assert(fw_ui_row_count(&m) == 7);
	assert(m.sel_sound == 4);
	assert(strcmp(fw_ui_row_label(&m, 4, lbuf, sizeof(lbuf)), "Clip 1") == 0);
	assert(strcmp(fw_ui_row_value(&m, 4, vbuf, sizeof(vbuf)), "3.0 s") == 0);
	assert(fw_ui_handle(&m, FW_EV_PREVIEW) == FW_CMD_PREVIEW_PLAY);
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_PREVIEW_STOP); // row 5 = Clip 2
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_PREVIEW_STOP);
	assert(m.screen == FW_SCREEN_SETUP);
	assert(strcmp(fw_ui_row_value(&m, 2, vbuf, sizeof(vbuf)), "Clip 2 (2.4 s)") == 0);

	// 5. Install flows: Home Menu full, SD full, Cancel, Fresh OK, Update OK.
	assert(fw_ui_handle(&m, FW_EV_DOWN) == FW_CMD_NONE); // row 3 = Add to Home Menu
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_INSTALL);
	assert(m.screen == FW_SCREEN_INSTALLING);
	assert(strcmp(fw_ui_screen_title(&m), "Adding to Home Menu") == 0);

	fw_ui_on_install_result(&m, BB_FW_FULL);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Home Menu is full") == 0);
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE && m.screen == FW_SCREEN_SETUP);

	fw_ui_on_install_result(&m, BB_FW_STORAGE);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "SD card is full") == 0);
	fw_ui_handle(&m, FW_EV_ACCEPT);

	/* the notice names what to check: the game's file, the app's own package, or the card */
	static const struct { bb_forwarder_result result; const char *body; } why[] = {
		{BB_FW_UNREADABLE, "Check that the game is still on the SD card."},
		{BB_FW_BAD_PACKAGE, "Reinstall BreadBox, then try again."},
		{BB_FW_INSTALL_FAILED, "Check the SD card and try again."},
		{BB_FW_NO_MEMORY, "Not enough memory"},
	};
	for (unsigned i = 0; i < sizeof(why) / sizeof(why[0]); ++i) {
		fw_ui_on_install_result(&m, why[i].result);
		assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Couldn't add to Home Menu") == 0 &&
		       strcmp(m.notice_body, why[i].body) == 0);
		fw_ui_handle(&m, FW_EV_ACCEPT);
	}

	fw_ui_on_install_result(&m, BB_FW_CANCELED);
	assert(m.screen == FW_SCREEN_SETUP);

	fw_ui_on_install_result(&m, BB_FW_OK);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Added to Home Menu") == 0);
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_CLOSE);

	// 6. Update-existing flow.
	fw_ui_init(&m, true, false, true);
	assert(strcmp(fw_ui_row_label(&m, 3, lbuf, sizeof(lbuf)), "Save changes") == 0);
	m.sel_setup = 3;
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_INSTALL);
	assert(strcmp(fw_ui_screen_title(&m), "Updating Home Menu shortcut") == 0);
	fw_ui_on_install_result(&m, BB_FW_OK);
	assert(strcmp(m.notice_title, "Home Menu shortcut updated") == 0);

	// 7. Homebrew refusal.
	fw_ui_init(&m, false, true, false);
	m.sel_setup = 3;
	assert(fw_ui_handle(&m, FW_EV_ACCEPT) == FW_CMD_NONE);
	assert(m.screen == FW_SCREEN_NOTICE && strcmp(m.notice_title, "Install BreadBox first") == 0);

	printf("forwarder UI state machine tests PASS\n");
	return 0;
}
