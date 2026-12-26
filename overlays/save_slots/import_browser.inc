/* Bounded save scanner and unified Round-15 scrolling file browser.
 * No pointers survive the overlay. Only the app owns last_folder. */
#include "ui_format.h"

#define IMPORT_OLD "Earlier save"
#define IMPORT_ROOT "sdmc:/"

enum {
	IMPORT_MAX_FOUND = 16,
	IMPORT_BROWSE_MAX = 256,
	IMPORT_POOL_BYTES = 16384,
	SCAN_DIR_LIMIT = 256,
	SCAN_TOTAL_LIMIT = 1500,
	SCAN_SUBDIR_MAX = 24
};

typedef struct {
	char path[BBG_PATH];
	char name[96];
	char value[48];
	bool is_old;
} import_found_entry;

typedef struct {
	char old[BBG_PATH];
	bool picked_old;
	import_found_entry found[IMPORT_MAX_FOUND];
	unsigned found_count;
	/* Scanner state */
	const bb_save_slots_imports *io;
	const char *system, *scan_dir, *scan_source;
	char rom_dir[BBG_PATH], rom_stem[128], rom_clean[128], ps1_serial[16];
	unsigned total_entries, dir_entries, scan_step;
	bool cancelled, match_all, collect_dirs;
	char subdirs[SCAN_SUBDIR_MAX][64];
	unsigned subdir_count;
	/* Browser state */
	char pool[IMPORT_POOL_BYTES];
	size_t pool_used;
	uint16_t off[IMPORT_BROWSE_MAX];
	uint8_t is_dir[IMPORT_BROWSE_MAX];
	unsigned order[IMPORT_BROWSE_MAX];
	unsigned count, folders;
	const char *browse_dir;
	bool browse_all;
	/* Shared picker rows (kept off the 3DS stack) */
	bb_slot_pick_item items[IMPORT_BROWSE_MAX];
} import_list;

static bool import_leaf(const char *s)
{
	if (!*s || *s == '.') return false;
	for (; *s; s++)
		if ((unsigned char)*s < 32 || *s == 127 || strchr("/\\:*?\"<>|", *s)) return false;
	return s[-1] != '.' && s[-1] != ' ';
}

static int import_compare(const char *a, const char *b)
{
	int order = strcasecmp(a, b);
	return order ? order : strcmp(a, b);
}

static bool import_hidden_folder(const char *parent, const char *name)
{
	if (!strcasecmp(name, "System Volume Information")) return true;
	if (!ui_system_folder(parent, name)) return false;
	return strcasecmp(name, "3ds") != 0 && strcasecmp(name, "gm9") != 0;
}

static bool import_ext_ok(const char *system, const char *name)
{
	const char *ext = strrchr(name, '.');
	if (!ext || !ext[1]) return false;
	if (!strcmp(system, "picture"))
		return !strcasecmp(ext, ".png") || !strcasecmp(ext, ".jpg") ||
		       !strcasecmp(ext, ".jpeg") || !strcasecmp(ext, ".bmp");
	if (!strcmp(system, "ps1"))
		return !strcasecmp(ext, ".mcr") || !strcasecmp(ext, ".mcd") || !strcasecmp(ext, ".srm") ||
		       !strcasecmp(ext, ".gme") || !strcasecmp(ext, ".vgs") || !strcasecmp(ext, ".vmp") ||
		       !strcasecmp(ext, ".mc");
	if (!strcmp(system, "nes"))
		return !strcasecmp(ext, ".sav") || !strcasecmp(ext, ".srm");
	if (!strcmp(system, "gba") || !strcmp(system, "gb"))
		return !strcasecmp(ext, ".sav") || !strcasecmp(ext, ".srm") ||
		       !strcasecmp(ext, ".sa1") || !strcasecmp(ext, ".rtc");
	return false;
}

