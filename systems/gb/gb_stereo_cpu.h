#ifndef BB_GB_STEREO_CPU_H
#define BB_GB_STEREO_CPU_H
#include <citro3d.h>
#include "core/libgambatte/include/bb_gb_stereo.h"

/* The two eye textures (gb_stereo_cpu.c): the core's finished eye pictures, uploaded like the flat picture. */
bool bb_gb_stereo_cpu_init(void);
void bb_gb_stereo_cpu_release(void);
C3D_Tex *bb_gb_stereo_cpu_draw(const uint16_t *eye, bool right, bool smooth);

/* Test builds (BB_UI_FIXTURES) only: the eye steps, stamped before each one, so a hang on hardware leaves the last
 * step in the log (gb_stereo_ctr.c's watchdog), and a stage from which the GPU work is skipped (sdmc:/3ds/BreadBox/
 * gb3d-skip.txt), to find a hanging step in few runs. Release builds compile both to nothing. */
enum {
 GB3D_PREPARE = 1, GB3D_REQUEST, GB3D_UPLOAD, GB3D_EYE_UPLOAD, GB3D_DRAWN, GB3D_ON_SCREEN, GB3D_PRESENTED, GB3D_STAGES
};
#ifdef BB_UI_FIXTURES
void bb_gb_stereo_stage(unsigned stage);
bool bb_gb_stereo_skip(unsigned stage);
#else
#define bb_gb_stereo_stage(stage) ((void)0)
#define bb_gb_stereo_skip(stage) false
#endif
#endif
