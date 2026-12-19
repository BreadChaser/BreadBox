/* The CPU compositor's console side (systems/gb/gb_stereo_cpu.c) with a fake GPU: init makes two linear RGB565
 * texture and clears all of it (the padding outside 160x144 is sampled with Smoothing on), draw uploads the core's
 * eye pictures with the flat picture's own upload, release deletes it and resets citro2d. Nothing else is made: no texture of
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
static unsigned tex_inits, fail_init = ~0u;   /* fail_init: the n-th C3D_TexInit from now fails (linear memory ran out) */
#include "gb_stereo_cpu.c"
static C3D_Tex fallback;
static C3D_Tex *c2d_texture, *bound_texture;

bool gspHasGpuRight(void) { return rights; }
bool aptShouldClose(void) { return closing; }
bool C3D_TexInit(C3D_Tex *t, uint16_t w, uint16_t h, GPU_TEXCOLOR f)
{
 if(tex_inits++ == fail_init)return false;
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
 static uint16_t left[160 * 144], right[160 * 144];
 for(unsigned i = 0; i < 160 * 144; ++i)
  left[i] = (uint16_t)(i * 5 + 3), right[i] = (uint16_t)(i * 7 + 1);
 assert(!bb_gb_stereo_cpu_draw(right, true, false));    /* nothing before init */
 assert(bb_gb_stereo_cpu_init() && bb_gb_stereo_cpu_init());   /* twice: one texture per eye */
 assert(live_textures == 2);                            /* the two eyes', nothing else */
 for(unsigned eye = 0; eye < 2; ++eye)
  for(unsigned i = 0; i < 256 * 256; ++i)
   assert(((const uint16_t *)eyes[eye].data)[i] == 0);  /* cleared, padding included */
 C3D_Tex *l = bb_gb_stereo_cpu_draw(left, false, true);
 C3D_Tex *t = bb_gb_stereo_cpu_draw(right, true, true);
 assert(l == &eyes[0] && t == &eyes[1] && t->filter == GPU_LINEAR && l->filter == GPU_LINEAR && uploads == 2 && flushes >= 4);
 for(unsigned y = 0; y < 256; ++y)
  for(unsigned x = 0; x < 256; ++x){
   bool in = x < 160 && y < 144;
   assert(((const uint16_t *)l->data)[y * 256 + x] == (in ? left[y * 160 + x] : 0));    /* the border stays clear */
   assert(((const uint16_t *)t->data)[y * 256 + x] == (in ? right[y * 160 + x] : 0));
  }
 assert(bb_gb_stereo_cpu_draw(right, true, false)->filter == GPU_NEAREST);
 c2d_texture = bound_texture = t;
 bb_gb_stereo_cpu_release();
 assert(bound_texture == &fallback);
 assert(deletes == 2 && prepares == 1 && !eyes[0].data && !eyes[1].data && live_textures == 0);
 bb_gb_stereo_cpu_release();                            /* again: nothing to do */
 assert(deletes == 2);
 /* Closing with the textures made: their memory comes back, no GPU call (no flush, no citro2d reset). */
 assert(bb_gb_stereo_cpu_init() && live_textures == 2);
 unsigned before = gpu_calls;
 close_during_upload = true;
 assert(!bb_gb_stereo_cpu_draw(right, true, false) && closing && gpu_calls == before);
 assert(!bb_gb_stereo_cpu_draw(right, true, false) && gpu_calls == before);
 bb_gb_stereo_cpu_release();
 assert(live_textures == 0 && !eyes[1].data && gpu_calls == before);
 bb_gb_stereo_cpu_release();
 assert(live_textures == 0);
 /* The second texture cannot be made: the first is given back, nothing half-made is kept, play stays flat. */
 closing = close_during_upload = false;
 unsigned before_deletes = deletes;
 tex_inits = 0, fail_init = 1;
 assert(!bb_gb_stereo_cpu_init() && live_textures == 0 && !eyes[0].data && !eyes[1].data && deletes == before_deletes + 1);
 assert(!bb_gb_stereo_cpu_draw(left, false, false) && !bb_gb_stereo_cpu_draw(right, true, false));
 tex_inits = 0, fail_init = 0;                          /* the first fails */
 assert(!bb_gb_stereo_cpu_init() && live_textures == 0 && !eyes[0].data && !eyes[1].data);
 fail_init = ~0u;
 assert(bb_gb_stereo_cpu_init() && live_textures == 2);  /* a later try works again */
 bb_gb_stereo_cpu_release();
 assert(live_textures == 0);
 rights = false;                                        /* HOME closed: no texture is made */
 assert(!bb_gb_stereo_cpu_init() && !eyes[0].data && !eyes[1].data);
 puts("Game Boy CPU compositor textures: cleared on init, both eyes uploaded, border kept clear, nothing left after release or close: PASS");
 return 0;
}
