/* Console budget checks are outside the portable registry/session controller. */
#include <malloc.h>
#include <reent.h>
#include "cold_code.h"
#include "bb_arena.h"
#include "../../build/systems/arena-size.h"
#include "icons.h"
#include "app_log.h"
#include "app_config.h"
#include "last_picture.h"
#include "bb_platform.h"
#include "platform_video.h"
#include "ui.h"
#include "covers.h"
#include "uisound.h"
#include "playlog.h"
#include "app_main.h"
#include "bb_system.h"
#include "icons.h"
#include "scene.h"
#include "bb_index.h"
#include "shelf.h"
#include "room.h"
#include "bb_memprobe.h"
#include "bb_save.h"
#include "libui.h"
#include "whatsnew.h"
extern char *fake_heap_end;
uint32_t bb_heap_available(void)
{
 return bb_heap_bytes((unsigned)mallinfo().fordblks,(uintptr_t)_sbrk_r(_impure_ptr,0),(uintptr_t)fake_heap_end);
}
unsigned bb_platform_model(void) {return g_new3ds?BB_NEW:BB_OLD;}
bool bb_platform_budget(const bb_system_t *system)
{
 unsigned model=g_new3ds?BB_NEW:BB_OLD;
 const bb_budget *b=&system->budget[model];
 if(!(system->models & (1u<<model)) || b->keep_kib)return false;
 unsigned heap=bb_heap_available();
 return b->heap_kib<=heap/1024 &&
        b->linear_kib<=linearSpaceFree()/1024 && b->exec_kib<=BB_EXEC_BYTES/1024;
}

/* A GPU copy whose end is really waited for (video.c's thumbnail of the game's picture): through
 * citro3d's own queue, waited for at its frame boundary. C3D_SyncTextureCopy waits for a PPF
 * event, and one an earlier transfer left latched (the frame presented just before) let it
 * return while the copy still ran: the picture's first rows were read before they came (the
 * Continue picture's noisy top strip after a quit, Old 3DS). Outside video.c: its pinned code. */
void bb_sync_texture_copy(u32 *in, u32 indim, u32 *out, u32 outdim, u32 size, u32 flags)
{
 C3D_FrameBegin(0);
 GX_TextureCopy(in,indim,out,outdim,size,flags);
 C3D_FrameEnd(0);
 video_gpu_idle();
}

void bb_platform_restore_menu(void)
{
 room_pace_return_start();
 if(!aptShouldClose()) {
  bb_index_start(g_cfg.games_dir,false);
  if(gspHasGpuRight())music_reload();
  if(gspHasGpuRight())icons_preload();
  /* the room's 400x240 target before the bookshelf's spine atlases take the
   * VRAM (after a game the library opens first): the order of a fresh start */
  if(gspHasGpuRight())room_scene_open();
  if(gspHasGpuRight()){libui_init();bb_whatsnew_prepare();}
  shelf_restore_request();
 }
}

bool bb_platform_claim(const bb_system_t *s)
{
 return bb_exec_claim(s);
}
void bb_platform_drop(void)
{
 bb_exec_release();
 bb_mem_probe("system ended",NULL);
}

int bb_platform_count(const bb_system_t *system)
{
 return bb_index_count(system);
}
