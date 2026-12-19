/* Drive the unified Round-15 scrolling picker and bounded scanner with hostile
 * listings, 10,000-entry directories, retail names, PS1 serials, and cancellation. */
#define FOREIGN_DIR "sdmc:/Games/Older/Folder with a long name"
#define FOREIGN_FILE FOREIGN_DIR "/My very long game name - résumé (USA) [Rev 1].sav"
static char *remembered;
static unsigned browser_step, browser_reads, huge_dir_visits, scan_polls;
static bool browsing, card_removed, huge_dir_mode, scan_cancel_mode;
static int scan_test_mode;
static const char *custom_rom;

static bool test_date(const char *path, char out[24])
{
	assert(path);
	strcpy(out, "Dec 15");
	return true;
}

static bbfs_rc browser_listing(const char *path, bbfs_visit visit, void *ctx)
{
	assert(!strncmp(path, "sdmc:/", 6) && !strstr(path, ".."));
	browser_reads++;
	if (card_removed) return BBFS_ERR;
	if (huge_dir_mode && !strcmp(path, "sdmc:/saves")) {
		for (int i = 0; i < 10000; i++) {
			huge_dir_visits++;
			char leaf[32];
			snprintf(leaf, sizeof leaf, "other_%05d.sav", i);
			if (!visit(leaf, false, ctx)) break;
		}
		return BBFS_OK;
	}
	if (!strcmp(path, "sdmc:/")) {
		const char *bad[] = {"..", ".", "../escape", "x/y", "x\\y", "romfs:", "tail.", "tail ", "x\ny"};
		for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) assert(visit(bad[i], true, ctx));
		/* System folders hidden by ui_system_folder (Nintendo 3DS, DCIM, luma, private, SVI),
		 * while 3ds and gm9 remain browsable! */
		const char *sys_hidden[] = {"Nintendo 3DS", "DCIM", "luma", "private", "System Volume Information"};
		for (unsigned i = 0; i < sizeof sys_hidden / sizeof *sys_hidden; i++)
			assert(visit(sys_hidden[i], true, ctx));
		assert(visit("3ds", true, ctx) && visit("gm9", true, ctx));
		assert(visit("Games", true, ctx) && visit("Bad", true, ctx));
		/* Non-save ROM files must be filtered out while valid save files stay visible. */
		assert(visit("a.sav", false, ctx) && visit("clutter.nes", false, ctx) && visit("notes.txt", false, ctx));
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
	return bbfs_list(path, visit, ctx);
}

static int find_item_label(const bb_slot_pick_item *items, int count, const char *label)
{
	for (int i = 0; i < count; i++)
		if (!strcmp(items[i].label, label)) return i;
	return -1;
}

