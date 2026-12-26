#include <3ds.h>
#include "ui_words.h"
#include "app_input.h"
#include "app_log.h"
#include "bb_pause.h"
#include "cold_code.h"
#include "memory_cards.h"
#include "ps1_pause_save.h"

BB_MENU_CODE bool ps1_pause_save(void *card, void (*present)(void *, const char *), void (*refresh)(void *))
{
	const u64 entered = svcGetSystemTick();
	/* Keep presenting and pumping APT until the in-play snapshot is safe
	 * to collect. Only then may the pause job inspect the live cards. */
	bool waiting = cards_play_pending();
	bool queued = !waiting && cards_pause_save_start();
	bool saving = !queued || cards_pause_save_pending();
	present(card, saving ? saving_postcard : NULL);
	bool visible = pause_ready_visible();
	const u64 painted = svcGetSystemTick();
	while (visible && (waiting || cards_pause_save_pending())) {
		if (!aptMainLoop() || !gspHasGpuRight()) { visible = false; break; }
		if (waiting && !cards_play_pending()) {
			waiting = false;
			if (!cards_pause_save_start()) break;
		}
		input_poll();
		present(card, saving_postcard);
	}
	card_write_result saved = cards_save_now();
	const u64 written = svcGetSystemTick();
	if (!visible || !aptMainLoop() || !gspHasGpuRight())
		return false;
	refresh(card);
	present(card, saved == CARD_WRITE_FAILED ? UI_NOT_SAVED : NULL);
	if (!pause_ready_visible())
		return false;
	input_poll();
	log_printf("pause: from its start: card visible %u ms, battery write done %u ms, card takes input %u ms\n",
	           (unsigned)((painted - entered) / (SYSCLOCK_ARM11 / 1000)),
	           (unsigned)((written - entered) / (SYSCLOCK_ARM11 / 1000)),
	           (unsigned)((svcGetSystemTick() - entered) / (SYSCLOCK_ARM11 / 1000)));
	return true;
}

#ifdef __3DS__
/* Only the running PlayStation menu multiplexes Settings and Controls.
 * Other callers already supply a drawer or open the application settings. */
void ps1_pause_controls(bool game);

static BB_MENU_TAIL void panel_top(void *unused)
{
    (void)unused;
    bb_pause_scene_top(NULL);
}

bool __real_settings_ui_run(bool game, void (*top)(void *));
BB_MENU_TAIL __attribute__((optimize("Os"))) bool __wrap_settings_ui_run(bool game, void (*top)(void *))
{
    if (game && !top) {
        if (bb_pause_panel_controls_selected()) {
            ps1_pause_controls(true);
            return false;
        }
        top = panel_top;
    }
    return __real_settings_ui_run(game, top);
}
#endif
