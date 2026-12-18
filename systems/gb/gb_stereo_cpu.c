/* The Game Boy eyes from the CPU compositor. The core composes the two finished 160x144 eye pictures
 * (core/.../video/bb_stereo_row.h) while its own picture stays the flat one; this file only puts each in a linear
 * texture with the same upload the flat picture uses (retro_host.c bb_retro_upload). No render target, no VRAM, no GX
 * transfer: nothing the flat picture does not already do on every console. GPL-2.0-or-later. */
#include <3ds.h>
#include <citro3d.h>
#include "cold_code.h"
#include "gb_stereo_cpu.h"
#include "retro_host.h"
#include "platform_video.h"
#include "video_close.h"
#include <string.h>

BB_MENU_OBJECT;

static C3D_Tex eyes[2] BB_SESSION_BSS;   /* left, right */

bool bb_gb_stereo_cpu_init(void)
{
 if(eyes[0].data && eyes[1].data)
  return true;
 for(unsigned i = 0; i < 2; ++i){
  C3D_Tex *eye = &eyes[i];
  if(eye->data)
   continue;
  if(!video_gpu_accepting() || !C3D_TexInit(eye, BB_GB_STEREO_TEXTURE, BB_GB_STEREO_TEXTURE, GPU_RGB565)){
   bb_gb_stereo_cpu_release();
   return false;
  }
  /* Clear the padding outside 160x144 once: with Smoothing (linear filtering) the edge texels are sampled. */
  memset(eye->data, 0, eye->size);
  if(video_gpu_accepting())
   GSPGPU_FlushDataCache(eye->data, eye->size);
  C3D_TexSetWrap(eye, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
 }
 return true;
}

/* The caller has retired the GPU queue. On an ordinary release replace the
 * texture binding before freeing a descriptor's backing memory. */
void bb_gb_stereo_cpu_release(void)
{
 if((eyes[0].data || eyes[1].data) && video_gpu_accepting())
  video_texture_unbind();
 for(unsigned i = 0; i < 2; ++i){
  if(!eyes[i].data)
   continue;
  C3D_TexDelete(&eyes[i]);   /* linearFree only, including terminal release */
  eyes[i] = (C3D_Tex){0};
 }
}

/* Called inside the frame after the flat picture's upload, which waited for the previous frame's GPU work: the GPU no
 * longer reads these textures. */
C3D_Tex *bb_gb_stereo_cpu_draw(const uint16_t *pixels, bool right, bool smooth)
{
 C3D_Tex *eye = &eyes[right];
 if(!eye->data || !video_gpu_accepting())
  return NULL;
 bb_gb_stereo_stage(GB3D_EYE_UPLOAD);
 if(!bb_retro_upload(eye->data, BB_GB_STEREO_TEXTURE, BB_GB_STEREO_TEXTURE, pixels, BB_GB_STEREO_WIDTH,
                     BB_GB_STEREO_HEIGHT, BB_GB_STEREO_WIDTH * sizeof(*pixels), RETRO_PIXEL_FORMAT_RGB565) ||
    !video_gpu_accepting())
  return NULL;
 GSPGPU_FlushDataCache(eye->data, eye->size);
 C3D_TexSetFilter(eye, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
 bb_gb_stereo_stage(GB3D_DRAWN);
 return eye;
}
