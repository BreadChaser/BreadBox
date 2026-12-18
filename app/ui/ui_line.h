#pragma once
/* A three-byte replacement for every two-byte scalar in a 512-byte path. */
#define UI_LINE_BYTES 768
C2D_Font ui_line_face(C2D_Font font, const char **line, float *size, float *y, char *buf);
void __wrap_ui_text_ex(C2D_Font, float, float, float, u32, u32, const char *);
