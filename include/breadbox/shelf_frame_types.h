/* Pure data types for shelf_frame (shared between app/ui/shelf_frame.h and
 * include/breadbox/resident_module.h so resident.bbm exports stay strongly typed).
 * GPL-2.0-or-later. */
#ifndef BB_SHELF_FRAME_TYPES_H
#define BB_SHELF_FRAME_TYPES_H
#include "bb_system.h"

typedef float (*shelf_frame_measure)(void *ctx, const char *text, float px);
typedef struct { char text[BB_TITLE_LEN]; float px, squeeze, start, across, width; } shelf_frame_line;
typedef struct { int lines; shelf_frame_line line[2]; } shelf_frame_set;
typedef float (*shelf_frame_step_measure)(void *ctx, const char *text, int size);

#endif
