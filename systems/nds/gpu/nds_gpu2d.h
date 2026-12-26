/* Nintendo DS M4 GPU 2D renderer: scanline snapshot planner, dirty-cached BG/OBJ surfaces,
 * window/blend composition, host software-PICA oracle verifier, and 3DS PICA200 backend.
 * GPL-2.0-or-later. Written cleanly from GBATEK "DS Video" and BreadBox's PICA200 conventions. */
#ifndef BB_NDS_GPU2D_H
#define BB_NDS_GPU2D_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_internal.h"

#define NDS_G2D_MAX_BANDS   BB_NDS_SCREEN_H
#define NDS_G2D_MAX_SPRITES 128u

/* Per-scanline PPU register snapshot captured at start_hblank (0..191). */
typedef struct {
	uint16_t powcnt1;
	uint32_t dispcnt;
	uint16_t bgcnt[4];
	uint16_t bghofs[4], bgvofs[4];
	int16_t  bgpa[2], bgpb[2], bgpc[2], bgpd[2];
	int32_t  ref_x[2], ref_y[2];
	int32_t  ref_x_mos[2], ref_y_mos[2];
	uint16_t winh[2], winv[2], winin, winout;
	uint16_t mosaic;
	uint16_t bldcnt, bldalpha, bldy;
	uint16_t master_bright;
	uint16_t backdrop;       /* BGR555 palette[eng][0] snapshot */
	bool     cpu_done;       /* true if mid-frame memory write forced early CPU render of this line */
} nds_g2d_line;

/* Contiguous scanline band [y0, y1) sharing identical PPU registers and linear affine step. */
typedef struct {
	nds_g2d_line st;
	uint16_t y0, y1;
	bool     cpu_fallback;
	bool     pica_native;    /* true if directly draw-able via PICA200 textured quads without SW blend */
} nds_g2d_band;

/* Dirty-cached decoded BG layer surface (BGR555 + bit15 opaque alpha). */
typedef struct {
	bool     valid;
	bool     is_affine;
	bool     is_ext;
	bool     wrap;
	uint8_t  bg_mode;
	uint16_t bgcnt;
	uint32_t dispcnt_key;    /* char/scr base + extpal + disp_mode bits */
	uint32_t vram_ver;
	uint32_t pal_ver;
	uint32_t extpal_ver;
	uint16_t w, h;
	uint16_t *pixels;        /* w * h BGR555+A1; bit15=1 opaque, 0 transparent */
	size_t   cap_px;
	uint32_t tex_gen;        /* bumped whenever pixels change (for PICA200 texture upload) */
} nds_g2d_bg_tex;

/* Decoded sprite quad descriptor referencing engine's obj_pool (BGR555 + bit15 opaque alpha). */
typedef struct {
	int16_t  sx, sy;
	uint8_t  w, h, bw, bh;
	uint8_t  prio;           /* 0..3 */
	uint8_t  mode;           /* 0=normal, 1=semi-transparent, 2=objwin, 3=bitmap */
	bool     affine;
	bool     hflip, vflip;
	bool     mosaic;
	int16_t  pa, pb, pc, pd;
	uint32_t pix_off;        /* pixel offset into obj_cache.pool */
} nds_g2d_sprite;

typedef struct {
	bool     valid;
	uint32_t dispcnt_key;    /* OBJ mapping/boundary/extpal bits */
	uint32_t oam_ver;
	uint32_t vram_ver;
	uint32_t pal_ver;
	uint32_t extpal_ver;
	unsigned count;
	bool     has_semi;
	nds_g2d_sprite sprites[NDS_G2D_MAX_SPRITES];
	uint16_t *pool;
	size_t   pool_used;
	size_t   pool_cap;
	uint32_t tex_gen;
} nds_g2d_obj_cache;

typedef struct {
	uint64_t frames;
	uint64_t gpu_bands;
	uint64_t pica_native_bands;
	uint64_t cpu_fallback_lines;
	uint64_t bg_rebuilds;
	uint64_t bg_hits;
	uint64_t obj_rebuilds;
	uint64_t obj_hits;
} nds_g2d_stats;

typedef struct nds_g2d {
	nds_g2d_line      lines[2][BB_NDS_SCREEN_H];
	bool              line_same[2][BB_NDS_SCREEN_H];
	bool              line_has_prev[2];
	uint32_t          last_ppu_ver[2];
	uint32_t          last_pal_ver[2];
	unsigned          captured_y[2];
	bool              frame_prepared;
	nds_g2d_band      bands[2][NDS_G2D_MAX_BANDS];
	unsigned          band_count[2];
	nds_g2d_bg_tex    bg_tex[2][4];
	nds_g2d_bg_tex    lcdc_tex;
	nds_g2d_obj_cache obj[2];
	bool              has_semi_3d;
	uint16_t          out_fb[2][BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	nds_g2d_stats     stats;
} nds_g2d;

/* Planner & dirty-cached surface builder (nds_gpu2d_plan.c) */
nds_g2d *nds_g2d_create(bb_nds *nds);
void nds_g2d_destroy(bb_nds *nds, nds_g2d *g);
void nds_g2d_reset(nds_g2d *g);
void nds_g2d_prepare_frame(bb_nds *nds, nds_g2d *g);
void nds_g2d_get_stats(const nds_g2d *g, nds_g2d_stats *out);

/* Host software-PICA command-list executor & hybrid band rasterizer (nds_gpu2d_sw.c) */
void nds_g2d_render_band_sw(const bb_nds *nds, const nds_g2d *g, unsigned eng,
                            const nds_g2d_band *b, uint16_t *dst_fb);
void nds_g2d_render_sw(const bb_nds *nds, nds_g2d *g);
const uint16_t *nds_g2d_top_fb(const bb_nds *nds, const nds_g2d *g);
const uint16_t *nds_g2d_bottom_fb(const bb_nds *nds, const nds_g2d *g);

#if defined(__3DS__) && !defined(NDS_ENGINE_IMAGE)   /* the app side; the loadable image has no GPU code */
/* Real 3DS PICA200 citro3d hardware backend (nds_gpu2d_pica.c) */
bool nds_g2d_pica_init(void);
void nds_g2d_pica_exit(void);
void nds_g2d_pica_set_3d(void *g3d_gpu);
bool nds_g2d_pica_render(const bb_nds *nds, nds_g2d *g);
void nds_g2d_pica_draw_top(void *unused);
void nds_g2d_pica_draw_bottom(void *unused);
#endif

#endif
