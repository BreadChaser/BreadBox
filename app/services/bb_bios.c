/* BIOS catalogue is resident. The app supplies directory/stat/clock/GBA hooks. */
#include "bb_bios.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "bb_bios_io.h"
#include "cold_code.h"
#include "config_scope.h"
#include "resident_module.h"
#include <3ds.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>

BB_MENU_OBJECT_TEXT_CONST;

static const bb_bios_catalog_api *bios_mod;

static void *bios_io_dir_open(const char *path) { return opendir(path); }
static const char *bios_io_dir_next(void *dp, int *err_out)
{
 errno = 0;
 struct dirent *ent = readdir((DIR *)dp);
 *err_out = errno;
 return ent ? ent->d_name : NULL;
}
static int bios_io_dir_close(void *dp) { return closedir((DIR *)dp); }
static int bios_io_stat_reg(const char *path, uint32_t *size_out, uint32_t *mtime_out)
{
 struct stat st;
 if (stat(path, &st)) return errno == ENOENT ? 0 : -1;
 if (!S_ISREG(st.st_mode) || (uint64_t)st.st_size > UINT32_MAX) return 0;
 *size_out = (uint32_t)st.st_size;
 *mtime_out = (uint32_t)st.st_mtime;
 return 1;
}
static int bios_io_scope_read(const char *path, bool (*read_fn)(FILE *, void *), void *data)
{
 return (int)bb_scope_read_file(path, read_fn, data);
}
static uint64_t bios_io_scan_ms(void) { return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000); }

static const bb_bios_io io = {
 .dir_open = bios_io_dir_open,
 .dir_next = bios_io_dir_next,
 .dir_close = bios_io_dir_close,
 .stat_reg = bios_io_stat_reg,
 .scope_read_file = bios_io_scope_read,
 .scan_ms = bios_io_scan_ms,
 .io_gba_image_size = bb_gba_bios_image_size,
 .io_gba_classify = bb_bios_classify_gba,
};

void bb_bios_bind(void)
{
 bios_mod = bb_resident_exports_get()->bios_catalog;
 bios_mod->bind(&io);
}

void bb_bios_refresh(void) { bios_mod->refresh(NULL); }
void bb_bios_settings_begin(void) { bios_mod->settings_begin(); }
void bb_bios_forget(void) { bios_mod->forget(); }
void bb_bios_recheck_file(uint32_t crc) { bios_mod->recheck_file(crc); }
const char *bb_bios_label(bb_bios_system system, int value) { return bios_mod->label(system, value); }
static const bb_bios_entry *bb_bios_next(bb_bios_system system, unsigned *cursor, bool *incomplete)
{ return bios_mod->next(system, cursor, incomplete); }
bool bb_bios_from_text(const char *text, int *value) { return bios_mod->from_text(text, value); }
const char *bb_bios_to_text(int value, char out[9]) { return bios_mod->to_text(value, out); }
const bb_bios_entry *bb_bios_resolve_other(bb_bios_system system, int value, unsigned region,
                                           const bb_bios_entry *exclude)
{
 return bios_mod->resolve_other(system, value, region, exclude);
}
const bb_bios_entry *bb_bios_resolve(bb_bios_system system, int value, unsigned region)
{
 return bios_mod->resolve(system, value, region);
}
void bb_bios_validate_gba(const char *name) { bios_mod->validate_gba(name); }
bool bb_bios_prepare_launch(bb_bios_system system, int value) { return bios_mod->prepare_launch(system, value); }

#else
#include "../../modules/resident/bb_bios.c"
#endif

#include <stdlib.h>
#include <string.h>

/* Compare leaf names only. Numeric runs are compared by significant
 * length and digits, so even a 50-digit number cannot overflow. */
