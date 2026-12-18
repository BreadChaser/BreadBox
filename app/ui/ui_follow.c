#include "ui_follow.h"
#include "cold_code.h"

BB_MENU_CODE void ui_follow_begin(ui_follow *f, u32 key, u32 object, float now)
{
	f->key = key; f->object = object; f->since = now; f->kept = false;
}

BB_MENU_CODE void ui_follow_stage(ui_follow *f, float now) { if (f->key) f->since = now; }

BB_MENU_CODE static bool meant(const ui_follow *f, u32 keys, bool moved, u32 object, float now)
{
	// a move, another object, another key (a tap's touch bit is not one) or the end of its life: not meant any more
	return !(moved || object != f->object || now - f->since > UI_FOLLOW_LIFE_S || (keys & ~f->key & ~KEY_TOUCH));
}

BB_MENU_CODE u32 ui_follow_filter(ui_follow *f, u32 keys, bool moved, u32 object, float now)
{
	if (!f->key) return keys;
	if (!meant(f, keys, moved, object, now)) f->kept = false;
	else if (keys & f->key) f->kept = true;   // the repeat: kept once, however often it is pressed
	return keys & ~f->key;
}

BB_MENU_CODE bool ui_follow_due(ui_follow *f, bool playing, u32 keys, bool moved, u32 object, float now)
{
	if (!f->key || playing) return false;
	const bool go = f->kept && meant(f, keys, moved, object, now);
	f->key = 0; f->kept = false;   // the transition is over: later presses are ordinary ones
	return go;
}

BB_MENU_CODE void ui_follow_cancel(ui_follow *f) { f->key = 0; f->kept = false; }
