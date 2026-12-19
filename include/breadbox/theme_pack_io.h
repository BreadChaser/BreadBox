#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef struct {
 FILE *(*fopen)(const char *, const char *);
 size_t (*fread)(void *, size_t, size_t, FILE *);
 int (*fclose)(FILE *);
 void *(*malloc)(size_t);
 void (*free)(void *);
 int (*snprintf)(char *, size_t, const char *, ...);
 void *(*dir_open)(const char *);
 const char *(*dir_next)(void *);
 void (*dir_close)(void *);
 long (*reg_size)(const char *);
 bool (*is_dir)(const char *);
 int (*active_index)(void);
 void (*log_msg)(const char *, const char *, const char *);
 int (*paper_style)(void);   /* Customize > Paper: -1 = follow the theme, 0..3 = a paper preset (may be NULL) */
 bool (*is_symlink)(const char *);   /* a drop-in that is a link is skipped (may be NULL: none is) */
} bb_theme_pack_io;

void bb_theme_pack_bind(void);
