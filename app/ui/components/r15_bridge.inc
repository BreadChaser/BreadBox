/* C2D/UI draw callback bridge for resident-module Round 15 renderers (r15_chrome.c).
 * Zero raw numeric literals and zero raw RGB constructors (tests/ui_consistency). */
static void r15_io_draw_rect(float x, float y, float z, float w, float h, uint32_t color)
{
 C2D_DrawRectSolid(x, y, z, w, h, color);
}

static void r15_io_draw_circle(float x, float y, float z, float r, uint32_t color)
{
 C2D_DrawCircleSolid(x, y, z, r, color);
}

static void r15_io_draw_image(const void *c2d_img, float x, float y, float z,
                              const bb_r15_tint *tint, float sx, float sy)
{
 const C2D_Image *img = (const C2D_Image *)c2d_img;
 if (!img) return;
 if (tint) {
  C2D_ImageTint ct;
  C2D_PlainImageTint(&ct, tint->color, tint->blend);
  C2D_DrawImageAt(*img, x, y, z, &ct, sx, sy);
 } else {
  C2D_DrawImageAt(*img, x, y, z, NULL, sx, sy);
 }
}

static void r15_io_text_ex(const void *font, float x, float y, float size,
                           uint32_t color, uint32_t flags, const char *s)
{
 u32 cf = R15_ZERO;
 if (flags & BB_R15_ALIGN_CENTER) cf |= C2D_AlignCenter;
 if (flags & BB_R15_WITH_COLOR) cf |= C2D_WithColor;
 ui_text_ex((C2D_Font)(uintptr_t)font, x, y, size, color, cf, s);
}

static float r15_io_text_width(const void *font, float size, const char *s)
{
 return ui_text_width((C2D_Font)(uintptr_t)font, size, s);
}

static const char *r15_io_fit(const char *s, float size, float width)
{
 C2D_Font bf = theme_assets_body_font();
 return bf ? ui_fit_ex(bf, s, size, size, width, NULL) : ui_fit(s, size, width);
}

static const char *r15_io_fit_ex(const void *font, const char *s, float size,
                                 float min_size, float width, float *out_size)
{
 return ui_fit_ex((C2D_Font)(uintptr_t)font, s, size, min_size, width, out_size);
}

void r15_search_icon(float x, float y, uint32_t ink)
{
 static const unsigned char mask[][UI_SEARCH_FIELDS] = {
#include "../search_pen.inc"
 };
 for (unsigned i = UI_LOOK_ZERO; i < sizeof(mask) / sizeof(mask[UI_LOOK_ZERO]); i++)
  C2D_DrawRectSolid(x + mask[i][UI_LOOK_ZERO], y + mask[i][UI_LOOK_ONE], UI_Z_TEXT + UI_Z_STEP, UI_LOOK_ONE, UI_LOOK_ONE,
                    theme_alpha(ink, mask[i][UI_LOOK_TWO]));
}

static void r15_io_icon_draw(int icon_id, float cx, float cy, float size,
                             uint32_t fg, uint32_t bg)
{
 if (icon_id == UI_ICON_SEARCH) r15_search_icon(cx - UI_SEARCH_RADIUS, cy - UI_SEARCH_RADIUS, fg);
 else ui_icon_draw(icon_id, cx, cy, size, fg, bg);
}

static const void *r15_io_title_font(void)
{
 return (const void *)libui_font();
}

static const void *r15_io_body_font(void)
{
 return (const void *)theme_assets_body_font();
}
