/* Theme asset manager is resident. The app supplies GPU texture + libpng + file I/O. */
#include "theme_assets.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "cold_code.h"
#include "platform_video.h"
#include "resident_module.h"
#include "theme_assets_io.h"
#include <3ds.h>
#include <citro2d.h>
#include <png.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(bb_theme_subtex) == sizeof(Tex3DS_SubTexture), "Tex3DS_SubTexture size");
_Static_assert(offsetof(bb_theme_subtex, bottom) == offsetof(Tex3DS_SubTexture, bottom), "Tex3DS_SubTexture layout");
_Static_assert(sizeof(bb_theme_img) == sizeof(C2D_Image), "C2D_Image size");

extern void log_printf(const char *fmt, ...) __attribute__((weak));
extern bool g_new3ds __attribute__((weak));
extern int config_button_style(void) __attribute__((weak));
extern const char *config_ui_font_id(void) __attribute__((weak));
extern const char *config_icon_pack_id(void) __attribute__((weak));
extern int config_paper_style(void) __attribute__((weak));

BB_MENU_OBJECT_TEXT_CONST;

static const bb_theme_assets_api *ta_mod;

static void ta_io_log(const char *msg, const char *path)
{
 if (!log_printf) return;
 if (path) log_printf("theme_assets: %s (%s)\n", msg, path);
 else log_printf("theme_assets: %s\n", msg);
}

static bool ta_io_gsp_right(void) { return gspHasGpuRight(); }
static void ta_io_flush_cache(void *ptr, uint32_t bytes) { GSPGPU_FlushDataCache(ptr, bytes); }
static void ta_io_store_cache(void *ptr, uint32_t bytes)
{
 svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)ptr, bytes);
}

static const char *ta_io_detect_model(void)
{
 u8 model = BB_CONSOLE_MODEL_OLD3DS;
 if (R_SUCCEEDED(CFGU_GetSystemModel(&model)))
  return ta_mod->model_name((int)model);
 return (&g_new3ds && g_new3ds) ? "new3ds" : "old3ds";
}

static uint8_t *ta_io_decode_png_rgba(const char *path, int max_w, int max_h, int *ow, int *oh)
{
 png_image img = { .version = PNG_IMAGE_VERSION };
 if (!png_image_begin_read_from_file(&img, path)) return NULL;
 if (img.width == 0 || img.height == 0 ||
     img.width > (png_uint_32)max_w || img.height > (png_uint_32)max_h) {
  png_image_free(&img);
  return NULL;
 }
 img.format = PNG_FORMAT_RGBA;
 uint8_t *rgba = malloc(PNG_IMAGE_SIZE(img));
 if (!rgba) { png_image_free(&img); return NULL; }
 if (!png_image_finish_read(&img, NULL, rgba, 0, NULL)) {
  free(rgba);
  png_image_free(&img);
  return NULL;
 }
 *ow = (int)img.width;
 *oh = (int)img.height;
 png_image_free(&img);
 return rgba;
}

static void *ta_io_tex_create(uint16_t tw, uint16_t th, bool rgb565, bool repeat, void **out_data)
{
 C3D_Tex *tex = calloc(1, sizeof(*tex));
 if (!tex) return NULL;
 if (!C3D_TexInit(tex, tw, th, rgb565 ? GPU_RGB565 : GPU_RGBA4)) {
  free(tex);
  return NULL;
 }
 C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
 GPU_TEXTURE_WRAP_PARAM wrap = repeat ? GPU_REPEAT : GPU_CLAMP_TO_EDGE;
 C3D_TexSetWrap(tex, wrap, wrap);
 *out_data = tex->data;
 return tex;
}

static void ta_io_tex_destroy(void *handle)
{
 C3D_Tex *tex = (C3D_Tex *)handle;
 if (!tex) return;
 C3D_TexDelete(tex);
 free(tex);
}

static void *ta_io_font_load(const void *data, size_t size)
{
 return data && size ? (void *)C2D_FontLoadFromMem(data, size) : NULL;
}

static void ta_io_font_free(void *font)
{
 if (font) C2D_FontFree((C2D_Font)font);
}

/* The menu frame has ended. Rebuild through citro2d so it owns the new
 * linear allocation and every sheet descriptor. Undo libctru fontFixPointers
 * only in a scratch copy of the validated CFNT, never in the live face. */
