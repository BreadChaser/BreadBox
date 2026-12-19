#ifdef PS1_SAVEID_PREFIXED   /* a test with its own saveid stand-ins asks the real lookup under these names */
#define saveid_begin real_saveid_begin
#define saveid_confirm real_saveid_confirm
#define saveid_preflight real_saveid_preflight
#define saveid_refuse real_saveid_refuse
#define ps1_settings_identity real_ps1_settings_identity
#define ps1_list_each real_ps1_list_each
#define saveid_unrecorded real_saveid_unrecorded
#define saveid_provisional real_saveid_provisional
#define saveid_unreadable real_saveid_unreadable
#define saveid_refusal_title real_saveid_refusal_title
#define saveid_refusal_text real_saveid_refusal_text
#endif
/* See ps1_real_saveid.h: saveid.c unchanged, with the app pieces it calls stood in. Built apart from the test (host
 * headers, no warnings of its own: the file is the release's). */
#include "../../systems/ps1/saveid.c"
#include "ps1_real_saveid.h"

static game_t lib[16];
static int nlib;

int library_count(void) { return nlib; }
const game_t *library_get(int i) { return i >= 0 && i < nlib ? &lib[i] : NULL; }
void clip_close(void) {}
void dev_game_refused(const char *why) { (void)why; }
void bb_continue_went_back(void) {}

void fake_library_clear(void)
{
	for (int i = 0; i < nlib; i++) {
		free(lib[i].title);
		free(lib[i].cover_key);
		for (int d = 0; d < lib[i].ndiscs; d++)
			free(lib[i].discs[d]);
	}
	memset(lib, 0, sizeof lib);
	nlib = 0;
}

void fake_library_add(const char *cover_key, const char *const *discs, int n)
{
	if (nlib >= 16 || n > 8) abort();
	game_t *g = &lib[nlib++];
	g->title = strdup(cover_key);
	g->cover_key = strdup(cover_key);
	for (int d = 0; d < n; d++)
		g->discs[g->ndiscs++] = strdup(discs[d]);
}

bool real_save_name(const char *path, const char *base, const char *serial, char *name, size_t cap)
{
	bool created;
	saveid_begin(path, base, name, cap);
	if (saveid_unreadable) return false;
	saveid_confirm(serial, name, cap, &created);
	return !saveid_unreadable;
}

bool real_begin_name(const char *path, const char *base, char *name, size_t cap)
{
	saveid_begin(path, base, name, cap);
	return !saveid_unreadable && !saveid_provisional;
}
