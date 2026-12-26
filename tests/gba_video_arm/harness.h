/* Shared state struct for differential comparison between REAL C++ video.cc
 * (compiled with -DGBA_VIDEO_C_REF) and production ARMv6K video.cc + gba_video_arm.S. */
#ifndef GBA_VIDEO_ARM_HARNESS_H
#define GBA_VIDEO_ARM_HARNESS_H

#include <stdint.h>

typedef struct {
  uint16_t io[512];
  uint16_t oam[512];
  uint16_t pal[512];
  uint8_t  vram_data[96 * 1024];
  int32_t  affine_x[2];
  int32_t  affine_y[2];
  uint32_t stereo_strength;
  int      cpu_blend;
  int      lim;
} GbaVideoCase;

#ifdef __cplusplus
extern "C" {
#endif

void ref_render_frame(const GbaVideoCase *c, uint16_t *left_out, uint16_t *right_out,
                      unsigned start_row, unsigned end_row);
void arm_render_frame(const GbaVideoCase *c, uint16_t *left_out, uint16_t *right_out,
                      unsigned start_row, unsigned end_row);

void ref_render_single_row(const GbaVideoCase *c, uint16_t *row_out,
                           unsigned start, unsigned end, unsigned enable_flags);
void arm_render_single_row(const GbaVideoCase *c, uint16_t *row_out,
                           unsigned start, unsigned end, unsigned enable_flags);

#ifdef __cplusplus
}
#endif

#ifdef BB_GBA_RELAYOUT_TEST
unsigned text_kernel_calls();
bool check_kernel_coverage();
#endif

#endif /* GBA_VIDEO_ARM_HARNESS_H */
