#ifndef BB_DOODLE_STORE_IO_H
#define BB_DOODLE_STORE_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "safefile.h"

typedef struct {
	const char *(*root_dir)(void);
	bool (*family_blocked)(bool write_probe);
	void *(*dir_open)(const char *path);
	const char *(*dir_next)(void *dp);
	int (*dir_close)(void *dp);
	void *(*safe_load)(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);
	bool (*safe_write)(const char *path, const safe_format_t *fmt, const void *data, bool keep);
	void (*safe_remove)(const char *path);
	safe_name_t (*safe_name)(const char *path, long *size);
	void (*safe_release)(void *p);
	safe_name_t (*candidates)(const char *, unsigned *);
} bb_doodle_store_io;

void bb_doodle_store_bind(void);

#endif
