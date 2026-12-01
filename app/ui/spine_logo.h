#ifndef BB_SPINE_LOGO_H
#define BB_SPINE_LOGO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Logo files and textures are horizontal. The shelf rotates them when it bakes a cell.
 * Each packed texture holds the logo and its one-texel outline, with transparent borders. */
#define SPINE_LOGO_W 176
#define SPINE_LOGO_H 38
#define SPINE_LOGO_MAX_BYTES (256u * 128u * 2u)
#define SPINE_LOGO_SLOTS 34
/* Preserve the previous aggregate linear-memory ceiling. */
#define SPINE_LOGO_CACHE_BYTES (SPINE_LOGO_SLOTS * 32u * 1024u)

typedef struct {
	uint8_t *data;
	uint16_t w, h;
	uint8_t light, publisher;
} spine_logo_pixels;

enum spine_logo_answer { SPINE_LOGO_FOUND, SPINE_LOGO_MISSING, SPINE_LOGO_RETRY, SPINE_LOGO_STOP };
typedef enum spine_logo_answer (*spine_logo_ask)(void *, int source, const char *, spine_logo_pixels *);

unsigned spine_logo_extent(unsigned n);
size_t spine_logo_bytes(unsigned w, unsigned h);
// refused (may be NULL): the picture itself cannot be used (too large, damaged, no ink), not a lack of memory
bool spine_logo_decode(const char *file, spine_logo_pixels *out, bool *refused);
enum spine_logo_answer spine_logo_search(char names[][256], int n, bool raw_first,
                                         spine_logo_ask ask, void *context, spine_logo_pixels *out);

#endif
