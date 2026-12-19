/* Declarations missing from the headless shelf SDK. The rail test never
 * reaches a GPU routine, and the linker discards the renderer. */
#pragma once
#include <citro2d.h>
#include "r15_screens.h"

typedef struct { C3D_Tex *tex; const Tex3DS_SubTexture *subtex; } C2D_Image;
typedef struct C2D_ImageTint C2D_ImageTint;
void C2D_DrawImageAt(C2D_Image, float, float, float, const C2D_ImageTint *, float, float);
void C2D_ViewShear(float, float);
void C3D_TexFlush(C3D_Tex *);
struct ui_button;
uint32_t r15_bar_card_touch(const struct ui_button *, int, bool, int, int *, uint32_t);
void r15_tag_bar_draw(const struct ui_button *, int);
void r15_bar_card_draw(const void *, const char *, const char *, const char *,
 const r15_row_view *, int, int, const struct ui_button *, int);
