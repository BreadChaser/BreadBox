/* The CPU compositor's console side (systems/gb/gb_stereo_cpu.c) with a fake GPU: init makes one linear RGB565
 * texture and clears all of it (the padding outside 160x144 is sampled with Smoothing on), draw uploads the core's
 * right eye with the left eye's own upload, release deletes it and resets citro2d. Nothing else is made: no texture of
 * the 3D path outlives the session (a neutral one kept for the process lowered the Old's largest block). Closing
 * (HOME -> Close) gives the memory back with no GPU call. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool rights = true, closing, close_during_upload;
static unsigned prepares, deletes, uploads, flushes, gpu_calls;
static int live_textures;
#include "gb_stereo_cpu.c"
static C3D_Tex fallback;
static C3D_Tex *c2d_texture, *bound_texture;

bool gspHasGpuRight(void) { return rights; }
bool aptShouldClose(void) { return closing; }
bool C3D_TexInit(C3D_Tex *t, uint16_t w, uint16_t h, GPU_TEXCOLOR f)
{
 live_textures++;
 assert(f == GPU_RGB565 && w == 256 && h == 256);
 t->width = w, t->height = h, t->size = (uint32_t)w * h * 2, t->data = malloc(t->size);
 memset(t->data, 0xa5, t->size);   /* what linear memory held before */
 return t->data != NULL;
}
void C3D_TexDelete(C3D_Tex *t)
{
 assert(closing || (c2d_texture != t && bound_texture != t));
 free(t->data); t->data = NULL; deletes++; live_textures--;
}
void C3D_TexSetWrap(C3D_Tex *t, int s, int u) { (void)t; (void)s; (void)u; }
void C3D_TexSetFilter(C3D_Tex *t, int a, int b) { assert(a == b); t->filter = a; }
int GSPGPU_FlushDataCache(const void *p, uint32_t n) { (void)p; (void)n; flushes++; gpu_calls++; return 0; }
void C2D_Prepare(void) { c2d_texture = NULL; prepares++; gpu_calls++; }
void video_texture_unbind(void)
{
 assert(!closing);
 C2D_Prepare();
 bound_texture = &fallback;
}
#ifdef BB_UI_FIXTURES
void bb_gb_stereo_stage(unsigned stage) { (void)stage; }
#endif
/* The left eye's upload, faked: writes the 160x144 picture into the texture's first rows (the real one swizzles). */
bool bb_retro_upload(uint16_t *out, unsigned tw, unsigned th, const void *data, unsigned w, unsigned h, size_t pitch,
                     enum retro_pixel_format format)
{
 assert(tw == 256 && th == 256 && w == 160 && h == 144 && pitch == 320 && format == RETRO_PIXEL_FORMAT_RGB565);
 for(unsigned y = 0; y < h; ++y)
  memcpy(out + y * tw, (const uint8_t *)data + y * pitch, w * 2);
 uploads++;
 if(close_during_upload)closing = true;
 return true;
}

int main(void)
{
 static uint16_t right[160 * 144];
 for(unsigned i = 0; i < 160 * 144; ++i)
  right[i] = (uint16_t)(i * 7 + 1);
 assert(!bb_gb_stereo_cpu_draw(right, false));           /* nothing before init */
 assert(bb_gb_stereo_cpu_init() && bb_gb_stereo_cpu_init());   /* twice: one texture */
 assert(live_textures == 1);                            /* the right eye's, nothing else */
 const uint16_t *tex = right_eye.data;
 for(unsigned i = 0; i < 256 * 256; ++i)
  assert(tex[i] == 0);                                  /* cleared, padding included */
 C3D_Tex *t = bb_gb_stereo_cpu_draw(right, true);
 assert(t == &right_eye && t->filter == GPU_LINEAR && uploads == 1 && flushes >= 2);
 for(unsigned y = 0; y < 256; ++y)
  for(unsigned x = 0; x < 256; ++x)
   assert(tex[y * 256 + x] == (x < 160 && y < 144 ? right[y * 160 + x] : 0));   /* the border stays clear */
 assert(bb_gb_stereo_cpu_draw(right, false)->filter == GPU_NEAREST);
 c2d_texture = bound_texture = t;
 bb_gb_stereo_cpu_release();
 assert(bound_texture == &fallback);
 assert(deletes == 1 && prepares == 1 && !right_eye.data && live_textures == 0);
 bb_gb_stereo_cpu_release();                            /* again: nothing to do */
 assert(deletes == 1);
 /* Closing with the texture made: its memory comes back, no GPU call (no flush, no citro2d reset). */
 assert(bb_gb_stereo_cpu_init() && live_textures == 1);
 unsigned before = gpu_calls;
 close_during_upload = true;
 assert(!bb_gb_stereo_cpu_draw(right,true) && closing && gpu_calls == before);
 assert(!bb_gb_stereo_cpu_draw(right,true) && gpu_calls == before);
 bb_gb_stereo_cpu_release();
 assert(live_textures == 0 && !right_eye.data && gpu_calls == before);
 bb_gb_stereo_cpu_release();
 assert(live_textures == 0);
 rights = false;                                        /* HOME closed: no texture is made */
 assert(!bb_gb_stereo_cpu_init() && !right_eye.data);
 puts("Game Boy CPU compositor texture: cleared on init, right eye uploaded, border kept clear, nothing left after release or close: PASS");
 return 0;
}
