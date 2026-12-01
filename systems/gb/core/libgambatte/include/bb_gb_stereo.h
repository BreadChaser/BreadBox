#ifndef BB_GB_STEREO_H
#define BB_GB_STEREO_H

#include <stdint.h>

enum { BB_GB_STEREO_WIDTH = 160, BB_GB_STEREO_HEIGHT = 144, BB_GB_STEREO_TEXTURE = 256,
       BB_GB_STEREO_EDGE = 8 };
enum { BB_GB_STEREO_REQUEST = 0x42424730, BB_GB_STEREO_COMPLETE };
enum { BB_GB_WINDOW = 1, BB_GB_BG_BLOCKS = 2, BB_GB_BG_PRIORITY = 4,
       BB_GB_OBJ = 8, BB_GB_OBJ_BEHIND = 16 };

typedef struct {
 uint16_t base[BB_GB_STEREO_WIDTH], object[BB_GB_STEREO_WIDTH];
 uint8_t flags[BB_GB_STEREO_WIDTH];
 uint16_t edge[BB_GB_STEREO_EDGE];
 uint8_t edge_flags[BB_GB_STEREO_EDGE];
} bb_gb_stereo_row;

/* Linear GPU input. GX converts each padded plane to tiled texture order. */
typedef struct {
 uint16_t base[BB_GB_STEREO_TEXTURE][BB_GB_STEREO_TEXTURE];
 uint16_t object[BB_GB_STEREO_TEXTURE][BB_GB_STEREO_TEXTURE];
 uint16_t flags[BB_GB_STEREO_TEXTURE][BB_GB_STEREO_TEXTURE];
} bb_gb_stereo_planes;

typedef struct {
 uint16_t *right;
 bb_gb_stereo_row *row;
 unsigned strength;
 bb_gb_stereo_planes *planes;
} bb_gb_stereo_request;

#ifdef __cplusplus
namespace gambatte {
void gbStereoBegin(const bb_gb_stereo_request &);
bool gbStereoEnd();
}
#endif
#endif