BB_COLD_SIZE static void *ta_io_font_reseat(void *font)
{
 const char *reason = "failed: no GPU right";
 if (!gspHasGpuRight()) goto failed;
 reason = "failed: frame open";
 if (video_gpu_frame_open()) goto failed;
 const u8 *base = (const u8 *)C2D_FontGetInfo(font) - offsetof(CFNT_s, finf);
 size_t size = ((const CFNT_s *)base)->fileSize;
 /* First fit, 128-byte alignment. Keep smaller holes available for the
  * cartridge staging blocks and audio. Find the first run that can take
  * a full game texture, then temporarily skip the earlier font-sized fits. */
 uintptr_t edge = (uintptr_t)linearAlloc(4u << 20);
 reason = "failed: no 4 MiB run";
 if (!edge) goto failed;
 linearFree((void *)edge);
 if (edge - (uintptr_t)base - size < 128u) {
  ta_io_log("font reseat", "already seated: at edge");
  return font;
 }
 /* Use the first skipped block for scratch. A temporary heap copy can
  * strand a small SDK allocation above it and shrink the core's heap. */
 /* A half megabyte font: 64 skipped fits cover the whole 32 MiB pool of a New 3DS, however it is split. */
 void *skip[64];
 unsigned count = 0;
 C2D_Font next = NULL;
 for (;;) {
  void *slot = linearAlloc(size);
  reason = "failed: no scratch";
  if (!slot) goto cleanup;
  if ((uintptr_t)slot == edge) {
   /* With no earlier hole, reserve the destination until scratch is held. */
   if (!count) skip[count++] = linearAlloc(size);
   linearFree(slot);
   if (!skip[0]) goto failed;
   break;
  }
  skip[count++] = slot;
  reason = "failed: skip limit";
  if (count == sizeof(skip) / sizeof(skip[0])) goto cleanup;
 }
 u8 *copy = skip[0];
 memcpy(copy, base, size);
 FINF_s *info = &((CFNT_s *)copy)->finf;
#define OFFSET(p) ((uintptr_t)(p) - (uintptr_t)base)
 TGLP_s *glyphs = (TGLP_s *)(copy + OFFSET(info->tglp));
 glyphs->sheetData = (u8 *)OFFSET(glyphs->sheetData);
 info->tglp = (TGLP_s *)OFFSET(info->tglp);
 for (CMAP_s **p = &info->cmap; *p; ) {
  CMAP_s *node = (CMAP_s *)(copy + OFFSET(*p));
  *p = (CMAP_s *)OFFSET(*p);
  p = &node->next;
 }
 for (CWDH_s **p = &info->cwdh; *p; ) {
  CWDH_s *node = (CWDH_s *)(copy + OFFSET(*p));
  *p = (CWDH_s *)OFFSET(*p);
  p = &node->next;
 }
#undef OFFSET
 reason = "failed: font load";
 next = C2D_FontLoadFromMem(copy, size);
cleanup:
 while (count) linearFree(skip[--count]);
 if (!next) goto failed;
 GSPGPU_FlushDataCache((u8 *)C2D_FontGetInfo(next) - offsetof(CFNT_s, finf), size);
 ta_io_log("font reseat", "moved: free edge");
 return next;
failed:
 ta_io_log("font reseat", reason);
 return NULL;
}

static int ta_io_button_style(void) { return config_button_style ? config_button_style() : -1; }
static const char *ta_io_ui_font_id(void) { return config_ui_font_id ? config_ui_font_id() : ""; }
static const char *ta_io_icon_pack_id(void) { return config_icon_pack_id ? config_icon_pack_id() : ""; }
static int ta_io_paper_style(void) { return config_paper_style ? config_paper_style() : -1; }

static const bb_theme_assets_io io = {
 .fopen = fopen,
 .fread = fread,
 .fseek = fseek,
 .ftell = ftell,
 .fclose = fclose,
 .malloc = malloc,
 .free = free,
 .linear_alloc = linearAlloc,
 .linear_free = linearFree,
 .log_msg = ta_io_log,
 .gsp_has_gpu_right = ta_io_gsp_right,
 .video_gpu_idle = video_gpu_idle,
 .flush_data_cache = ta_io_flush_cache,
 .store_data_cache = ta_io_store_cache,
 .detect_model = ta_io_detect_model,
 .decode_png_rgba = ta_io_decode_png_rgba,
 .tex_create = ta_io_tex_create,
 .tex_destroy = ta_io_tex_destroy,
 .font_load = ta_io_font_load,
 .font_free = ta_io_font_free,
 .font_reseat = ta_io_font_reseat,
 .button_style = ta_io_button_style,
 .paper_style = ta_io_paper_style,
 .ui_font_id = ta_io_ui_font_id,
 .icon_pack_id = ta_io_icon_pack_id,
};

void bb_theme_assets_bind(void)
{
 ta_mod = bb_resident_exports_get()->theme_assets;
 ta_mod->bind(&io);
}

bool theme_assets_sync_active(void) { return ta_mod->sync_active(); }
void theme_assets_notify_theme_change(void) { ta_mod->notify_theme_change(); }
void theme_assets_release_top(void) { ta_mod->release_top(); }
void theme_assets_restore_top(void) { ta_mod->restore_top(); }
bool theme_assets_load_preview(const bb_theme_pack *pack) { return ta_mod->load_preview(pack); }
void theme_assets_release_preview(void) { ta_mod->release_preview(); }
void theme_assets_shutdown(void) { ta_mod->shutdown(); }

bool theme_assets_image(bb_theme_tex_slot slot, C2D_Image *out)
{
 return out && ta_mod->image(slot, (bb_theme_img *)out);
}

C2D_Font theme_assets_body_font(void)
{
 return ta_mod ? (C2D_Font)ta_mod->body_font() : NULL;
}

uint32_t theme_assets_font_gen(void)
{
 return ta_mod ? ta_mod->font_gen() : 0u;
}

#else
#include "../../modules/resident/theme_assets.c"
#endif
