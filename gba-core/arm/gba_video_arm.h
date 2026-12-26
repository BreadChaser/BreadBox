/* Compact ARMv6K scanline video kernels for GBA rendering (3DS / ARMv6K Linux). */
#ifndef GBA_VIDEO_ARM_H
#define GBA_VIDEO_ARM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  const uint16_t *map_ptr;     /* +0  */
  const uint16_t *second_ptr;  /* +4  */
  const uint8_t  *tile_base;   /* +8  */
  const uint16_t *paltbl;      /* +12 */
  void           *dest_ptr;    /* +16 */
  int32_t         vflip_off;   /* +20 */
  uint32_t        count;       /* +24 */
  uint32_t        pixel_run;   /* +28 */
  uint32_t        tile_hoff;   /* +32 */
  uint32_t        bg_comb;     /* +36 */
  uint32_t        px_comb;     /* +40 */
  int32_t         dual_off;    /* +44 */
} GbaTextArmArgs;

/* Non-mosaic text BG scanline kernels (4bpp & 8bpp) */
void gba_text_4bpp_full_base_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_full_over_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_stck_base_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_stck_over_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_indx16_base_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_indx16_over_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_indx32_base_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_indx32_over_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_dual_base_arm(const GbaTextArmArgs *a);
void gba_text_4bpp_dual_over_arm(const GbaTextArmArgs *a);

void gba_text_8bpp_full_base_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_full_over_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_stck_base_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_stck_over_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_indx16_base_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_indx16_over_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_indx32_base_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_indx32_over_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_dual_base_arm(const GbaTextArmArgs *a);
void gba_text_8bpp_dual_over_arm(const GbaTextArmArgs *a);

/* RGB565 color-effect compositors (merge_blend with cpu_blend=1, merge_brightness)
 * flags for gba_merge_blend_arm:
 *   bits 0..1: bldtype (0=OBJ_BLEND, 1=BLEND_ONLY, 2=BLEND_BRIGHT, 3=BLEND_DARK)
 *   bit 2:     st_objs (0 or 1)
 *   bit 3:     can_saturate (blend_a + blend_b > 16)
 *   bits 8..12: brightf (0..16) */
void gba_merge_blend_arm(uint16_t *dst, const void *src, uint32_t count,
                         const uint16_t *pal, const void *bp0,
                         const void *bp1, uint32_t flags);

void gba_merge_brightness_arm(uint16_t *srcdst, uint32_t count,
                              const uint16_t *pal, uint32_t y,
                              uint32_t brighten);

#ifdef __cplusplus
}
#endif

#endif /* GBA_VIDEO_ARM_H */
