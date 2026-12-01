#pragma once
/* One highlight from the room's key light on the spines (box_light.c). */
#ifndef BB_SHELF_FLAT_LOOK
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
bool box_light_open(void);    /* with the room's own program; false: no memory, the spines are drawn unlit */
void box_light_close(void);
/* Around one spine batch: true = bound (call box_light_end after the draw, with the room's program). */
bool box_light_begin(bool plastic);
void box_light_end(shaderProgram_s *room);
#endif
