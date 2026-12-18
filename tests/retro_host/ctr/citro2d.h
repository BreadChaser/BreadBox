#pragma once
#include "citro3d.h"
typedef void *C2D_Font;
typedef struct { C3D_Tex *tex; const Tex3DS_SubTexture *subtex; } C2D_Image;
typedef struct { float alpha; } C2D_ImageTint;
void C2D_Prepare(void);
void C2D_DrawImageAt(C2D_Image, float, float, float, const C2D_ImageTint *, float, float);
