/* GPL-2.0-or-later. Upload the normal mono picture without changing the core. */
#include "gba_picture_host.h"
#include "gba_upload.h"
#include "bb_save.h"
#include "platform_video.h"

extern bool dev_remote;

__attribute__((section(".gba_upload.text")))
bool gba_frame_upload_mono(const gba_picture_host *host,const void *pixels,size_t pitch)
{
    *host->last_video=svcGetSystemTick();
    host->track(pixels,pitch);
    if(*host->probe)return false;

    if(dev_remote)++*host->drawn;
    video_gpu_frame_begin();
    video_gpu_wait_previous();
    C3D_Tex *tex=host->texture[0];
    gba_upload_tiles_paired(tex->data,pixels,pitch);
    GSPGPU_FlushDataCache(tex->data,tex->size);

    *host->stereo_frame=false;
    *host->indexed_picture=false;
    bb_session_set_stereo(false);
    C2D_Prepare();
    *host->picture_ready=true;
    return true;
}