static void import_strip_rom_ext(char *stem)
{
	static const char *const rom_exts[] = {
		".gba", ".gb", ".gbc", ".nes", ".bin", ".cue", ".chd", ".iso", ".pbp", ".m3u", ".zip"
	};
	char *dot = strrchr(stem, '.');
	if (!dot) return;
	for (unsigned i = 0; i < sizeof rom_exts / sizeof *rom_exts; i++) {
		if (!strcasecmp(dot, rom_exts[i])) {
			*dot = '\0';
			return;
		}
	}
}

static void import_clean_stem(const char *in, char *out, size_t cap)
{
	size_t n = 0;
	int paren = 0, brack = 0;
	for (const char *p = in; *p && n + 1 < cap; p++) {
		if (*p == '(') { paren++; continue; }
		if (*p == ')' && paren > 0) { paren--; continue; }
		if (*p == '[') { brack++; continue; }
		if (*p == ']' && brack > 0) { brack--; continue; }
		if (paren || brack) continue;
		if (*p == ' ' && (!n || out[n - 1] == ' ')) continue;
		out[n++] = *p;
	}
	while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '-' || out[n - 1] == '_')) n--;
	out[n] = '\0';
}

static bool import_serial_match(const char *stem, const char *serial)
{
	if (!serial || !serial[0]) return false;
	const char *a = stem, *b = serial;
	while (*b) {
		while (*a == '-' || *a == '_') a++;
		while (*b == '-' || *b == '_') b++;
		if (!*b) break;
		if (!*a) return false;
		unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
		if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
		if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
		if (ca != cb) return false;
	}
	unsigned char next = (unsigned char)*a;
	return !next || next == '_' || next == '-' || next == ' ' || next == '.';
}

static bool import_stem_matches(const import_list *list, const char *leaf)
{
	if (!import_ext_ok(list->system, leaf)) return false;
	const char *dot = strrchr(leaf, '.');
	if (!dot || dot == leaf) return false;
	size_t slen = (size_t)(dot - leaf);
	if (slen >= 128) slen = 127;
	char stem[128], clean[128];
	memcpy(stem, leaf, slen);
	stem[slen] = '\0';
	if (list->ps1_serial[0] && import_serial_match(stem, list->ps1_serial)) return true;
	if (!strcasecmp(stem, list->rom_stem)) return true;
	import_strip_rom_ext(stem);
	if (!strcasecmp(stem, list->rom_stem)) return true;
	if (list->rom_clean[0]) {
		import_clean_stem(stem, clean, sizeof clean);
		if (clean[0] && !strcasecmp(clean, list->rom_clean)) return true;
	}
	return false;
}

static bool import_contains_ci(const char *hay, const char *needle)
{
	size_t nl = strlen(needle);
	if (!nl) return false;
	for (const char *p = hay; *p; p++)
		if (!strncasecmp(p, needle, nl)) return true;
	return false;
}

static void import_add_found(import_list *list, const char *path, const char *leaf,
	const char *source, bool is_old)
{
	if (list->found_count >= IMPORT_MAX_FOUND) return;
	for (unsigned i = 0; i < list->found_count; i++)
		if (!strcasecmp(list->found[i].path, path)) return;
	import_found_entry *e = &list->found[list->found_count++];
	list->io->format(e->path, sizeof e->path, "%s", path);
	list->io->format(e->name, sizeof e->name, "%s", leaf);
	char date[24];
	if (list->io->date && list->io->date(path, date))
		list->io->format(e->value, sizeof e->value, "%s · %s", source, date);
	else
		list->io->format(e->value, sizeof e->value, "%s", source);
	e->is_old = is_old;
}

static bool scan_member(const char *name, bool dir, void *ctx)
{
	import_list *list = ctx;
	if (list->cancelled || list->found_count >= IMPORT_MAX_FOUND) return false;
	if (++list->dir_entries > SCAN_DIR_LIMIT || ++list->total_entries > SCAN_TOTAL_LIMIT) return false;
	if (!import_leaf(name)) return true;
	if (dir) {
		if (list->collect_dirs && list->subdir_count < SCAN_SUBDIR_MAX && strlen(name) < sizeof list->subdirs[0])
			strcpy(list->subdirs[list->subdir_count++], name);
		return true;
	}
	if (!list->match_all && !import_stem_matches(list, name)) return true;
	char full[BBG_PATH];
	size_t dlen = strlen(list->scan_dir);
	int n = list->io->format(full, sizeof full, "%s%s%s", list->scan_dir,
		dlen && list->scan_dir[dlen - 1] == '/' ? "" : "/", name);
	if (n <= 0 || n >= BBG_PATH) return true;
	bool is_dir = false;
	uint64_t size = 0;
	if (list->io->stat(full, &is_dir, &size) != BBFS_OK || is_dir || !size || size > BB_SC_MAX_INPUT_BYTES)
		return true;
	import_add_found(list, full, name, list->scan_source, false);
	return list->found_count < IMPORT_MAX_FOUND;
}

