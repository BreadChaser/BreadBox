// Run the production queue with fake GSP calls. The close notification comes
// from inside frame recording, after the video caller's close check.
#include <assert.h>
#include <stdio.h>
#define gxCmdQueueRun __wrap_gxCmdQueueRun
#include "renderqueue.c"
#undef gxCmdQueueRun

static bool closing, rights = true, retire_on_wait, close_when_transferred;
static unsigned dispatches, stops, waits, flushes, copies;
u32 __ctru_linear_heap, __ctru_linear_heap_size;
u32 *gpuCmdBuf;
u32 gpuCmdBufSize, gpuCmdBufOffset;

bool aptShouldClose(void) { return closing; }
bool gspHasGpuRight(void) { return rights; }
u64 svcGetSystemTick(void) { static u64 tick; return ++tick; }
Result GSPGPU_FlushDataCache(const void *data, u32 size)
{ (void)data; (void)size; assert(!closing); ++flushes; return 0; }
Result video_gpu_flush_linear(const void *data, u32 size)
{ return GSPGPU_FlushDataCache(data, size); }
void gxCmdQueueStop(gxCmdQueue_s *queue)
{ assert(queue == pendingQueue); ++stops; }
void gxCmdQueueClear(gxCmdQueue_s *queue) { queue->numEntries = 0; }
void __real_gxCmdQueueRun(gxCmdQueue_s *queue)
{ assert(queue == pendingQueue && queue->numEntries); ++dispatches; }
Result __real_GX_TextureCopy(u32 *src, u32 sd, u32 *dst, u32 dd, u32 size, u32 flags)
{
 assert(src && dst && !sd && !dd && size == 128 && flags == GX_TRANSFER_RAW_COPY(1));
 ++buildQueue->numEntries;
 ++copies;
 return 0;
}
static ThreadFunc refresh_event, bottom_event;
static unsigned refresh_hooks;
void gspSetEventCallback(GSPGPU_Event id, ThreadFunc cb, void *data, bool once)
{
 assert((id == GSPGPU_EVENT_VBlank0 || id == GSPGPU_EVENT_VBlank1) && !data && !once);
 if (id == GSPGPU_EVENT_VBlank1) { bottom_event = cb; return; }
 refresh_event = cb; ++refresh_hooks;
}
void home_and_back(void);   // citro3d's own APT hook, linked as the app links it (home_hook.c)
void gfxScreenSwapBuffers(gfxScreen_t screen, bool stereo) { (void)screen; (void)stereo; }
void LightEvent_Clear(LightEvent *event) { event->state = -2; }
void LightEvent_Signal(LightEvent *event) { event->state = 1; }
int LightEvent_TryWait(LightEvent *event) { return event->state == 1; }
void LightEvent_Wait(LightEvent *event) { assert(LightEvent_TryWait(event)); }
int LightEvent_WaitTimeout(LightEvent *event, s64 timeout)
{
 assert(timeout > 0 && timeout <= 100000000);
 ++waits;
 if(retire_on_wait)LightEvent_Signal(event);
 return retire_on_wait ? 0 : 1;
}
bool C3Di_SplitFrame(u32 **commands, u32 *size)
{
 static u32 command;
 *commands = &command;
 *size = 1;
 return true;
}
Result GX_ProcessCommandList(u32 *addr, u32 size, u8 flags)
{ (void)addr; (void)size; (void)flags; ++buildQueue->numEntries; return 0; }
u8 video_cache_command_list(const void *commands, u32 bytes, u8 flags)
{ (void)commands; (void)bytes; return flags; }
u8 video_cache_frame_end(u8 flags) { return flags; }
void gpustereo_frame_end(void) {}
void C3D_FrameBufTransfer(C3D_FrameBuf *fb, gfxScreen_t screen, gfx3dSide_t side, u32 flags)
{
 (void)fb; (void)screen; (void)side; (void)flags;
 ++buildQueue->numEntries;
 if(close_when_transferred)closing = true;
}

