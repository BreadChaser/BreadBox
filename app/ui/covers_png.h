#ifndef PSX3D_COVERS_PNG_H
#define PSX3D_COVERS_PNG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Opaque RGBA8 (R in the top byte), area-averaged in linear light to fit
 * max x max with the picture's own aspect (never enlarged); *ow x *oh is its
 * size. Transparent pixels are flattened onto the library's card colour.
 * Caller frees. */
uint32_t *covers_png_decode(const void *data, size_t len, const char *file, int max, int *ow, int *oh);
bool covers_lane_read_stopped(void);
/* NULL uses cover lane cancellation for file scans. A preview owns its flag until return. */
uint32_t *covers_memory_scan(const void *data, size_t len, int max, int *ow, int *oh, const int *stop);
uint32_t *box_scan(const char *file, int max, int *ow, int *oh, const int *stop);
uint32_t *covers_scan_decode(const char *file, int max, int *ow, int *oh, const int *stop);
/* A logo or mark: straight-alpha RGBA8 (R in the top byte), area-averaged with
 * premultiplied alpha to fit max x max with its own aspect (never enlarged).
 * Transparency is kept. Caller frees. NULL on a missing or broken file. */
uint32_t *covers_mark_decode(const char *file, int max, int *ow, int *oh);
#endif
