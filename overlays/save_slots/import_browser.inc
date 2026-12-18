/* One bounded window of a directory. The overlay and all its
 * row pointers expire on return. Only the app owns the session path. */
#define IMPORT_OLD "Earlier save"
#define IMPORT_ROOT "sdmc:/"
enum { IMPORT_LIMIT = 40, IMPORT_PAGE = 4, IMPORT_ROW = 24 };
typedef struct {
	unsigned count, folders, visited, base;
	bool more, browse, after_dir, picked_old;
	char old[BBG_PATH];
	char after[BBG_PATH];
	char names[IMPORT_LIMIT][BBG_PATH];
	unsigned order[IMPORT_LIMIT];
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

/* Keep the smallest 40 entries beyond the last window. The drop-in
 * list preserves directory order, so it can stop after one lookahead. */
static bool import_member(const char *name, bool dir, void *context)
{
	import_list *list = context;
	if (!import_leaf(name) || strlen(name) >= BBG_PATH ||
	    (dir && (!list->browse || !strcasecmp(name, "Nintendo 3DS") ||
	    !strcasecmp(name, "System Volume Information")))) return true;
	if (!list->browse) {
		if (list->visited++ < list->base) return true;
	} else if (list->base && (dir != list->after_dir ? dir :
	           import_compare(name, list->after) <= 0)) return true;
	unsigned at = dir ? list->folders : list->count, index = list->count;
	if (list->browse) {
		unsigned start = dir ? 0 : list->folders;
		while (at > start && import_compare(name, list->names[list->order[at-1]]) < 0) at--;
	}
	if (index == IMPORT_LIMIT) {
		list->more = true;
		if (at == index) return list->browse;
		if (list->folders == index) list->folders--;
		index = list->order[--list->count];
	}
	memmove(list->order + at + 1, list->order + at, (list->count - at) * sizeof *list->order);
	strcpy(list->names[index], name);
	list->order[at] = index;
	list->folders += dir;
	list->count++;
	return true;
}

/* The FAT leaf is already UTF-8. Retain the row number even when the
 * console has no glyphs for the name, and keep the extension visible. */
static const char *import_tail(const char *p)
{
	while (((unsigned char)*p & 0xc0) == 0x80) p++;
	return p;
}

static bool import_non_ascii(const char *s)
{
	while (*s && (unsigned char)*s < 128) s++;
	return *s != 0;
}

static void import_row(char row[IMPORT_ROW], const char *name, bool folder, unsigned number)
{
	size_t len = strlen(name);
	int n = bb_save_slots_io->format(row, IMPORT_ROW, "#%u ", number);
	if (len + folder + n < IMPORT_ROW) strcpy(row + n, name);
	else {
		int keep = IMPORT_ROW - n - 9 - folder;
		while (keep > 0 && ((unsigned char)name[keep] & 0xc0) == 0x80) keep--;
		bb_save_slots_io->format(row + n, IMPORT_ROW - n, "%.*s...%s",
			keep, name, import_tail(name + len - 5));
	}
	if (folder) strcpy(row + strlen(row), "/");
}

/* The shared picker accepts six 23-byte labels. A page never rereads
 * the folder. Return count for Browse, -1 for Back, or -2 to refill. */
static int import_page(const bb_slot_picker *ui, import_list *list, const char *folder)
{
	char title[32] = UI_IMPORT_TITLE;
	const char *message = "Choose a file from Saves/Import.\n\n";
	if (list->browse) {
		const char *plain = folder + sizeof IMPORT_ROOT - 1;
		size_t n = strlen(plain);
		bb_save_slots_io->format(title, sizeof title, "SD card%s%s",
			n > 15 ? "/..." : n ? "/" : "", n > 15 ? import_tail(plain + n - 12) : plain);
		message = "";
	} else if (list->old[0] && !list->base) message = "";
	else if (!list->count) message = "No files in Saves/Import.\n\n";
	for (unsigned first = 0;;) {
		unsigned n = list->count - first;
		if (n > IMPORT_PAGE) n = IMPORT_PAGE;
		char names[IMPORT_PAGE][IMPORT_ROW];
		const char *rows[IMPORT_PAGE + 2];
		for (unsigned i = 0; i < n; i++) {
			unsigned k = first + i;
			import_row(names[i], list->names[list->order[k]], k < list->folders, list->base + k + 1);
			rows[i] = names[i];
		}
		unsigned total = n;
		if (list->base || list->count > IMPORT_PAGE) rows[total++] = list->more || first + n < list->count ? "Next page" : "First page";
		if (!list->browse) rows[total++] = "Browse SD card";
		if (!total) {
			const char *back[] = {"Back"};
			ui->pick(title, "No files or folders here.\n\n", back, 1, 0);
			return -1;
		}
		int pick = ui->pick(title, message, rows, total, 0);
		if (pick < 0 || (unsigned)pick >= total) return -1;
		if ((unsigned)pick < n) return first + pick;
		if (!list->browse && (unsigned)pick == total - 1) return list->count;
		first += n;
		if (first == list->count) {
			if (list->more) {
				strcpy(list->after, list->names[list->order[first-1]]);
				list->after_dir = first == list->folders;
				list->base += first;
			} else list->base = 0;
			return -2;
		}
	}
}

static bool import_up(char *folder)
{
	char *slash = strrchr(folder, '/');
	if (!slash || !slash[1]) return false;
	if (slash == folder + sizeof IMPORT_ROOT - 2) slash++;
	*slash = 0;
	return true;
}

static bool import_find(const transaction *tx, import_list *list, char path[BBG_PATH], char display[BBG_PATH], unsigned *number)
{
	const bb_slot_picker *ui = tx->req->picker;
	const bb_save_slots_imports *io = tx->io;
	char folder[BBG_PATH] = BBP_SAVE_IMPORT_DIR;
	bool browse = false, retry_parent = false;
	list->base = 0;
	list->picked_old = false;
	for (;;) {
		list->visited = list->folders = list->count = 0;
		list->more = false;
		list->browse = browse;
		/* Include the extra file in the inbox window and its pagination, never in SD browsing. */
		bool old = !browse && list->old[0];
		if (old) import_member(IMPORT_OLD, false, list);
		bbfs_rc rc = io->list(folder, import_member, list);
		if (rc != BBFS_OK) {
			list->count = list->folders = list->base = list->visited = 0;
			if (old) import_member(IMPORT_OLD, false, list);
			list->more = false;
			if (retry_parent) return false;   /* card gone: one alert, no walk up the tree */
			if (browse || rc != BBFS_ABSENT)
				ui->alert("Can't open folder", "BreadBox couldn't read this folder.", false);
			if (browse) {
				retry_parent = true;
				if (import_up(folder)) continue;
				return false;
			}
		}
		retry_parent = false;
		int pick = import_page(ui, list, folder);
		if (pick == -2) continue;
		*number = list->base + pick + 1;
		list->base = 0;
		if (pick < 0) {
			if (browse && import_up(folder)) continue;
			return false;
		}
		if ((unsigned)pick == list->count) {
			browse = true;
			strcpy(folder, io->last_folder && *io->last_folder ? *io->last_folder : IMPORT_ROOT);
			continue;
		}
		if (old && *number == 1) {
			list->picked_old = true;
			strcpy(path, list->old);
			strcpy(display, strrchr(path, '/') + 1);
			return true;
		}
		const char *leaf = list->names[list->order[pick]];
		int n = io->format(path, BBG_PATH, "%s%s%s", folder, folder[strlen(folder)-1] == '/' ? "" : "/", leaf);
		if (n <= 0 || n >= BBG_PATH) {
			ui->alert("Path too long", "Copy the file closer to the top of the SD card.", false);
			continue;
		}
		if ((unsigned)pick < list->folders) {
			if (!strcasecmp(path, BBP_SAVES_DIR)) {
				ui->alert("BreadBox saves", "Use the Import list to open Saves/Import.", false);
				continue;
			}
			strcpy(folder, path);
			continue;
		}
		if (browse && io->last_folder) {
			if (!*io->last_folder) *io->last_folder = io->alloc(BBG_PATH);
			if (*io->last_folder) strcpy(*io->last_folder, folder);
		}
		strcpy(display, leaf);
		return true;
	}
}
