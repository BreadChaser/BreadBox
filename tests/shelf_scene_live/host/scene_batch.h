// Host stand-in for scene_batch.h (tests/shelf_scene_live): the menu's vertex batch, no Citro2D internals.
// C2Di_GetContext returns NULL on the host: scene_reserve gives no batch and nothing is painted.
#pragma once
#include <citro2d.h>
#include <stddef.h>
typedef struct { float pos[3], texcoord[2], ptcoord[2]; u32 color; } C2Di_Vertex;
typedef struct { C2Di_Vertex *vtxBuf; u16 *idxBuf; unsigned vtxBufSize, vtxBufPos, idxBufSize, idxBufPos; } C2Di_Context;
enum { C2DiF_Mode_Solid = 1, C2DiF_Mode_ImageMult = 2 };
static inline C2Di_Context *scene_reserve(unsigned vertices, unsigned indices, u32 mode, C3D_Tex *texture)
{ (void)vertices; (void)indices; (void)mode; (void)texture; return NULL; }
static inline C2Di_Context *C2Di_GetContext(void) { static C2Di_Context c; return &c; }
static inline void scene_vertex(C2Di_Vertex *v, float x, float y, float z, float u, float t, float p, float q, u32 color)
{ v->pos[0] = x; v->pos[1] = y; v->pos[2] = z; v->texcoord[0] = u; v->texcoord[1] = t; v->ptcoord[0] = p; v->ptcoord[1] = q; v->color = color; }
static inline C2Di_Vertex *scene_quad(C2Di_Context *ctx) { static C2Di_Vertex v[4]; (void)ctx; return v; }
static inline void scene_solid_triangle(C2Di_Context *ctx, float ax, float ay, u32 ac, float bx, float by, u32 bc, float cx, float cy, u32 cc, float z)
{ (void)ctx; C2D_DrawTriangle(ax, ay, ac, bx, by, bc, cx, cy, cc, z); }