static bool scan_poll(import_list *list)
{
	if (list->cancelled) return false;
	if (list->io->reading && !list->io->reading(list->scan_step++, 0)) {
		list->cancelled = true;
		return false;
	}
	return list->found_count < IMPORT_MAX_FOUND && list->total_entries < SCAN_TOTAL_LIMIT;
}

static void scan_one_dir(import_list *list, const char *dir, const char *source, bool match_all, bool collect)
{
	if (!dir || !dir[0] || !scan_poll(list)) return;
	list->scan_dir = dir;
	list->scan_source = source;
	list->match_all = match_all;
	list->collect_dirs = collect;
	list->dir_entries = 0;
	if (collect) list->subdir_count = 0;
	(void)list->io->list(dir, scan_member, list);
}

static void scan_with_children(import_list *list, const char *root, const char *source, bool two_levels)
{
	scan_one_dir(list, root, source, false, true);
	if (!list->subdir_count || list->cancelled || list->found_count >= IMPORT_MAX_FOUND) return;
	char kids[SCAN_SUBDIR_MAX][64];
	unsigned nkids = list->subdir_count;
	memcpy(kids, list->subdirs, nkids * sizeof kids[0]);
	/* Prioritize title folders containing the game's clean stem first (helpful for Checkpoint). */
	for (unsigned pass = 0; pass < (two_levels && list->rom_clean[0] ? 2u : 1u); pass++) {
		for (unsigned i = 0; i < nkids && !list->cancelled && list->found_count < IMPORT_MAX_FOUND &&
		     list->total_entries < SCAN_TOTAL_LIMIT; i++) {
			if (two_levels && list->rom_clean[0]) {
				bool hit = import_contains_ci(kids[i], list->rom_clean);
				if ((pass == 0) != hit) continue;
			}
			char sub[BBG_PATH];
			int n = list->io->format(sub, sizeof sub, "%s/%s", root, kids[i]);
			if (n <= 0 || n >= BBG_PATH) continue;
			if (!two_levels) {
				scan_one_dir(list, sub, source, false, false);
				continue;
			}
			scan_one_dir(list, sub, source, false, true);
			char backups[8][64];
			unsigned nb = list->subdir_count > 8 ? 8 : list->subdir_count;
			memcpy(backups, list->subdirs, nb * sizeof backups[0]);
			for (unsigned j = 0; j < nb && !list->cancelled && list->found_count < IMPORT_MAX_FOUND &&
			     list->total_entries < SCAN_TOTAL_LIMIT; j++) {
				char bdir[BBG_PATH];
				n = list->io->format(bdir, sizeof bdir, "%s/%s", sub, backups[j]);
				if (n > 0 && n < BBG_PATH) scan_one_dir(list, bdir, source, false, false);
			}
		}
	}
}

static void import_ensure_dir(const bb_save_slots_imports *io)
{
	bool dir = false;
	if (io->stat(BBP_SAVE_IMPORT_DIR, &dir, NULL) != BBFS_ABSENT) return;
	if (io->stat(BB_PROGRESS_ROOT, &dir, NULL) == BBFS_ABSENT) (void)io->mkdir(BB_PROGRESS_ROOT);
	(void)io->mkdir(BBP_SAVE_IMPORT_DIR);
}

