// Drive the production timing hooks with the same order as video_present_vsync.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "room.h"
#include "3ds.h"

static u64 tick = 1000;
static int steps = 1;
static unsigned freezes, slow_frames, lost_refreshes;
static char logs[16384];
void (*video_pre_draw)(void);
bool g_new3ds = true;

u64 svcGetSystemTick(void) { return tick; }
int svcGetThreadPriority(s32 *priority, int handle) { (void)priority; (void)handle; return -1; }
int svcSetThreadPriority(int handle, s32 priority) { (void)handle; (void)priority; return -1; }
float C3D_GetProcessingTime(void) { return 0; }
float C3D_GetDrawingTime(void) { return 0; }
int video_ui_steps(void) { return steps; }
void ht_freeze(void) { freezes++; }
void log_printf(const char *format, ...)
{
 if (strncmp(format, "pace: %sslow frame", 18) == 0) slow_frames++;
 if (strncmp(format, "refresh: lost", 13) == 0) lost_refreshes++;
 size_t offset = strlen(logs);
 va_list args;
 va_start(args, format);
 vsnprintf(logs + offset, sizeof(logs) - offset, format, args);
 va_end(args);
}

static void render(u64 elapsed, bool measured)
{
 if (measured) room_pace_frame("room home");
 tick += elapsed;
 room_pace_presented();
}

int main(void)
{
 room_pace_return_start();
 render(16667, false);
 assert(!room_pace_return_pending());
 room_pace_return_start();
 render(28000, true);
 assert(strstr(logs, "+28 ms from menu restore, first present gap 2 lost 1"));
 assert(freezes == 0 && lost_refreshes == 0);
 room_pace_diagnostic();
 render(65000, true);
 render(65000, true);
 assert(strstr(logs, "refresh: diagnostic gap 4 lost 3 in room home"));
 assert(freezes == 0 && lost_refreshes == 0);
 room_pace_diagnostic();
 render(16667, true);
 render(16667, true);
 slow_frames = 0;
 for (unsigned i=0; i<2500; i++) render(16667, false);
 render(16667, true);
 render(16667, true);
 assert(slow_frames == 0 && lost_refreshes == 0);
 render(50000, true);
 render(16667, true);
 assert(slow_frames == 1 && lost_refreshes == 1 && freezes == 1);
 render(16667, false);
 steps = 2;
 render(2 * 16715, true);
 render(3 * 16715, true);
 render(2 * 16715, true);
 render(6 * 16715, true);
 assert(strstr(logs, "refresh: lost 1 gap 3 in room home"));
 assert(strstr(logs, "refresh: lost 4 gap 6 in room home"));
 assert(lost_refreshes == 3 && freezes == 3);

 /* Stale-label regression: a label owned by an unloaded menu image must be copied, not aliased. */
 room_pace_restart();
 logs[0] = '\0';
 char *img_label = malloc(32);
 assert(img_label);
 strcpy(img_label, "settings");
 room_pace_frame(img_label);
 tick += 16667;
 room_pace_presented();
 room_pace_frame(img_label);
 tick += 16667;
 room_pace_presented();
 memset(img_label, 0xf0, 32);
 free(img_label);
 room_pace_restart();
 assert(strstr(logs, "refresh: settings frames "));
 assert(strstr(logs, "pace: settings 1 frames"));
 return 0;
}
