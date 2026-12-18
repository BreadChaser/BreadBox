/* GPL-2.0-or-later. Keep the existing 2D phase filter active in fast stereo. */
#include "gba_alternation.h"
#include "gba_phase_host.h"
#include "gba_picture_host.h"
#include "gba_settings.h"
#include "gba_speed.h"

/* The aliases in gba.c preserve the original local BSS layout. */
extern unsigned video_gba_frames, video_gba_lock_hold, video_gba_probe_count;
extern unsigned video_gba_stereo_mode, video_gba_stereo_phase;
extern bool video_gba_phase_lock, video_gba_probe_frame, video_gba_skip_video;
extern bool video_gba_stereo_force, ui_wants_3d;

void gba_phase_run(bb_retro_host *host, uint32_t held, bool skip)
{
    if (ui_wants_3d && video_gba_stereo_mode != 30 &&
        gba_phase_locked(video_gba_lock_hold, gba_settings.core_frame_blend,
                         gba_speed_ff(), video_gba_stereo_force)) {
        video_gba_phase_lock = true;
        skip = gba_phase_skip(true, video_gba_frames, skip, &video_gba_probe_count,
                              &video_gba_probe_frame);
        video_gba_skip_video = skip;
    }
    gba_phase_prime_stereo(video_gba_phase_lock, video_gba_stereo_mode, video_gba_frames,
                           &video_gba_stereo_phase);
    bb_retro_run_frame(host, held, skip);
}

void gba_phase_video(const void *data, unsigned width, unsigned height, size_t pitch)
{
    /* Use the left eye for detection. Stereo probes render both eyes and the
     * ordinary upload callback drops the pair before touching either texture. */
    if (data && width == 240 && height == 160 && *gba_picture_bridge.texture_ready &&
        ui_wants_3d && video_gba_stereo_mode != 30 && !video_gba_stereo_force &&
        !gba_settings.frame_blend)
        gba_picture_bridge.track(data, pitch);
    gba_picture_video(data, width, height, pitch);
}