static void import_scan_init(const transaction *tx, import_list *list)
{
	const char *rom = tx->req->picker->rom;
	list->io = tx->io;
	list->system = tx->req->game->system;
	list->found_count = list->total_entries = list->scan_step = 0;
	list->cancelled = false;
	list->rom_dir[0] = list->rom_stem[0] = list->rom_clean[0] = list->ps1_serial[0] = '\0';
	const char *slash = strrchr(rom, '/');
	if (slash && slash > rom && (size_t)(slash - rom) < sizeof list->rom_dir) {
		size_t len = (size_t)(slash - rom);
		if (len == sizeof IMPORT_ROOT - 2 && !strncmp(rom, IMPORT_ROOT, len)) len++;
		memcpy(list->rom_dir, rom, len);
		list->rom_dir[len] = '\0';
	}
	const char *leaf = slash ? slash + 1 : rom;
	const char *dot = strrchr(leaf, '.');
	size_t slen = dot && dot > leaf ? (size_t)(dot - leaf) : strlen(leaf);
	if (slen >= sizeof list->rom_stem) slen = sizeof list->rom_stem - 1;
	memcpy(list->rom_stem, leaf, slen);
	list->rom_stem[slen] = '\0';
	import_clean_stem(list->rom_stem, list->rom_clean, sizeof list->rom_clean);
	if (!strcmp(list->system, "ps1") && tx->io->identity) {
		char name[512];
		if (!tx->io->identity(rom, NULL, name, sizeof name, list->ps1_serial))
			list->ps1_serial[0] = '\0';
	}
}

static void import_scan_all(const transaction *tx, import_list *list)
{
	import_scan_init(tx, list);
	import_ensure_dir(tx->io);
	if (list->old[0]) import_add_found(list, list->old, IMPORT_OLD, IMPORT_OLD, true);
	scan_one_dir(list, BBP_SAVE_IMPORT_DIR, "Import", true, false);
	if (list->rom_dir[0]) {
		scan_one_dir(list, list->rom_dir, "Game folder", false, false);
		char rom_saves[BBG_PATH];
		int n = tx->io->format(rom_saves, sizeof rom_saves, "%s%ssaves", list->rom_dir,
			list->rom_dir[strlen(list->rom_dir) - 1] == '/' ? "" : "/");
		if (n > 0 && n < BBG_PATH) scan_one_dir(list, rom_saves, "Game saves", false, false);
	}
	if (!strcmp(list->system, "gba")) {
		scan_one_dir(list, "sdmc:/3ds/open_agb_firm/saves", "open_agb_firm", false, false);
		scan_one_dir(list, "sdmc:/3ds/mgba", "mGBA", false, false);
		scan_one_dir(list, BBP_SAVES_DIR "/gba", "BreadBox 0.9.5", false, false);
	} else if (!strcmp(list->system, "gb")) {
		scan_one_dir(list, "sdmc:/3ds/mgba", "mGBA", false, false);
		scan_one_dir(list, "sdmc:/3ds/GameYob", "GameYob", false, false);
		scan_one_dir(list, BBP_SAVES_DIR "/gb", "BreadBox 0.9.5", false, false);
	} else if (!strcmp(list->system, "nes")) {
		scan_one_dir(list, "sdmc:/3ds/VirtuaNES", "VirtuaNES", false, false);
		scan_one_dir(list, BBP_SAVES_DIR "/nes", "BreadBox 0.9.5", false, false);
	} else if (!strcmp(list->system, "ps1")) {
		scan_one_dir(list, "sdmc:/3ds/PSX3D/saves", "PSX3D", false, false);
		scan_one_dir(list, BBP_SAVES_DIR, "BreadBox 0.9.5", false, false);
	}
	scan_with_children(list, "sdmc:/retroarch/cores/savefiles", "RetroArch", false);
	scan_with_children(list, "sdmc:/retroarch/savefiles", "RetroArch", false);
	scan_one_dir(list, "sdmc:/gm9/out", "GodMode9", false, false);
	scan_one_dir(list, "sdmc:/saves", "SD saves", false, false);
	scan_with_children(list, "sdmc:/3ds/Checkpoint/saves", "Checkpoint", true);
}

