#pragma once
#include "stubs.h"
#include "page_turn.h"
void page_curl_draw(C3D_Tex *pic, float open, const page_curl_look *look);
void page_picture_still(C3D_Tex *pic, float x0, float y0, float x1, float y1, bool shown);
void page_clip(bool on);
void page_fan(C3D_Tex *tex, u32 mode, int n, const float pos[][2], const float uv[][2], const u32 *colour);
