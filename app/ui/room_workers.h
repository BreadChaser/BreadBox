/* Internal contracts between Home-only room/home/doodle code (home.bbh)
 * and the app-owned worker helpers kept in BreadBox.elf.
 * room_tv_bake.c, room_walls_scan.c, and app_doodle_load_worker keep bb_index
 * and BB_JOB_ROOM_BOARD free of home.bbh function pointers; room_hands.c
 * (bb_later_do_first/bb_later_read_first) and room_walls.c (bb_later_read)
 * rely on bb_launch_take_prepared() / bb_home_image_release() draining
 * bb_later before home.bbh unmaps. GPL-2.0-or-later. */
#ifndef BB_ROOM_WORKERS_H
#define BB_ROOM_WORKERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "doodle.h"

#if defined(__3DS__) && defined(__arm__)
#include <3ds.h>
#include <citro3d.h>
#include <tex3ds.h>

typedef struct bb_room_tv_job {
	unsigned serial;
	int done;
	bool ok, snow, source;
	u16 *pixels, *tiled, *texture;
	C3D_Tex tex;
	Tex3DS_SubTexture sub;
} bb_room_tv_job;

void room_tv_tile16(u16 *dst, const u16 *src, int w, int h);
bool bb_room_tv_defer(bb_room_tv_job *j);
void room_scene_tv_maps_release(void);
#endif

unsigned bb_room_walls_board_gen(void);
bool bb_room_walls_scan_pending(void);
void bb_room_walls_requeue_deferred_scan(void);

typedef struct bb_doodle_job {
	unsigned gen;
	int st;                        /* 0 running, 1 done empty, 2 done loaded, -1 cancelled, -2 read failed */
	char key[DOODLE_KEY_MAX];
	doodle_t d;
} bb_doodle_job;

bool bb_doodle_load_defer(bb_doodle_job *j);

#endif
