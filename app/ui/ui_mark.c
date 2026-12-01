/* The selection highlighter (ui_mark.h): one routine for every notebook card and the room's lists.
 * Three textured quads from one 8 KiB L8 texture, multiplied over what is already drawn:
 * dst = dst x (1 - mask x ink), ink = 1 - marker yellow, so ruled lines, the margin and the text show through. */
#include <string.h>
#include "ui_mark.h"
#include "ui_mark_masks.h"
#include "cold_code.h"
#include <citro2d.h>
#include "theme.h"

static PSX3D_COLD bool list_mark(float x0,float x1,float line,float progress,float strength,float z)
{
	if(theme_is_room())return false;
	if(strength<=0 || progress<=0)return true;
	float width=fmaxf(x1-x0+UI_MARK_BEFORE+UI_MARK_AFTER,UI_MARK_MIN_W)*fminf(progress,1);
	float x=x0-UI_MARK_BEFORE,y=line-UI_CARD_ROW+1,height=UI_CARD_ROW-1;
	int alpha=(int)(255*fminf(strength,1));
	C2D_DrawRectSolid(x,y,z,width,height,theme_alpha(theme()->select_bottom,alpha));
	C2D_DrawRectSolid(x,y,z,fminf(width,UI_LOOK_FOCUS_EDGE),height,theme_alpha(theme()->heading,alpha));
	return true;
}
#ifdef HOST_CITRO2D_H
/* Host tests: record what would be drawn (tests read host_marks). */
u32 ui_mark_ticks;
ui_mark_geo host_marks[8];
float host_mark_strength[8];
int host_mark_n;
PSX3D_COLD void ui_mark_row(float x0, float x1, float line, int row, float progress, float strength, float z)
{
	if(list_mark(x0,x1,line,progress,strength,z))return;
	(void)z;
	if (host_mark_n >= 8 || strength <= 0) return;
	ui_mark_layout(x0, x1, line, row, progress, &host_marks[host_mark_n]);
	host_mark_strength[host_mark_n++] = strength;
}
/* The cost note's stroke (desc_box.inc): recorded apart, so the selection tests keep their own count. */
ui_mark_geo host_note_marks[4];
float host_note_ink[4][3];
int host_note_n;
PSX3D_COLD void ui_mark_ink(float x0, float x1, float line, int row, float progress, float strength, float z, float ink_r, float ink_g, float ink_b)
{
	(void)z;
	if (host_note_n >= 4 || strength <= 0 || theme_is_room() == false) return;
	ui_mark_layout(x0, x1, line, row, progress, &host_note_marks[host_note_n]);
	host_note_ink[host_note_n][0] = ink_r; host_note_ink[host_note_n][1] = ink_g; host_note_ink[host_note_n][2] = ink_b;
	host_note_n++;
}
#else
#include <3ds.h>
#include <citro2d.h>

static C3D_Tex tex;
static bool tex_ok, tex_failed;

static inline u32 texel(u32 x, u32 y, u32 w)
{
	return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) |
		(x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

PSX3D_COLD static bool load(void)
{
	if (tex_ok || tex_failed) return tex_ok;
	const u32 w = UI_MARK_TEX_W, h = UI_MARK_TEX_H * UI_MARK_VARIANTS;
	if (!C3D_TexInit(&tex, w, h, GPU_L8)) { tex_failed = true; return false; }
	u8 *d = tex.data;
	for (u32 v = 0; v < UI_MARK_VARIANTS; v++)
		for (u32 y = 0; y < UI_MARK_TEX_H; y++)
			for (u32 x = 0; x < w; x++)
				d[texel(x, v * UI_MARK_TEX_H + y, w)] = ui_mark_masks[v][y][x];
	svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)tex.data, tex.size);
	C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	tex_ok = true;
	return true;
}

/* A game start (bb_platform_release_menu): the texture goes with the rest of the menu's linear memory. It is made on
 * first use, so it lands wherever the menu left a hole, and it used to stay there for good: 8 KiB in the middle of the
 * free space once the menu was gone (Old 3DS mode, after the shelves were visited: largest free block 4864K instead of
 * 7104K; PlayStation needs one 4 MB block). The next mark makes it again. */
BB_MENU_CODE void ui_mark_release(void)
{
	if (tex_ok) C3D_TexDelete(&tex);
	tex_ok = tex_failed = false;
}

static Tex3DS_SubTexture slice(int variant, float u0, float u1)
{
	const float w = UI_MARK_TEX_W, h = UI_MARK_TEX_H * UI_MARK_VARIANTS, y = variant * UI_MARK_TEX_H;
	// half a texel in from the cell's top and bottom: linear filtering never reads the next stroke
	return (Tex3DS_SubTexture){ (u16)(u1 - u0), UI_MARK_TEX_H, u0 / w, 1.0f - (y + .5f) / h, u1 / w, 1.0f - (y + UI_MARK_TEX_H - .5f) / h };
}

u32 ui_mark_ticks;   // the last stroke's CPU time (dev switch framelog prints it)
PSX3D_COLD void ui_mark_ink(float x0, float x1, float line, int row, float progress, float strength, float z, float ink_r, float ink_g, float ink_b)
{
	u64 t0 = svcGetSystemTick();
	if (strength <= 0 || !load()) return;
	ui_mark_geo g;
	ui_mark_layout(x0, x1, line, row, progress, &g);
	if (!g.n) return;
	if (strength > 1) strength = 1;
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32f(ink_r * strength, ink_g * strength, ink_b * strength, 1), 1);
	C2D_Flush();
	C2D_SetTintMode(C2D_TintMult);   // L8 mask x ink: the amount each channel darkens
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_ONE_MINUS_SRC_COLOR, GPU_ZERO, GPU_ONE);
	float angle = atanf(g.tilt / (g.x1 - g.x0)), mid = (g.top + g.bottom) / 2;
	for (int i = 0; i < g.n; i++) {
		Tex3DS_SubTexture st = slice(g.variant, g.s[i].u0, g.s[i].u1);   // read while the quad is queued
		// every slice turns about the stroke's start, so the tilted pieces stay joined
		C2D_DrawParams p = { { g.x0, mid, g.s[i].x1 - g.s[i].x0, g.bottom - g.top }, { g.x0 - g.s[i].x0, mid - g.top }, z, angle };
		C2D_DrawImage((C2D_Image){ &tex, &st }, &p, &tint);
	}
	C2D_Flush();
	C2D_SetTintMode(C2D_TintSolid);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	ui_mark_ticks = (u32)(svcGetSystemTick() - t0);
}
PSX3D_COLD void ui_mark_row(float x0, float x1, float line, int row, float progress, float strength, float z)
{
	if(list_mark(x0,x1,line,progress,strength,z))return;
	ui_mark_ink(x0, x1, line, row, progress, strength, z, UI_MARK_INK_R, UI_MARK_INK_G, UI_MARK_INK_B);
}
#endif
