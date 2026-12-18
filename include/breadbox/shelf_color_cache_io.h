#ifndef BB_SHELF_COLOR_CACHE_IO_H
#define BB_SHELF_COLOR_CACHE_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Portable mirror of box_color (app/ui/shelf_color_cache.h), verified by _Static_assert. */
typedef struct {
	const void *system;
	uint64_t key;
	uint32_t color, accent;
	bool nocover, logo, old;
} bb_shelf_box_color;

typedef struct {
	const void *system;
	const char *key;
	uint32_t color, accent;
	bool nocover, logo;
} bb_shelf_box_info;

typedef struct {
	void *(*linear_alloc)(size_t bytes);
	void (*linear_free)(void *ptr);
	bool (*index_cancelled)(void);
	bool (*index_defer_low)(void (*fn)(void *), void *arg);
	unsigned (*system_count)(void);
	const void *(*system_at)(unsigned index);
	const char *(*system_id)(const void *sys);
	void (*box_info)(const void *boxes, int index, bb_shelf_box_info *out);
} bb_shelf_color_cache_io;

void bb_shelf_color_cache_bind(void);

#endif
