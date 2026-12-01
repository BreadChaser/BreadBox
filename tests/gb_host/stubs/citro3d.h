#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { void *data; uint32_t size; uint16_t width, height; int filter; } C3D_Tex;
typedef enum { GPU_RGB565 = 3 } GPU_TEXCOLOR;
enum { GPU_NEAREST = 0, GPU_LINEAR = 1, GPU_CLAMP_TO_EDGE = 0 };
bool C3D_TexInit(C3D_Tex *tex, uint16_t width, uint16_t height, GPU_TEXCOLOR format);
void C3D_TexDelete(C3D_Tex *tex);
void C3D_TexSetWrap(C3D_Tex *tex, int s, int t);
void C3D_TexSetFilter(C3D_Tex *tex, int mag, int min);
int GSPGPU_FlushDataCache(const void *data, uint32_t size);
void C2D_Prepare(void);