static bool browse_member(const char *name, bool dir, void *ctx)
{
	import_list *list = ctx;
	if (!import_leaf(name)) return true;
	if (dir) {
		if (import_hidden_folder(list->browse_dir, name)) return true;
	} else if (!list->browse_all && !import_ext_ok(list->system, name)) {
		return true;
	}
	size_t len = strlen(name) + 1;
	if (list->count >= IMPORT_BROWSE_MAX || list->pool_used + len > IMPORT_POOL_BYTES) return true;
	unsigned idx = list->count;
	list->off[idx] = (uint16_t)list->pool_used;
	list->is_dir[idx] = dir ? 1 : 0;
	memcpy(list->pool + list->pool_used, name, len);
	list->pool_used += len;
	unsigned start = dir ? 0 : list->folders;
	unsigned at = dir ? list->folders : list->count;
	while (at > start && import_compare(name, list->pool + list->off[list->order[at - 1]]) < 0) at--;
	memmove(list->order + at + 1, list->order + at, (list->count - at) * sizeof *list->order);
	list->order[at] = idx;
	if (dir) list->folders++;
	list->count++;
	return true;
}

static const char *import_tail(const char *p)
{
	while (((unsigned char)*p & 0xc0) == 0x80) p++;
	return p;
}

static bool import_up(char *folder)
{
	char *slash = strrchr(folder, '/');
	if (!slash || !slash[1]) return false;
	if (slash == folder + sizeof IMPORT_ROOT - 2) slash++;
	*slash = 0;
	return true;
}

static bool import_browse(const transaction *tx, import_list *list, const char *start_dir,
	char path[BBG_PATH], char display[BBG_PATH])
{
	const bb_slot_picker *ui = tx->req->picker;
	const bb_save_slots_imports *io = tx->io;
	char folder[BBG_PATH];
	io->format(folder, sizeof folder, "%s", start_dir && start_dir[0] ? start_dir : IMPORT_ROOT);
	bool retry_parent = false;
	for (;;) {
		list->count = list->folders = 0;
		list->pool_used = 0;
		list->browse_dir = folder;
		bool picture = tx->req->action == BB_SLOT_PICTURE;
		list->browse_all = !picture && !strcasecmp(folder, BBP_SAVE_IMPORT_DIR);
		bbfs_rc rc = io->list(folder, browse_member, list);
		if (rc != BBFS_OK) {
			list->count = list->folders = 0;
			if (retry_parent) return false;
			ui->alert("Can't open folder", "BreadBox couldn't read this folder.", false);
			retry_parent = true;
			if (import_up(folder)) continue;
			return false;
		}
		retry_parent = false;
		for (unsigned i = 0; i < list->count; i++) {
			unsigned k = list->order[i];
			list->items[i] = (bb_slot_pick_item){
				.label = list->pool + list->off[k],
				.value = list->is_dir[k] ? ">" : NULL,
				.flags = list->is_dir[k] ? BB_SLOT_PICK_FOLDER : 0
			};
		}
		char title[40];
		const char *plain = !strncmp(folder, IMPORT_ROOT, sizeof IMPORT_ROOT - 1) ?
			folder + sizeof IMPORT_ROOT - 1 : folder;
		size_t plen = strlen(plain);
		if (!plen) strcpy(title, "SD card");
		else if (plen <= 22) io->format(title, sizeof title, "SD card/%s", plain);
		else io->format(title, sizeof title, ".../%s", import_tail(plain + plen - 18));
		int pick = ui->choose(title, list->browse_all ? "IMPORT" : "BROWSE",
			picture ? "No pictures or folders here." : "No saves or folders here.", list->items, (int)list->count, 0);
		if (pick < 0 || (unsigned)pick >= list->count) {
			if (import_up(folder)) continue;
			return false;   /* from SD root -> return to Found saves */
		}
		unsigned k = list->order[pick];
		const char *leaf = list->pool + list->off[k];
		size_t flen = strlen(folder);
		int n = io->format(path, BBG_PATH, "%s%s%s", folder,
			flen && folder[flen - 1] == '/' ? "" : "/", leaf);
		if (n <= 0 || n >= BBG_PATH) {
			ui->alert("Path too long", "Copy the file closer to the top of the SD card.", false);
			continue;
		}
		if (list->is_dir[k]) {
			strcpy(folder, path);
			continue;
		}
		if (!picture && io->last_folder) {
			if (!*io->last_folder) *io->last_folder = io->alloc(BBG_PATH);
			if (*io->last_folder) strcpy(*io->last_folder, folder);
		}
		io->format(display, BBG_PATH, "%s", leaf);
		return true;
	}
}

