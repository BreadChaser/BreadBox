/* Clean-room Nintendo DS 3D Hardware GPU (PICA200) Batch Planner & Backend.
 * GPL-2.0-or-later. Step 1: flat, Gouraud, and textured (Modulate/Decal, all 7 NDS formats)
 * opaque & alpha-blended polygons with dirty-cached decoded texture surfaces, portable host
 * software-PICA reference model, and 3DS citro3d PICA200 hardware backend. */
#ifndef BB_NDS_GPU3D_PICA_H
#define BB_NDS_GPU3D_PICA_H
#include <stdbool.h>
#include <stdint.h>
#include "nds_internal.h"

#define NDS_G3D_GPU_MAX_TEX     64u
#define NDS_G3D_GPU_MAX_VERTS   (NDS_G3D_MAX_VERTS * 3u)
#define NDS_G3D_GPU_MAX_BATCHES NDS_G3D_MAX_POLYS

typedef struct {
	float   sx, sy, inv_w;   /* screen coords [0..256] x [0..192], 1/w */
	int32_t z;               /* 24-bit depth [0..0x00FFFFFF] */
	float   u, v;            /* texel coordinates (in texels) */
	uint8_t r, g, b, a;      /* 5-bit NDS RGB555 color [0..31] + poly alpha [0..31] */
} nds_g3d_hw_vtx;

typedef struct {
	uint32_t vtx_start;
	uint32_t vtx_count;
	int16_t  tex_slot;       /* -1 = untextured, else index in nds_g3d_gpu.tex[] */
	uint8_t  tex_mode;       /* 0 = modulate, 1 = decal */
	uint8_t  wrap_flags;     /* bit0=rep_s, bit1=rep_t, bit2=flip_s, bit3=flip_t */
	uint8_t  flags;          /* bit0=translucent, bit1=eq_depth, bit2=upd_transl_z */
	uint8_t  poly_id;        /* 0..63 */
} nds_g3d_hw_batch;

typedef struct {
	bool      valid;
	uint32_t  key_texparam;  /* texparam & 0x1FFFFFFFu (addr, size, fmt, color0_trans) */
	uint32_t  key_pltt;
	uint32_t  vram_tex_ver;
	uint32_t  vram_pal_ver;
	uint32_t  gen;
	uint16_t  w, h;
	uint16_t *col555;        /* w*h decoded BGR555 texels */
	uint8_t  *alpha5;        /* w*h decoded 5-bit alpha [0..31] */
} nds_g3d_tex_entry;

typedef struct {
	uint64_t frames;
	uint64_t hw_frames;
	uint64_t sw_fallback_frames;
	uint64_t batches;
	uint64_t tris;
	uint64_t tex_hits;
	uint64_t tex_rebuilds;
} nds_g3d_gpu_stats;

typedef struct nds_g3d_gpu {
	nds_g3d_tex_entry tex[NDS_G3D_GPU_MAX_TEX];
	unsigned          tex_lru;
	nds_g3d_hw_vtx    verts[NDS_G3D_GPU_MAX_VERTS];
	uint32_t          vtx_count;
	nds_g3d_hw_batch  batches[NDS_G3D_GPU_MAX_BATCHES];
	uint32_t          batch_count;
	uint16_t          disp3dcnt;
	uint8_t           alpha_test_ref;
	uint32_t          clear_color;
	uint16_t          clear_depth;
	bool              manual_sort;
	bool              eligible;
	nds_g3d_gpu_stats stats;
} nds_g3d_gpu;

/* Portable planner, texture cache & host software-PICA model (nds_gpu3d_plan.c) */
nds_g3d_gpu *nds_g3d_gpu_create(void);
void         nds_g3d_gpu_destroy(nds_g3d_gpu *p);
void         nds_g3d_gpu_reset(nds_g3d_gpu *p);
bool         nds_g3d_gpu_prepare(nds_g3d_gpu *p, const bb_nds *nds, const nds_gpu3d *g);
void         nds_g3d_gpu_exec_sw_model(const nds_g3d_gpu *p, uint16_t *out_color, uint8_t *out_alpha);

/* Real 3DS PICA200 citro3d hardware backend (nds_gpu3d_pica.c) */
#if defined(__3DS__) && !defined(NDS_ENGINE_IMAGE)   /* the app side; the loadable image has no GPU code */
#include <citro3d.h>
bool     nds_g3d_pica_init(void);
void     nds_g3d_pica_exit(void);
bool     nds_g3d_pica_render(const nds_g3d_gpu *p);
C3D_Tex *nds_g3d_pica_color_tex(void);
#endif

#endif
