/* Clean-room Nintendo DS 3D Geometry Engine and Software Rasterizer.
 * GPL-2.0-or-later. Written strictly from GBATEK "DS 3D Video" documentation. */
#ifndef BB_NDS_GPU3D_H
#define BB_NDS_GPU3D_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_core.h"

typedef struct bb_nds bb_nds;

#define NDS_G3D_MAX_POLYS 2048u
#define NDS_G3D_MAX_VERTS 6144u

typedef struct {
	int32_t m[16]; /* 4x4 row-major, 1.19.12 fixed-point (4096 = 1.0) */
} nds_g3d_mtx;

typedef struct {
	int32_t cx, cy, cz, cw; /* clip-space coords (1.19.12) */
	int32_t s, t;           /* 1.11.4 texcoords */
	uint8_t r, g, b, pad;   /* 0..31 RGB555 vertex color */
} nds_g3d_clip_vtx;

typedef struct {
	float   sx, sy, inv_w;  /* screen X [0..256], Y [0..192], 1/w */
	int32_t z;              /* 24-bit depth [0..0x00FFFFFF] */
	float   s, t;           /* texel coordinates (in texels) */
	uint8_t r, g, b, pad;   /* 0..31 vertex color */
} nds_g3d_vtx;

typedef struct {
	uint16_t vtx_start;
	uint8_t  vtx_count;
	uint8_t  flags;         /* bit0=translucent, bit1=front_facing */
	uint8_t  y_min;         /* topmost clamped screen Y [0..191] for auto-sort */
	uint8_t  y_max;         /* bottommost clamped screen Y [0..191] for tie-break */
	uint16_t pad0;
	uint32_t attr;          /* latched POLYGON_ATTR */
	uint32_t texparam;      /* latched TEXIMAGE_PARAM */
	uint32_t pltt_base;     /* latched PLTT_BASE */
} nds_g3d_poly;

typedef struct nds_gpu3d {
	/* Control & rendering registers */
	uint16_t disp3dcnt;
	uint8_t  alpha_test_ref;
	uint32_t clear_color;
	uint16_t clear_depth;
	uint16_t clrimage_offset;
	uint32_t fog_color;
	uint16_t fog_offset;
	uint8_t  fog_table[32];
	uint16_t edge_color[8];
	uint16_t toon_table[32];

	/* GXFIFO packed command state & 256-entry hardware FIFO queue (stalls during swap_pending) */
	uint32_t fifo_cmds;
	uint8_t  cur_cmd;
	uint8_t  param_need;
	uint8_t  param_have;
	uint32_t params[32];
	uint32_t gxfifo_data[256];
	uint8_t  gxfifo_cmd[256]; /* 0xFF = packed 0x400..0x43F write; else direct cmd 0x10..0x72 */
	uint16_t gxfifo_head;
	uint16_t gxfifo_count;

	/* Matrix unit & stacks */
	uint8_t     mtx_mode;
	nds_g3d_mtx proj;
	nds_g3d_mtx pos;
	nds_g3d_mtx vec;
	nds_g3d_mtx tex;
	nds_g3d_mtx clip;
	bool        clip_dirty;
	nds_g3d_mtx proj_stack;
	nds_g3d_mtx pos_stack[32];
	nds_g3d_mtx vec_stack[32];
	nds_g3d_mtx tex_stack;
	uint8_t     proj_sp;
	uint8_t     pos_sp;
	uint8_t     tex_sp;
	bool        stack_err;

	/* GXSTAT & test results */
	uint8_t  gxstat_irq;
	bool     box_result;
	int32_t  pos_result[4];
	int16_t  vec_result[3];

	/* Lighting & material state */
	uint16_t diffuse, ambient, specular, emission;
	bool     use_shininess;
	uint8_t  shininess[128];
	int16_t  light_dir[4][3];  /* transformed 1.0.9 light direction */
	int16_t  light_half[4][3]; /* transformed 1.0.9 half vector */
	uint16_t light_col[4];

	/* Vertex submission state */
	int16_t  vtx_x, vtx_y, vtx_z;
	int16_t  tex_s_raw, tex_t_raw;
	int32_t  tex_s, tex_t;
	uint8_t  cur_r, cur_g, cur_b;
	uint32_t poly_attr_pending;
	uint32_t poly_attr;
	uint32_t texparam;
	uint32_t pltt_base;
	uint8_t  vp_x1, vp_y1, vp_x2, vp_y2;

	bool             in_prim;
	uint8_t          prim_type;
	uint32_t         prim_vtx_num;
	nds_g3d_clip_vtx strip[4];

	/* Swap & polygon/vertex submission RAM */
	bool     swap_pending;
	bool     w_buffering;
	bool     manual_sort;
	bool     ram_overflow;
	uint16_t poly_count;
	uint16_t vtx_count;
	nds_g3d_poly polys[NDS_G3D_MAX_POLYS];
	nds_g3d_vtx  verts[NDS_G3D_MAX_VERTS];

	/* Rasterized 256x192 3D output (BGR555 color + 5-bit alpha 0..31) */
	uint16_t color[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint8_t  alpha[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint32_t frame_ver;

	/* Transient per-VBlank rasterization scratch (reinitialized in nds_gpu3d_rasterize) */
	int32_t  depth[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint8_t  poly_id[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];
	uint8_t  px_flags[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];    /* bit0=fog_en, bit1=shadow_mask */
	uint16_t aa_rear_col[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H]; /* rear color behind opaque AA edge */
	uint8_t  aa_rear_a[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];   /* rear alpha behind opaque AA edge */
	uint8_t  aa_cov[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H];      /* 5-bit edge coverage (1..31) */
} nds_gpu3d;

#define NDS_G3D_SERIAL_BYTES ((size_t)offsetof(nds_gpu3d, depth))

/* Lifecycle, serialization & I/O (nds_gpu3d.c) */
nds_gpu3d *nds_gpu3d_ensure(bb_nds *nds);
bool       nds_gpu3d_load_state(bb_nds *nds, const void *src, size_t len);
void       nds_gpu3d_reset(bb_nds *nds);
void     nds_gpu3d_destroy(bb_nds *nds);
uint32_t nds_gpu3d_read_io(bb_nds *nds, uint32_t off, unsigned size);
void     nds_gpu3d_write_io(bb_nds *nds, uint32_t off, uint32_t val, unsigned size);
void     nds_gpu3d_check_irq(bb_nds *nds);
void     nds_gpu3d_vblank_swap(bb_nds *nds);
void     nds_gpu3d_sample_line(const bb_nds *nds, unsigned y, unsigned hofs,
                               uint16_t col[BB_NDS_SCREEN_W], uint8_t op[BB_NDS_SCREEN_W]);
uint16_t nds_gpu3d_capture_pixel(const bb_nds *nds, unsigned x, unsigned y);

/* Software rasterizer & shared texture/shading helpers (nds_gpu3d_rast.c) */
void     nds_gpu3d_decode_texel(const bb_nds *nds, uint32_t texparam, uint32_t pltt_reg,
                                unsigned tx, unsigned ty, uint16_t *out_col, uint8_t *out_a);
void     nds_gpu3d_combine_tex(unsigned mode, unsigned vr, unsigned vg, unsigned vb, unsigned poly_a,
                               uint16_t tex_col, unsigned tex_a, uint16_t *out_col, uint8_t *out_a);
uint16_t nds_gpu3d_blend_rgb555(uint16_t src, uint16_t dst, unsigned a);
void     nds_gpu3d_rasterize(bb_nds *nds, nds_gpu3d *g);

#endif