static int browser_choose(const char *title, const char *eyebrow, const char *empty_msg,
	const bb_slot_pick_item *items, int count, int initial)
{
	assert(title && eyebrow && empty_msg && initial == 0);
	for (int i = 0; i < count; i++) {
		assert(items[i].label && items[i].label[0]);
		assert(strncmp(items[i].label, "#", 1) != 0); /* No #12 row prefixes! */
	}
	if (scan_test_mode) {
		assert(!strcmp(title, "Found saves"));
		if (scan_test_mode == 1) {
			/* Retail GBA name with spaces/brackets + emulator sources + tag stripping */
			assert(find_item_label(items, count, "Super Game (USA) [Rev 1].sav") >= 0);
			assert(find_item_label(items, count, "Super Game.sav") >= 0);
			assert(find_item_label(items, count, "Super Game.gba.sav") >= 0);
			int mgba = find_item_label(items, count, "Super Game.srm");
			assert(mgba >= 0 && strstr(items[mgba].value, "mGBA"));
			int oaf = find_item_label(items, count, "Super Game (Europe).sav");
			assert(oaf >= 0 && strstr(items[oaf].value, "open_agb_firm"));
			int ra = find_item_label(items, count, "Super Game [v2].srm");
			assert(ra >= 0 && strstr(items[ra].value, "RetroArch"));
			int cp = find_item_label(items, count, "Super Game.sa1");
			assert(cp >= 0 && strstr(items[cp].value, "Checkpoint"));
			return -1;
		}
		if (scan_test_mode == 2) {
			/* PS1 serial matching (DuckStation <serial>*.mcd) + PSX3D + 0.9.5 */
			int duck = find_item_label(items, count, "SLUS-00594_1.mcd");
			assert(duck >= 0 && strstr(items[duck].value, "Game folder"));
			int psx3d = find_item_label(items, count, "SLUS00594.mcr");
			assert(psx3d >= 0 && strstr(items[psx3d].value, "PSX3D"));
			return -1;
		}
		if (scan_test_mode == 3) {
			/* 10,000-entry directory cap: bounded at 256 entries per dir */
			assert(huge_dir_visits <= 257);
			return -1;
		}
		if (scan_test_mode == 4) {
			/* No saves found guidance + quick jumps */
			assert(!strcmp(items[0].label, "No saves found") && (items[0].flags & BB_SLOT_PICK_HEADING));
			assert(find_item_label(items, count, "Import folder") >= 0);
			assert(find_item_label(items, count, "Browse SD card...") >= 0);
			return -1;
		}
	}
	switch (++browser_step) {
	case 1:
		/* Found saves -> choose "Browse SD card..." */
		assert(!strcmp(title, "Found saves"));
		return find_item_label(items, count, "Browse SD card...");
	case 2:
		/* SD root: system folders hidden, 3ds/gm9/Games/Bad visible with folder flag, ROM clutter hidden */
		assert(!strcmp(title, "SD card"));
		assert(find_item_label(items, count, "Nintendo 3DS") < 0);
		assert(find_item_label(items, count, "DCIM") < 0);
		assert(find_item_label(items, count, "luma") < 0);
		assert(find_item_label(items, count, "private") < 0);
		assert(find_item_label(items, count, "System Volume Information") < 0);
		assert(find_item_label(items, count, "clutter.nes") < 0);
		assert(find_item_label(items, count, "notes.txt") < 0);
		assert(find_item_label(items, count, "3ds") >= 0 && (items[find_item_label(items, count, "3ds")].flags & BB_SLOT_PICK_FOLDER));
		assert(find_item_label(items, count, "gm9") >= 0);
		assert(find_item_label(items, count, "a.sav") >= 0 && !(items[find_item_label(items, count, "a.sav")].flags & BB_SLOT_PICK_FOLDER));
		/* Open "Bad" (triggers error alert and stays at root) */
		return find_item_label(items, count, "Bad");
	case 3:
		assert(!strcmp(title, "SD card"));
		/* Verify /3ds/BreadBox/saves is browsable (old block removed!) */
		return find_item_label(items, count, "3ds");
	case 4:
		assert(!strcmp(title, "SD card/3ds"));
		return find_item_label(items, count, "BreadBox");
	case 5:
		assert(!strcmp(title, "SD card/3ds/BreadBox"));
		return find_item_label(items, count, "saves");
	case 6:
		/* Inside /3ds/BreadBox/saves: no refusal! Press B up to BreadBox */
		assert(strstr(title, "saves"));
		return -1;
	case 7:
		assert(!strcmp(title, "SD card/3ds/BreadBox"));
		return -1;
	case 8:
		assert(!strcmp(title, "SD card/3ds"));
		return -1;
	case 9:
		/* Back at SD root -> open Games -> Older -> Folder with a long name -> pick file */
		assert(!strcmp(title, "SD card"));
		return find_item_label(items, count, "Games");
	case 10:
		assert(!strcmp(title, "SD card/Games"));
		return find_item_label(items, count, "Older");
	case 11:
		assert(!strcmp(title, "SD card/Games/Older"));
		return find_item_label(items, count, "Folder with a long name");
	case 12:
		assert(!strncmp(title, ".../", 4));
		return find_item_label(items, count, "My very long game name - résumé (USA) [Rev 1].sav");
	case 13:
		/* Second visit: Found saves -> Browse SD card... starts at remembered FOREIGN_DIR;
		 * press B all the way up to SD root -> B at SD root returns to Found saves! */
		assert(!strcmp(title, "Found saves"));
		return find_item_label(items, count, "Browse SD card...");
	case 14: case 15: case 16: case 17:
		/* Walk up FOREIGN_DIR -> Older -> Games -> SD card -> returns to Found saves! */
		return -1;
	case 18:
		/* Back at Found saves (NOT closed from inside browsing!); now B exits Import */
		assert(!strcmp(title, "Found saves"));
		return -1;
	case 19:
		/* Card removed case: Found saves -> Browse SD card... -> error alert -> returns to Found saves -> B */
		assert(!strcmp(title, "Found saves"));
		return find_item_label(items, count, "Browse SD card...");
	case 20:
		assert(!strcmp(title, "Found saves"));
		return -1;
	default:
		assert(false);
		return -1;
	}
}
