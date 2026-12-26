#pragma once
#include "box_faces.h"
#include "app_paths.h"
#include <stdint.h>
#include <stddef.h>


/* The shelf owns the callbacks for the duration of the synchronous Options
 * call. A single worker request, including its buffers, belongs to that call. */
enum { BOX_FILES = 10, BOX_MATCHES = 3 };
typedef struct {
 char files[BOX_FILES][PATH_LEN];
 int count, current;
} box_files;
typedef struct {
 int cover;
 float width, height, thickness;
 void (*show)(int face, const uint8_t *pixels, bool automatic);
 void (*refresh)(void);
} box_target;
typedef struct {
 box_target target;
 char game[PATH_LEN], key[PATH_LEN], selected[PATH_LEN];
 char database[160];
 char matches[BOX_MATCHES][256], online[BOX_MATCHES][PATH_LEN];
 box_files faces[3];
 int count, index, stop;
 enum box_face face;
 const char *error;
 bool ok;
 uint8_t *packed, *download;
 size_t bytes;
 int downloaded;
} box_choices;

const char *art_label(int,void *);
const char *art_name(const box_choices *, int face, int index);
int art_total(const box_choices *);
void art_path(box_choices *, int index);
void box_read_choices(void *arg);
void box_read_preview(void *arg);
void box_store_choice(void *arg);
void box_local_files(const char *game, enum box_face face, box_files *files);
uint8_t *box_fetch_picture(const char *url, size_t *length, int *stop);

#ifdef __3DS__
#include "bb_save.h"
bool box_wait(box_choices *,void (*)(void *),void *,bb_later_task *);
bool box_work(box_choices *,void (*)(void *),void *,void (*)(void *));
const char *box_loading(void);
void box_tick(box_choices *,bb_later_task *,int);
#endif
