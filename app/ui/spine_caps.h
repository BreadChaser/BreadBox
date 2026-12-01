/* The capitals a PlayStation spine prints its title in (spine_caps.c). */
#ifndef SPINE_CAPS_H
#define SPINE_CAPS_H
#include <stdbool.h>
#include <3ds.h>

/* The title down a jewel spine in the spine's capitals, centred on `mid` inside [y0, y0 + len] (close-up px), across
 * the spine's middle cx; the largest size that fits, then the name before " - ", then narrowed. Returns false without
 * touching GPU memory when the Room scene is not live, a character has no capital in the face, or the texture cannot
 * be made: the caller sets the title another way. */
bool spine_caps_title(const char *title, float cx, float mid, float y0, float len, u32 ink);
/* The face's texture goes with the shelf's (shelf_scene_release). */
void spine_caps_release(void);

#endif
