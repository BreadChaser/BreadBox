#pragma once
#include "stubs.h"
void C2D_Flush(void);
u32 C2D_Color32(u8 r, u8 g, u8 b, u8 a);
void C3D_SyncTextureCopy(u32 *in, u32 indim, u32 *out, u32 outdim, u32 size, u32 flags);
C3D_Context *C3Di_GetContext(void);
void C3D_TexDelete(C3D_Tex *t);
Tex3DS_Texture Tex3DS_TextureImport(const void *in, size_t n, C3D_Tex *tex, void *a, bool b);
const Tex3DS_SubTexture *Tex3DS_GetSubTexture(Tex3DS_Texture t, size_t i);
void Tex3DS_TextureFree(Tex3DS_Texture t);
u64 svcGetSystemTick(void);
bool gspHasGpuRight(void);
bool aptMainLoop(void);
typedef struct { u32 colour; } C2D_ImageTint;
bool C3D_TexInit(C3D_Tex *t, int w, int h, int format);
void C3D_TexSetFilter(C3D_Tex *t, int mag, int min);
void C3D_TexSetWrap(C3D_Tex *t, int s, int t_wrap);
void C3D_AlphaTest(bool on, int func, int ref);
void C3D_DepthTest(bool on, int func, int mask);
void C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float z);
void C2D_DrawLine(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float w, float z);
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c);
void C2D_PlainImageTint(C2D_ImageTint *tint, u32 colour, float blend);
void C2D_DrawImageAt(C2D_Image image, float x, float y, float z, const C2D_ImageTint *tint, float w, float h);
