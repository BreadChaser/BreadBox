/* The SD-folder cards a launch shows (bb_move.h bbm_cards): the two-copies question, the card-full and unreadable
 * notices, and the hold card with its Earlier saves list. Only the shared question card and pick list draw them
 * (ui_confirm_notice / ui_confirm_choice / ui_confirm_pick_n; putting a copy back is destructive); words in question_text.h. They run on the launch thread, never on a worker.
 * Seam: the dim-in press guard (app/ui/question_press.c on fix/card-press-during-dim-in) wraps these calls when it
 * merges, as it wraps the Continue question; nothing here reads a press itself. */
#pragma GCC optimize("Os")
#include "cold_code.h"
/* In the 3DS app these cards live in the resident module's folder part (the app's alignment gaps are short); the
 * app's copy compiles out (BB_USE_FOLDERS_MODULE) and bb_progress_cards_install() is the bridge's trampoline. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "bb_move.h"
#include "question_text.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"   /* the card functions, the remote-load check, localtime and strftime: its imports */
#else
#include "ui.h"
#include "devtools.h"
#include <stdio.h>
#include <time.h>
#endif

#define TEXT(name, value) static const char name[] = value
#define LONG_TEXT(name, value) TEXT(name, value)
TEXT(t_copies_title, Q_COPIES_TITLE); TEXT(t_copies_body, Q_COPIES_BODY);
TEXT(t_copies_keep, Q_COPIES_KEEP); TEXT(t_copies_older, Q_COPIES_OLDER);
TEXT(t_full_title, Q_FULL_TITLE); TEXT(t_full_body, Q_FULL_BODY);
TEXT(t_unread_title, Q_UNREADABLE_TITLE); TEXT(t_unread_body, Q_UNREADABLE_BODY); TEXT(t_play, Q_PLAY);
TEXT(t_hold_title, Q_HOLD_TITLE); TEXT(t_hold_body, Q_HOLD_BODY); TEXT(t_hold_restore, Q_HOLD_RESTORE);
TEXT(t_hold_back, Q_HOLD_BACK); TEXT(t_earlier_title, Q_EARLIER_TITLE); TEXT(t_earlier_none, Q_EARLIER_NONE);
TEXT(t_earlier, Q_EARLIER); TEXT(t_put_title, Q_PUT_BACK_TITLE); TEXT(t_put_body, Q_PUT_BACK_BODY);
TEXT(t_other_title, Q_OTHER_SAVE_TITLE); TEXT(t_other_body, Q_OTHER_SAVE_BODY);
TEXT(t_taken_title, Q_OLD_SAVE_TAKEN_TITLE); LONG_TEXT(t_taken_body, Q_OLD_SAVE_TAKEN_BODY);
LONG_TEXT(t_hold_used_body, Q_HOLD_NAME_USED_BODY); TEXT(t_put_hold_body, Q_PUT_BACK_HOLD_BODY);
TEXT(t_put_back, Q_PUT_BACK); TEXT(t_cancel, Q_CANCEL);
TEXT(f_unknown, "Date unknown"); TEXT(f_day, "%m/%d"); TEXT(f_time, " %d:%02d %s"); TEXT(f_am, "AM"); TEXT(f_pm, "PM");
TEXT(f_row, "%s\t%s"); TEXT(f_s, "%s");

static void when_text(char out[32], time_t value)
{
	struct tm *date = value ? localtime(&value) : NULL;
	if (!date || !strftime(out, 32, f_day, date)) { snprintf(out, 32, f_s, f_unknown); return; }
	size_t n = strlen(out);
	snprintf(out + n, 32 - n, f_time, (date->tm_hour + 11) % 12 + 1, date->tm_min, date->tm_hour < 12 ? f_am : f_pm);
}

static time_t side_time(const bbm_side_summary *s)
{
	return s->latest_saved ? (time_t)s->latest_saved : s->newest_mtime;
}

/* A launch by the dev remote never waits at a save card: nothing is answered (Back) and the card is reported. */
TEXT(t_remote_two, "save card not answered remotely: two copies");
TEXT(t_remote_hold, "save card not answered remotely: earlier saves");
static bbm_legacy_choice ask(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)ctx;
	if (dev_remote_game()) { dev_game_refused(t_remote_two); return BBM_CHOICE_HOLD; }
	char a[32], b[32], keep[64], older[64];
	when_text(a, side_time(&info->current));
	when_text(b, side_time(&info->older));
	snprintf(keep, sizeof keep, f_row, t_copies_keep, a);
	snprintf(older, sizeof older, f_row, t_copies_older, b);
	const char *const answers[] = {keep, older};
	switch (ui_confirm_pick_n(t_copies_title, t_copies_body, answers, 2, 0)) {
	case 0: return BBM_CHOICE_KEEP_CURRENT;
	case 1: return BBM_CHOICE_USE_OLDER;
	default: return BBM_CHOICE_HOLD;               /* B or Close: nothing changes, asked again next launch */
	}
}

static void notice(bbm_notice what, void *ctx)
{
	(void)ctx;
	if (dev_remote_game()) return;                 /* a notice changes nothing: the remote run goes on */
	if (what == BBM_NOTICE_CARD_FULL) (void)ui_confirm_notice(t_full_title, t_full_body, t_play, NULL, false);
	else if (what == BBM_NOTICE_OTHER_SAVE) (void)ui_confirm_notice(t_other_title, t_other_body, t_play, NULL, false);
	else if (what == BBM_NOTICE_OLD_SAVE_TAKEN) (void)ui_confirm_notice(t_taken_title, t_taken_body, t_play, NULL, false);
	else (void)ui_confirm_notice(t_unread_title, t_unread_body, t_play, NULL, false);
}

/* The hold card, then the dated list (newest first), then the put-back question. Index, or -1 for Back. */
static int pick_whole(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx)
{
	(void)ctx;
	enum { ROWS = 6 };
	if (dev_remote_game()) { dev_game_refused(t_remote_hold); return -1; }
	bool used = why == BBM_PICK_HOLD_NAME_USED;
	if (why != BBM_PICK_OPTIONS &&
	    !ui_confirm_choice(t_hold_title, used ? t_hold_used_body : t_hold_body, t_hold_restore, t_hold_back, false))
		return -1;
	if (n <= 0) {
		(void)ui_confirm_notice(t_earlier_title, t_earlier_none, t_hold_back, NULL, false);   /* nothing to play here */
		return -1;
	}
	char rows[ROWS][48];
	const char *answers[ROWS];
	int shown = n < ROWS ? n : ROWS;
	for (int i = 0; i < shown; i++) {
		char when[32];
		when_text(when, list[i].when);
		snprintf(rows[i], sizeof rows[i], f_row, t_earlier, when);
		answers[i] = rows[i];
	}
	int pick = ui_confirm_pick_n(t_earlier_title, NULL, answers, shown, 0);
	/* from a hold, the newer copy goes aside in Backups (not listed in Earlier saves): the words say so */
	if (pick < 0 || !ui_confirm_destructive(t_put_title, why != BBM_PICK_OPTIONS ? t_put_hold_body : t_put_body, t_put_back,
	    t_cancel, false))
		return -1;
	return pick;
}

static const bbm_cards cards = {.ask = ask, .notice = notice, .pick_whole = pick_whole};
void bb_progress_cards_install(void) { bbm_set_cards(&cards); }
#endif
