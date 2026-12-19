#ifndef BB_BIOS_IO_H
#define BB_BIOS_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "bb_bios.h"

typedef struct {
	void *(*dir_open)(const char *path);
	const char *(*dir_next)(void *dp, int *err_out);
	int (*dir_close)(void *dp);
	int (*stat_reg)(const char *path, uint32_t *size_out, uint32_t *mtime_out);
	int (*scope_read_file)(const char *path, bool (*read_fn)(FILE *, void *), void *data);
	uint64_t (*scan_ms)(void);
	unsigned (*io_gba_image_size)(const char *name, uint32_t size);
	bool (*io_gba_classify)(const uint8_t *head, size_t head_len, uint32_t crc, bb_bios_entry *out);
} bb_bios_io;

void bb_bios_bind(void);

#endif
