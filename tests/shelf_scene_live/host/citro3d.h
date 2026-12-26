// Host stand-in for the Citro3D types the shelf scene names (tests/shelf_scene_live).
#ifndef LIVE_HOST_CITRO3D_H
#define LIVE_HOST_CITRO3D_H
#include "3ds.h"
typedef struct { void *data; u32 size; u16 width, height; } C3D_Tex;
typedef struct { int unused; } C3D_TexCube;
typedef struct { struct { u16 width, height; } frameBuf; } C3D_RenderTarget;
typedef struct { float m[16]; } C3D_Mtx;
enum { GPU_L8, GPU_RGBA8, GPU_RGB565, GPU_A8, GPU_A4, GPU_LA4, GPU_LINEAR, GPU_NEAREST, GPU_CLAMP_TO_EDGE, GPU_TEXFACE_2D };
enum { GPU_ALWAYS, GPU_GEQUAL, GPU_WRITE_COLOR, GPU_WRITE_ALL };
enum { GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA };
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, int fmt);
bool C3D_TexInitVRAM(C3D_Tex *t, u16 w, u16 h, int fmt);
void C3D_TexDelete(C3D_Tex *t);
void C3D_TexFlush(C3D_Tex *t);
void C3D_TexSetFilter(C3D_Tex *t, int a, int b);
void C3D_TexSetWrap(C3D_Tex *t, int a, int b);
C3D_RenderTarget *C3D_RenderTargetCreateFromTex(C3D_Tex *t, int face, int level, int depth);
void C3D_RenderTargetDelete(C3D_RenderTarget *t);
void C3D_DepthTest(bool enable, int function, int mask);
void C3D_AlphaTest(bool enable, int function, int ref);
void C3D_AlphaBlend(int colorEq, int alphaEq, int srcColor, int dstColor, int srcAlpha, int dstAlpha);
#endif