static int file_order(const char *a, const char *b)
{
	const char *slash = strrchr(a, '/');
	if (slash) a = slash + 1;
	slash = strrchr(b, '/');
	if (slash) b = slash + 1;
	while (*a && *b) {
		if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
			while (*a == '0') a++;
			while (*b == '0') b++;
			const char *aa = a, *bb = b;
			while (*a >= '0' && *a <= '9') a++;
			while (*b >= '0' && *b <= '9') b++;
			int d = (int)(a - aa) - (int)(b - bb);
			if (!d) d = memcmp(aa, bb, a - aa);
			if (d) return d;
		} else {
			int x = (unsigned char)*a++, y = (unsigned char)*b++;
			if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
			if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
			if (x != y) return x - y;
		}
	}
	return (unsigned char)*a - (unsigned char)*b;
}

/* Never change the catalogue's boot preference order. */
static unsigned sorted_files(bb_bios_system system, const bb_bios_entry **files, const char **notice)
{
	unsigned cursor = 0, n = 0;
	bool incomplete;
	const bb_bios_entry *entry;
	while ((entry = bb_bios_next(system, &cursor, &incomplete)) && n < BB_BIOS_LIST_MAX) {
		unsigned at = n++;
		while (at && file_order(entry->file, files[at - 1]->file) < 0) {
			files[at] = files[at - 1];
			at--;
		}
		files[at] = entry;
	}
	if (notice) *notice = incomplete ? "Search incomplete" : entry ? "First 128 files" : NULL;
	return n;
}

const char *bb_bios_row_label(bb_bios_system system, int value)
{
	const char *label = bb_bios_label(system, value);
	if (strstr(label, "..")) {
		const bb_bios_entry *e = bb_bios_resolve(system, value, 0);
		if (e && e->crc == (uint32_t)value) return e->file;
	}
	return label;
}

/* Keep every path in the picker. Identical copies share one persisted checksum. */
void bb_bios_choices(bb_bios_system system, int value, bb_setting_list *list)
{
	const bb_bios_entry *files[BB_BIOS_LIST_MAX];
#ifdef BB_USE_RESIDENT_MODULE
	bios_mod->refresh(&list->stop);
#else
	refresh_catalog(&list->stop);
#endif
	unsigned n = sorted_files(system, files, &list->notice);
	list->current = -1;
	list->count = 0;
	list->items = calloc(n + 2, sizeof(*list->items));
	if (!list->items) return;
	for (int i = 0; i < 2; i++)
		list->items[i] = (bb_setting_option){bb_bios_label(system, i), i};
	for (unsigned i = 0; i < n; i++) {
		const bb_bios_entry *e = files[i];
		const char *name = e->name;
		if (strstr(name, "..") || (system == BB_BIOS_GBA && !bb_gba_bios_retail(e->crc))) name = e->file;
		for (unsigned j = 0; j < n; j++)
			if (j != i && !strcmp(e->name, files[j]->name)) name = e->file;
		list->items[i + 2] = (bb_setting_option){name, (int)e->crc};
	}
	list->count = (int)n + 2;
	for (int i = 0; i < list->count; i++)
		if (list->items[i].value == value) { list->current = i; break; }
}

int bb_bios_step(bb_bios_system system, int value, int direction)
{
	int previous = BB_BIOS_BUILTIN;
	const bb_bios_entry *files[BB_BIOS_LIST_MAX];
	unsigned n = sorted_files(system, files, NULL);
	for (unsigned i = 0; i < n; i++) {
		const bb_bios_entry *e = files[i];
		unsigned j = 0;
		while (j < i && files[j]->crc != e->crc) j++;
		if (j < i) continue;
		int current = (int)e->crc;
		if (direction < 0 && current == value) return previous;
		if (direction >= 0 && previous == value) return current;
		previous = current;
	}
	if (direction < 0) return value == BB_BIOS_BUILTIN ? BB_BIOS_AUTOMATIC : previous;
	return previous == value ? BB_BIOS_AUTOMATIC : BB_BIOS_BUILTIN;
}
