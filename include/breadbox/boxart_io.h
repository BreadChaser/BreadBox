#pragma once
#include "boxart.h"
#include <stdio.h>

typedef struct {
 FILE *(*fopen)(const char *, const char *);
 int (*fclose)(FILE *);
 int (*fgetc)(FILE *);
 char *(*fgets)(char *, int, FILE *);
 int (*fprintf)(FILE *, const char *, ...);
 size_t (*fread)(void *, size_t, size_t, FILE *);
 int (*fseek)(FILE *, long, int);
 long (*ftell)(FILE *);
 void (*free)(void *);
 void *(*malloc)(size_t);
 void *(*boot_alloc)(size_t);
 void *(*realloc)(void *, size_t);
 void (*lists_full)(const char *, int, size_t);
 FILE *(*safe_begin)(const char *);
 bool (*safe_finish)(FILE *, const char *, bool);
 void (*safe_recover)(const char *);
 void (*safe_worker_note)(size_t);
 int (*snprintf)(char *, size_t, const char *, ...);
 size_t (*strcspn)(const char *, const char *);
 char *(*strdup)(const char *);
 long (*strtol)(const char *, char **, int);
} bb_boxart_io;
