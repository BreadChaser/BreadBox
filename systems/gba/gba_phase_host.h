/* GPL-2.0-or-later. Stereo phase selection for the GBA frame loop. */
#ifndef BB_GBA_PHASE_HOST_H
#define BB_GBA_PHASE_HOST_H

#include "../common/retro_host.h"

void gba_phase_run(bb_retro_host *host, uint32_t held, bool skip);
void gba_phase_video(const void *data, unsigned width, unsigned height, size_t pitch);

#endif
