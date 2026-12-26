#pragma once
#include <stdbool.h>
typedef struct { unsigned short width,height; float left,top,right,bottom; } Tex3DS_SubTexture;
typedef struct { void *tex; const Tex3DS_SubTexture *subtex; } C2D_Image;
typedef struct { struct { float x,y,w,h; } pos; } C2D_DrawParams;
typedef void C2D_ImageTint;
bool video_top_aa(void);
bool video_top_plain(void);
bool C2D_DrawImage(C2D_Image, const C2D_DrawParams *, const C2D_ImageTint *);
bool ps1_draw_scanout(C2D_Image, const C2D_DrawParams *, const C2D_ImageTint *);
