/* Platform calls used by the linked save controller. */
#include <stdbool.h>
#include <stdint.h>
bool aptShouldClose(void);
bool gspHasGpuRight(void);
void svcSleepThread(int64_t ns);
