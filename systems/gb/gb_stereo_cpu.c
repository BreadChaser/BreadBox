/* The Game Boy right eye from the CPU compositor (the default; BB_GB_LAYER3D_GPU=1 builds the PICA one). The core
 * composes the finished 160x144 right-eye picture (core/.../video/bb_stereo_row.h); this file only puts it in a linear
 * texture with the same upload the left eye uses (retro_host.c bb_retro_upload). No render target, no VRAM, no GX
 * transfer: nothing the left eye does not already do on every console. GPL-2.0-or-later. */
#include <3ds.h>
#include <citro3d.h>
#include "cold_code.h"
#include "gb_stereo_gpu.h"
#include "retro_host.h"
#include "platform_video.h"
#include "video_close.h"
#include <string.h>

BB_MENU_OBJECT;

static C3D_Tex right_eye BB_SESSION_BSS;

bool bb_gb_stereo_cpu_init(void)
{
 if(right_eye.data)
  return true;
 if(!video_gpu_accepting() || !C3D_TexInit(&right_eye, BB_GB_STEREO_TEXTURE, BB_GB_STEREO_TEXTURE, GPU_RGB565))
  return false;
 /* Clear the padding outside 160x144 once: with Smoothing (linear filtering) the edge texels are sampled. */
 memset(right_eye.data, 0, right_eye.size);
 if(video_gpu_accepting())
  GSPGPU_FlushDataCache(right_eye.data, right_eye.size);
 C3D_TexSetWrap(&right_eye, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
 return true;
}

/* The caller has retired the GPU queue. On an ordinary release replace the
 * texture binding before freeing its descriptor's backing memory. */
void bb_gb_stereo_cpu_release(void)
{
 if(!right_eye.data)
  return;
 if(video_gpu_accepting())
  video_texture_unbind();
 C3D_TexDelete(&right_eye);   /* linearFree only, including terminal release */
 right_eye = (C3D_Tex){0};
}

/* Called inside the frame after the left eye's upload, which waited for the previous frame's GPU work: the GPU no
 * longer reads this texture. */
C3D_Tex *bb_gb_stereo_cpu_draw(const uint16_t *right, bool smooth)
{
 if(!right_eye.data || !video_gpu_accepting())
  return NULL;
 bb_gb_stereo_stage(GB3D_DT_BASE);
 if(!bb_retro_upload(right_eye.data, BB_GB_STEREO_TEXTURE, BB_GB_STEREO_TEXTURE, right, BB_GB_STEREO_WIDTH,
                     BB_GB_STEREO_HEIGHT, BB_GB_STEREO_WIDTH * sizeof(*right), RETRO_PIXEL_FORMAT_RGB565) ||
    !video_gpu_accepting())
  return NULL;
 GSPGPU_FlushDataCache(right_eye.data, right_eye.size);
 C3D_TexSetFilter(&right_eye, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
 bb_gb_stereo_stage(GB3D_DRAWN);
 return &right_eye;
}
