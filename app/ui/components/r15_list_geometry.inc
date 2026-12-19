/* Pure list geometry, compiled separately in the resident and menu overlay images. */
bool r15_rect_contains(const r15_rect *r, float x, float y)
{
	if (!r || r->w <= 0.0f || r->h <= 0.0f) return false;
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

int r15_list_hit(const r15_list_geo *geo, float x, float y)
{
	if (!geo) return -1;
	for (int i = 0; i < geo->visible_rows; i++) {
		if (r15_rect_contains(&geo->row_band[i], x, y)) return i;
	}
	return -1;
}

bool r15_scrollbar_rect(const r15_list_geo *geo, int total_rows, int scroll_row,
                        r15_rect *out)
{
	if (!geo || !out || geo->visible_rows <= 0 || total_rows <= geo->visible_rows)
		return false;
	float track_y = geo->row_band[0].y;
	float track_h = (float)(geo->visible_rows * geo->row_height);
	if (track_h <= 4.0f) return false;

	int max_scroll = total_rows - geo->visible_rows;
	if (scroll_row < 0) scroll_row = 0;
	if (scroll_row > max_scroll) scroll_row = max_scroll;

	float thumb_h = track_h * ((float)geo->visible_rows / (float)total_rows);
	if (thumb_h < 14.0f) thumb_h = 14.0f;
	if (thumb_h > track_h) thumb_h = track_h;
	float frac = max_scroll > 0 ? ((float)scroll_row / (float)max_scroll) : 0.0f;
	float thumb_y = track_y + frac * (track_h - thumb_h);

	*out = (r15_rect){
		geo->area.x + geo->area.w - R15_SCROLL_W,
		thumb_y,
		R15_SCROLL_W,
		thumb_h
	};
	return true;
}
