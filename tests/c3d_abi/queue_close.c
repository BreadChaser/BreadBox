// Run the production queue with fake GSP calls. The close notification comes
// from inside frame recording, after the video caller's close check.
#include <assert.h>
#include <stdio.h>
#define gxCmdQueueRun __wrap_gxCmdQueueRun
#include "renderqueue.c"
#undef gxCmdQueueRun

static bool closing, rights = true, retire_on_wait, close_when_transferred;
static unsigned dispatches, stops, waits, flushes;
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
 puts("Render queue discards close-interrupted frames and retains active readers until signaled: PASS");
}
