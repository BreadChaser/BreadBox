/* Box-art matching and cache bookkeeping are resident. The app supplies file I/O. */
#include "boxart.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "boxart_io.h"
#include "cold_code.h"
#include "resident_module.h"
#include "safefile.h"
#include "app_log.h"
#include <stdlib.h>
#include <string.h>

static void boxart_lists_full_log(const char *what, int cap, size_t names_bytes)
{
	log_printf("covers: %s full (%d entries, %u B of names): not kept\n", what, cap, (unsigned)names_bytes);
}

BB_MENU_OBJECT_TEXT_CONST;

static const bb_boxart_io io = {
 .fopen = fopen,
 .fclose = fclose,
 .fgetc = fgetc,
 .fgets = fgets,
 .fprintf = fprintf,
 .fread = fread,
 .fseek = fseek,
 .ftell = ftell,
 .free = free,
 .malloc = malloc,
 .boot_alloc = malloc,
 .realloc = realloc,
 .lists_full = boxart_lists_full_log,
 .safe_begin = safe_begin,
 .safe_finish = safe_finish,
 .safe_recover = safe_recover,
 .safe_worker_note = safe_worker_note,
 .snprintf = snprintf,
 .strcspn = strcspn,
 .strdup = strdup,
 .strtol = strtol,
};

void bb_boxart_bind(void)
{
 bb_resident_exports_get()->boxart->bind(&io);
}

bool boxart_serial_norm(const char *in, char out[10])
{
 return bb_resident_exports_get()->boxart->serial_norm(in, out);
}

bool boxart_serial_from_cnf(const char *cnf, char out[10])
{
 return bb_resident_exports_get()->boxart->serial_from_cnf(cnf, out);
}

bool boxart_disc_serial(const char *path, char out[10])
{
 return bb_resident_exports_get()->boxart->disc_serial(path, out);
}

void boxart_title_key(const char *name, char *out, size_t len)
{
 bb_resident_exports_get()->boxart->title_key(name, out, len);
}

void boxart_sanitize(const char *name, char *out, size_t len)
{
 bb_resident_exports_get()->boxart->sanitize(name, out, len);
}

bool boxart_name_known(const char *names_path, const char *key)
{
 return bb_resident_exports_get()->boxart->name_known(names_path, key);
}

int boxart_candidates(const char *names_path, const char *idx_path, const char *key, const char *serial,
                      char out[][BOXART_NAME], int max)
{
 return bb_resident_exports_get()->boxart->candidates(names_path, idx_path, key, serial, out, max);
}

void boxart_misses_load(const char *path, const char *stamp)
{
 bb_resident_exports_get()->boxart->misses_load(path, stamp);
}

bool boxart_miss_known(const char *key, uint64_t now_ms)
{
 return bb_resident_exports_get()->boxart->miss_known(key, now_ms);
}

void boxart_miss_add(const char *key, uint64_t now_ms)
{
 bb_resident_exports_get()->boxart->miss_add(key, now_ms);
}

void boxart_miss_remove(const char *key)
{
 bb_resident_exports_get()->boxart->miss_remove(key);
}

void boxart_misses_clear(void)
{
 bb_resident_exports_get()->boxart->misses_clear();
}

bool boxart_misses_save(const char *path, const char *stamp)
{
 return bb_resident_exports_get()->boxart->misses_save(path, stamp);
}

void boxart_misses_free(void)
{
 bb_resident_exports_get()->boxart->misses_free();
}

bool boxart_lists_boot(void)
{
 return bb_resident_exports_get()->boxart->lists_boot();
}

bool boxart_stat_get(const char *name, uint32_t *a, uint32_t *b)
{
 return bb_resident_exports_get()->boxart->stat_get(name, a, b);
}

void boxart_stat_set(const char *name, uint32_t a, uint32_t b)
{
 bb_resident_exports_get()->boxart->stat_set(name, a, b);
}

bool boxart_user_get(const char *key, long *size, long *mtime)
{
 return bb_resident_exports_get()->boxart->user_get(key, size, mtime);
}

void boxart_user_set(const char *key, long size, long mtime)
{
 bb_resident_exports_get()->boxart->user_set(key, size, mtime);
}

void boxart_user_clear(const char *key)
{
 bb_resident_exports_get()->boxart->user_clear(key);
}

#else
#include "../../modules/resident/boxart.c"
#endif
