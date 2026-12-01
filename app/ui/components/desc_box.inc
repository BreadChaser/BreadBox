/* The top-screen description box: what the selected setting (or cheat, or mapping) does, on a paper slip along the foot of
 * the top screen, drawn exactly like the value card (same tokens, same turn in the Room, each look's own paper), at screen
 * depth. The picture above is raised by the box's height (ui_top_raise) so the box covers none of it; the page reserves
 * the height of its longest description, so the picture never moves between rows. The hang tag is the game's alone. */
BB_MENU_CODE bool ui_desc_fits(const char *text) { return value_card_lines(text) <= UI_DESC_LINES; }
BB_MENU_CODE int ui_desc_lines(const char *text)
{
 const int n = value_card_lines(text);
 return n < UI_DESC_LINES ? n : UI_DESC_LINES;
}
BB_MENU_CODE int ui_desc_total_lines(const char *text) { return value_card_lines(text); }
BB_MENU_CODE int ui_desc_lines_all(const char *text)
{
 const int n = value_card_lines(text);
 return n < UI_DESC_PAGE_LINES ? n : UI_DESC_PAGE_LINES;
}
BB_MENU_CODE float ui_desc_height(int lines, int extra)
{
 return lines * UI_DIALOG_LINE + UI_VALUE_CARD_PAD * UI_LOOK_TWO + ((extra & UI_DESC_EXTRA_TYPED) ? UI_DESC_TYPE_LINE : UI_LOOK_ZERO)
  + ((extra & UI_DESC_EXTRA_NOTE) ? UI_DIALOG_LINE : UI_LOOK_ZERO);
}
BB_MENU_CODE void ui_desc_box(const ui_desc_t *d)
{
 if (!d) return;
 paper_t p;
 paper_get(&p);
 const bool has = d->text && *d->text;
 const bool typed = d->typed || (has && d->type && *d->type);
 const int lines = d->lines ? d->lines : has ? ui_desc_lines(d->text) : UI_LOOK_ZERO;   /* a page that names more lines (a long page text) gets them */
 if (!lines) return;
 const bool note = d->note || (d->cost && d->cost_text);
 const float h = ui_desc_height(lines, UI_DESC_EXTRA(typed, note));
 C2D_Flush();   /* the box is flat paper at screen depth: whatever the scene left of its depth test does not hide it */
 C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
 C2D_DrawRectSolid(UI_LOOK_ZERO, UI_SCREEN_HEIGHT - h, UI_DESC_Z_GROUND, UI_TOP_SCREEN_WIDTH, h, p.wall);   /* ground under the raised picture */
 if (!has) { C2D_Flush(); if (!top_overlay) C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); return; }   /* inside an overlay the depth test stays off for what is drawn after the box */
 float y = UI_VALUE_CARD_BOTTOM - h, x = UI_VALUE_CARD_X;
 float w = UI_VALUE_CARD_W - UI_VALUE_CARD_PAD * UI_LOOK_TWO;
 C3D_Mtx saved;
 C2D_ViewSave(&saved);
 ui_card_turn(x + UI_VALUE_CARD_W / UI_LOOK_TWO, y + h / UI_LOOK_TWO);
 C2D_DrawRectSolid(x + UI_CARD_SHADOW, y + UI_CARD_SHADOW, UI_CARD_Z_SHADOW, UI_VALUE_CARD_W, h, theme_alpha(theme()->shadow, UI_CRT_SHADOW_ALPHA));
 C2D_DrawRectangle(x, y, UI_CARD_Z_PAPER, UI_VALUE_CARD_W, h, p.paper, p.paper, p.edge, p.paper);
 x += UI_VALUE_CARD_PAD;
 y += UI_VALUE_CARD_PAD;
 if (typed) {
  if (d->type && *d->type) ui_text_ex(NULL, x, y, UI_FONT_CONTEXT, p.stamp, 0, ui_fit(d->type, UI_FONT_CONTEXT, w));
  y += UI_DESC_TYPE_LINE;
 }
 wrap_text(d->text, UI_TEXT_FLOOR, w, x, y, UI_DIALOG_LINE, ui_desc_first_line(d->page, ui_desc_pages(value_card_lines(d->text), lines), lines), lines, p.ink);   /* a long text turns pages */
 if (d->cost && d->cost_text && *d->cost_text) ui_desc_note(d, x, y + lines * UI_DIALOG_LINE, w, p.ink);
 C2D_ViewRestore(&saved);
 C2D_Flush();
 if (!top_overlay) C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}
