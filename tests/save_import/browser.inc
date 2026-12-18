/* Drive the actual picker with a deliberately hostile directory listing. */
#define FOREIGN_DIR "sdmc:/Games/Older/Folder with a long name"
#define FOREIGN_FILE FOREIGN_DIR "/My very long game name - résumé number 1234567890 from my old emulator.sav"
static char *remembered;
static unsigned browser_step, browser_reads;
static bool browsing, card_removed;
static int wide;
static bool different_day;
static char confirmed[2][320];

static bool test_date(const char *path, char out[24])
{
	assert(path);
	strcpy(out, different_day && strstr(path, "甲") ? "Dec 14" : "Dec 15");
	return true;
}

static bbfs_rc browser_listing(const char *path, bbfs_visit visit, void *ctx)
{
	assert(!strncmp(path, "sdmc:/", 6) && !strstr(path, ".."));
	browser_reads++;
	if (card_removed) return BBFS_ERR;
	if (wide) {
		assert(!strcmp(path, "sdmc:/"));
		assert(visit("甲.sav", false, ctx) && visit("乙.sav", false, ctx));
		for (int i = 136; i; i--) {
			char leaf[20];
			snprintf(leaf, sizeof leaf, "a%03d", i);
			assert(visit(leaf, false, ctx));
		}
		assert(visit("Last", true, ctx));
		return BBFS_OK;
	}
	if (!strcmp(path, "sdmc:/")) {
		const char *bad[] = {"..", ".", "../escape", "x/y", "x\\y", "romfs:", "tail.", "tail ", "x\ny", "Nintendo 3DS"};
		for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) assert(visit(bad[i], true, ctx));
		assert(visit("a.sav", false, ctx) && visit("Games", true, ctx) && visit("Bad", true, ctx));
		for (int i = 0; i < 3; i++) {
			char item[24];
			snprintf(item, sizeof item, "b%02d", i);
			assert(visit(item, false, ctx));
		}
		return BBFS_OK;
	}
	if (!strcmp(path, "sdmc:/Bad")) return BBFS_ERR;
	if (!strcmp(path, "sdmc:/Games")) {
		char too_long[380];
		memset(too_long, 'z', sizeof too_long - 1);
		too_long[sizeof too_long - 1] = 0;
		assert(visit(too_long, true, ctx));
		assert(visit("Older", true, ctx));
		return BBFS_OK;
	}
	assert(!strcmp(path, "sdmc:/Games/Older") || !strcmp(path, FOREIGN_DIR));
	return bbfs_list(path, visit, ctx);
}

static int browser_pick(const char *title, const char *message, const char *const *rows, int n, int lit)
{
	assert(lit >= 0 && lit < n && n <= 6);
	for (int i = 0; i < n; i++) {
		assert(strlen(rows[i]) < 24);
		for (const unsigned char *s = (const unsigned char *)rows[i]; *s;) {
			unsigned char c = *s++;
			assert((c == '\t' || c >= 32) && c != 127 && (c < 128 || (c >= 194 && c <= 244)));
			int more = c < 128 ? 0 : c < 224 ? 1 : c < 240 ? 2 : 3;
			while (more--) assert((*s++ & 192) == 128);
		}
	}
	if (wide) {
		if (!strcmp(title, "Import save")) return n-1;
		if (!strcmp(title, "SD card")) {
			if (!browser_step) assert(!strcmp(rows[0], "#1 Last/"));
			if (browser_step++ < 34) {
				assert(!strcmp(rows[n-1], "Next page"));
				return n-1;
			}
			assert(!strcmp(rows[1], "#138 乙.sav") && !strcmp(rows[2], "#139 甲.sav"));
			return wide;
		}
		if (n == 3) return 1;
		assert(strstr(message, wide == 1 ? "File: 乙.sav" : "File: 甲.sav") && strstr(message, "8 KB · Dec 1"));
		assert(strstr(message, "SD card"));
		assert(strstr(message, wide == 1 ? "#138" : "#139"));
		strcpy(confirmed[wide-1], message);
		return 0;
	}
	switch (++browser_step) {
	case 1: case 12: case 17:
		assert(!strcmp(title, "Import save") && !strcmp(rows[n-1], "Browse SD card"));
		return n-1;
	case 2: case 4: case 5: case 16:
		assert(!strcmp(title, "SD card") && n == 5);
		assert(!strcmp(rows[0], "#1 Bad/") && !strcmp(rows[1], "#2 Games/") && !strcmp(rows[2], "#3 a.sav"));
		if (browser_step == 2) return 4;
		if (browser_step == 4) return 0;
		return browser_step == 5 ? 1 : -1;
	case 3:
		assert(browser_reads == 1 && !strcmp(rows[0], "#5 b01"));
		return n-1;
	case 6: case 7: case 15:
		assert(!strcmp(title, "SD card/Games") && !strcmp(rows[0], "#1 Older/"));
		return browser_step == 6 ? 1 : browser_step == 7 ? 0 : -1;
	case 8: case 14:
		assert(strstr(rows[0], "Folder") && strstr(rows[0], "/"));
		return browser_step == 8 ? 0 : -1;
	case 9: case 13:
		assert(!strncmp(title, "SD card/...", 11) && strstr(rows[0], "...") && strstr(rows[0], ".sav"));
		return browser_step == 9 ? 0 : -1;
	case 10:
		assert(strstr(message, "résumé") && n == 3);
		return 1;
	case 11:
		assert(strstr(message, "File: My very long") && strstr(message, "Game: Test game"));
		return 0;
	default: assert(false); return -1;
	}
}
