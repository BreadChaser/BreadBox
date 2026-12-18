#pragma once
#include "3ds.h"
#define GPU_RGB565 0
#define GPU_NEAREST 0
#define GPU_LINEAR 1
#define GPU_CLAMP_TO_EDGE 0
typedef struct { void *data; u32 size; u16 width, height; } C3D_Tex;
typedef struct { u16 width, height; float left, top, right, bottom; } Tex3DS_SubTexture;
bool C3D_TexInit(C3D_Tex *, u16, u16, int);
void C3D_TexDelete(C3D_Tex *);
void C3D_TexSetFilter(C3D_Tex *, int, int);
void C3D_TexSetWrap(C3D_Tex *, int, int);
typedef struct { int unused; } C3D_RenderTarget;
