/* Test-hook builds only: "ui-fixture question" shows the progress question (its words from question_text.h)
 * with two sample copies, for captures of the question's look; "ui-fixture linear-hold=<K>" holds that much linear
 * memory (0: lets it go), so the emulator is as short of it as a real Old 3DS. Never in a release build. */
#ifdef BB_UI_FIXTURES
#include <stdio.h>
#include <stdlib.h>
#include <3ds.h>
#include <string.h>
#include "cold_code.h"
#include "devtools.h"
#include "app_config.h"
#include "question_text.h"
#include "ui.h"
#include "ui_fixture.h"
static void *held;
void ui_fixture_release(void) { if (held) linearFree(held); held = NULL; }   // a game start and the app's exit
BB_MENU_CODE bool ui_fixture_question(const char *command, const char *args)
{
	if (strcmp(command, "ui-fixture") || (strncmp(args, "linear-hold=", 12) && strcmp(args, "question"))) return false;
	if (config_in_game() || !gspHasGpuRight()) { dev_reply("{\"ok\":false,\"error\":\"menu only\"}"); return true; }   // a game owns the screens
	if (*args == 'l') {   // the emulator as short of linear memory as a real Old 3DS: K KiB held (0: let go), at most 64 MiB
		char *end;
		long kib = strtol(args + 12, &end, 10);
		if (*end || kib < 0 || kib > 65536) { dev_reply("{\"ok\":false,\"error\":\"linear-hold=0..65536\"}"); return true; }
		static bool hooked;
		if (!hooked) hooked = !atexit(ui_fixture_release);
		ui_fixture_release();
		held = kib ? linearAlloc((size_t)kib * 1024) : NULL;
		dev_reply(held || !kib ? "{\"ok\":true}" : "{\"ok\":false}");
		return true;
	}
	char now[48], then[48];
	snprintf(now, sizeof(now), Q_WITH_VALUE, Q_CURRENT, "11/29 3:14 PM");
	snprintf(then, sizeof(then), Q_WITH_VALUE, Q_EARLIER, "11/27 9:02 AM");
	const char *const answers[] = { now, then };
	dev_reply("{\"ok\":true}");
	ui_confirm_pick_n(Q_PROGRESS_TITLE, Q_PROGRESS_BODY, answers, 2, 0);
	return true;
}
#endif
