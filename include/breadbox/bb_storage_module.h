/* Boot storage migration uses the app's filesystem and per-thread errno. */
#ifndef BB_STORAGE_MODULE_H
#define BB_STORAGE_MODULE_H

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include "bb_paths.h"
#include "bb_system.h"

typedef struct {
	int *(*error)(void);
	int (*format)(char *, size_t, const char *, ...);
	int (*make_dir)(const char *, mode_t);
	int (*stat_file)(const char *, struct stat *);
	int (*rename_file)(const char *, const char *);
	DIR *(*open_dir)(const char *);
	struct dirent *(*read_dir)(DIR *);
	int (*close_dir)(DIR *);
	FILE *(*open_file)(const char *, const char *);
	size_t (*read_file)(void *, size_t, size_t, FILE *);
	int (*file_end)(FILE *);
	int (*file_error)(FILE *);
	int (*close_file)(FILE *);
	bool (*extension)(const bb_system_t *, const char *);
	int (*path)(char *, size_t, bbp_kind, const bbp_game *, unsigned, const char *);
	void *(*realloc_mem)(void *, size_t);
	void (*free_mem)(void *);
} bb_storage_io;

typedef bool (*bb_storage_prepare_fn)(const bb_storage_io *, const bb_system_t *const *, unsigned);

#endif
