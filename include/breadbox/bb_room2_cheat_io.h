#pragma once

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bb_paths.h"
#include "safefile.h"

typedef struct {
 int *(*error)(void);
 __typeof__(fopen) *fopen;
 __typeof__(fread) *fread;
 __typeof__(fseek) *fseek;
 __typeof__(ftell) *ftell;
 __typeof__(fclose) *fclose;
 __typeof__(fgetc) *fgetc;
 __typeof__(fgets) *fgets;
 __typeof__(ferror) *ferror;
 __typeof__(feof) *feof;
 __typeof__(toupper) *toupper;
 __typeof__(fileno) *fileno;
 __typeof__(fstat) *fstat;
 __typeof__(fprintf) *fprintf;
 __typeof__(fputs) *fputs;
 __typeof__(fwrite) *fwrite;
 __typeof__(mkdir) *mkdir;
 __typeof__(strdup) *strdup;
 __typeof__(strncpy) *strncpy;
 __typeof__(strpbrk) *strpbrk;
 __typeof__(remove) *remove;
 __typeof__(bsearch) *bsearch;
 __typeof__(qsort) *qsort;
 __typeof__(snprintf) *snprintf;
 __typeof__(sscanf) *sscanf;
 unsigned long (*crc32)(unsigned long, const unsigned char *, unsigned int);
 int (*uncompress)(unsigned char *, unsigned long *, const unsigned char *, unsigned long);
 __typeof__(bbp_make_folders) *bbp_make_folders;
 __typeof__(bbp_path) *bbp_path;
 __typeof__(safe_begin) *safe_begin;
 __typeof__(safe_finish) *safe_finish;
 __typeof__(safe_recover) *safe_recover;
 __typeof__(safe_text_open) *safe_text_open;
 __typeof__(safe_text_recover_prepare) *safe_text_recover_prepare;

#if BB_PROGRESS_PATHS
 __typeof__(bbp_playthrough_path) *bbp_playthrough_path;
#else
 void *bbp_playthrough_path;
#endif
} bb_room2_cheat_io;