/* Pure selection. It needs no lease, manifest or save recovery. */
static bbg_result picture_browse(const bb_save_slots_imports *io, bb_slot_request *req)
{
	if (!req->picture || !req->picker || !req->picker->choose || !req->picker->alert ||
	    !io->list || !io->alloc || !io->free || !io->format) return BBG_FAILED;
	import_list *list = io->alloc(sizeof *list);
	if (!list) return BBG_FAILED;
	list->system = "picture";
	char leaf[BBG_PATH];
	transaction tx = {.io = io, .req = req};
	req->confirmed = import_browse(&tx, list, IMPORT_ROOT, req->picture, leaf);
	io->free(list);
	return BBG_OK;
}

static bool import_find(const transaction *tx, import_list *list, char path[BBG_PATH], char display[BBG_PATH])
{
	const bb_slot_picker *ui = tx->req->picker;
	const bb_save_slots_imports *io = tx->io;
	list->picked_old = false;
	import_scan_all(tx, list);
	if (list->cancelled) return false;
	for (;;) {
		unsigned n = 0;
		int row_game = -1, row_import = -1, row_browse = -1;
		if (!list->found_count) {
			list->items[n++] = (bb_slot_pick_item){
				.label = "No saves found", .flags = BB_SLOT_PICK_HEADING | BB_SLOT_PICK_DIM
			};
			list->items[n++] = (bb_slot_pick_item){
				.label = "Put saves in /3ds/BreadBox/Saves/Import",
				.flags = BB_SLOT_PICK_HEADING | BB_SLOT_PICK_DIM
			};
		} else {
			for (unsigned i = 0; i < list->found_count; i++) {
				list->items[n++] = (bb_slot_pick_item){
					.label = list->found[i].name,
					.value = list->found[i].value,
					.flags = 0
				};
			}
		}
		if (list->rom_dir[0]) {
			row_game = (int)n;
			list->items[n++] = (bb_slot_pick_item){
				.label = "This game's folder", .value = ">", .flags = BB_SLOT_PICK_FOLDER
			};
		}
		row_import = (int)n;
		list->items[n++] = (bb_slot_pick_item){
			.label = "Import folder", .value = ">", .flags = BB_SLOT_PICK_FOLDER
		};
		row_browse = (int)n;
		list->items[n++] = (bb_slot_pick_item){
			.label = "Browse SD card...", .value = ">", .flags = BB_SLOT_PICK_FOLDER
		};
		char eyebrow[20];
		if (list->found_count) io->format(eyebrow, sizeof eyebrow, "%u found", list->found_count);
		else strcpy(eyebrow, "IMPORT");
		int pick = ui->choose(UI_IMPORT_FOUND, eyebrow, UI_IMPORT_NONE, list->items, (int)n, 0);
		if (pick < 0 || (unsigned)pick >= n) return false;
		if (list->found_count && (unsigned)pick < list->found_count) {
			const import_found_entry *e = &list->found[pick];
			list->picked_old = e->is_old;
			strcpy(path, e->path);
			const char *leaf = strrchr(path, '/');
			strcpy(display, leaf ? leaf + 1 : e->name);
			return true;
		}
		const char *start_dir = IMPORT_ROOT;
		if (pick == row_game) start_dir = list->rom_dir;
		else if (pick == row_import) start_dir = BBP_SAVE_IMPORT_DIR;
		else if (pick == row_browse && io->last_folder && *io->last_folder) start_dir = *io->last_folder;
		if (import_browse(tx, list, start_dir, path, display)) return true;
	}
}