static void snapshots(gxCmdQueue_s *queue)
{
 u32 pixel = 0;
 video_gpu_copy_status status = VIDEO_COPY_IDLE;
 buildQueue = queue;
 queue->maxEntries = 32;
 gxCmdQueueSetCallback(queue, onQueueFinish, NULL);

 // A completed copy publishes its result before the next owner can clear it.
 closing = false;
 inFrame = true;
 gpuCmdBufSize = 1u << 18;
 assert(video_gpu_snapshot_copy(&pixel, &pixel, 128, &status));
 assert(status == VIDEO_COPY_PENDING && copies == 1);
 assert(!video_gpu_snapshot_copy(&pixel, &pixel, 128, &status));
 C3D_FrameEnd(GX_CMDLIST_FLUSH);
 assert(status == VIDEO_COPY_PENDING && pendingQueue == queue);
 queue->callback(queue);
 assert(status == VIDEO_COPY_READY && queue->callback == onQueueFinish && !queue->user);
 assert(video_gpu_wait_readers() && !pendingQueue);

 // Dropping an unsubmitted frame or refusing its dispatch both cancel the copy.
 for (unsigned submitted = 0; submitted < 2; ++submitted) {
  inFrame = true;
  gpuCmdBufSize = 1u << 18;
  assert(video_gpu_snapshot_copy(&pixel, &pixel, 128, &status));
  assert(status == VIDEO_COPY_PENDING);
  closing = true;
  if (submitted)
   C3D_FrameEnd(GX_CMDLIST_FLUSH);
  else
   video_gpu_discard_frame();
  assert(status == VIDEO_COPY_CANCELLED && queue->callback == onQueueFinish && !queue->user);
  assert(!inFrame && !pendingQueue && !queue->numEntries);
  closing = false;
 }
}

int main(void)
{
 static gxCmdQueue_s queue;
 static C3D_RenderTarget left;
 buildQueue = &queue;
 linkedTarget[0] = &left;

 left.used = inFrame = close_when_transferred = true;
 C3D_FrameEnd(0);
 assert(closing && !inFrame && !left.used && flushes == 1);
 assert(dispatches == 0 && !pendingQueue && !queue.numEntries && !needSwapTop);
 assert(video_gpu_retire() && waits == 0);

 // A previous frame that was accepted may still be reading. Closing drops
 // only the CPU recording, preserving the outstanding batch until it signals.
 closing = close_when_transferred = false;
 left.used = inFrame = true;
 C3D_FrameEnd(0);
 assert(dispatches == 1 && pendingQueue == &queue);
 buildQueue = &extraQueue;
 left.used = inFrame = closing = true;
 extraQueue.numEntries = 1;
 assert(!video_gpu_retire());
 assert(!inFrame && !left.used && pendingQueue == &queue && !extraQueue.numEntries);
 assert(waits == 1 && stops == 0 && dispatches == 1);
 rights = false;
 assert(!video_gpu_retire() && waits == 1 && stops == 0);
 rights = retire_on_wait = true;
 assert(video_gpu_retire() && stops == 1 && !pendingQueue);
 snapshots(&queue);

 // The game loop's refresh clock takes over the vblank callback once and keeps citro3d's own frame count going.
 assert(video_refresh_tick() == 0 && refresh_hooks == 1);
 u32 frames = C3D_FrameCounter(0);
 refresh_event(NULL);
 u32 first = video_refresh_tick();
 assert(first && C3D_FrameCounter(0) == frames + 1);
 refresh_event(NULL); refresh_event(NULL);
 assert(video_refresh_tick() > first && refresh_hooks == 1);

 // The HOME Menu: citro3d takes both callbacks out and puts its own back. The clock must go on, from a new refresh.
 for (unsigned times = 0; times < 3; times++) {
  u32 before = video_refresh_tick();
  home_and_back();
  assert(refresh_event && bottom_event);
  assert(video_refresh_tick() == 0);
  frames = C3D_FrameCounter(0);
  u32 bottom = C3D_FrameCounter(1);
  for (unsigned i = 0; i < 120; i++) { refresh_event(NULL); bottom_event(NULL); }
  assert(video_refresh_tick() > before);
  assert(C3D_FrameCounter(0) == frames + 120 && C3D_FrameCounter(1) == bottom + 120);
 }
 puts("Render queue discards close-interrupted frames and retains active readers until signaled: PASS");
}
