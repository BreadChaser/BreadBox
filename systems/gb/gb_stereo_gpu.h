#ifndef BB_GB_STEREO_GPU_H
#define BB_GB_STEREO_GPU_H
#include <citro3d.h>
#include "core/libgambatte/include/bb_gb_stereo.h"

bool bb_gb_stereo_gpu_init(void);
void bb_gb_stereo_gpu_release(void);
C3D_Tex *bb_gb_stereo_gpu_draw(const bb_gb_stereo_planes *, unsigned strength, bool smooth);
/* The CPU compositor's texture (gb_stereo_cpu.c, the default): the core's finished right eye, uploaded like the left. */
bool bb_gb_stereo_cpu_init(void);
void bb_gb_stereo_cpu_release(void);
C3D_Tex *bb_gb_stereo_cpu_draw(const uint16_t *right, bool smooth);

/* Test builds (BB_UI_FIXTURES) only: the right-eye steps, stamped before each one, so a hang on hardware leaves the last
 * step in the log (gb_stereo_ctr.c's watchdog), and a stage from which the GPU work is skipped (sdmc:/3ds/BreadBox/
 * gb3d-skip.txt), to find a hanging step in few runs. Release builds compile both to nothing. */
enum {
 GB3D_PREPARE = 1, GB3D_REQUEST, GB3D_WAIT_PREVIOUS, GB3D_WAITED, GB3D_UPLOAD, GB3D_SPLIT, GB3D_DT_BASE, GB3D_DT_OBJECT,
 GB3D_DT_FLAGS, GB3D_SETUP, GB3D_BASE_TARGET, GB3D_BASE_DRAW, GB3D_BASE_WINDOW, GB3D_RIGHT_CLEAR, GB3D_RIGHT_TARGET,
 GB3D_RIGHT_BASE, GB3D_STENCIL_SCENERY, GB3D_STENCIL_ACTOR, GB3D_OBJ_SCENERY, GB3D_OBJ_ACTOR, GB3D_RESTORE, GB3D_DRAWN,
 GB3D_ON_SCREEN, GB3D_PRESENTED, GB3D_STAGES
};
#ifdef BB_UI_FIXTURES
void bb_gb_stereo_stage(unsigned stage);
bool bb_gb_stereo_skip(unsigned stage);
#else
#define bb_gb_stereo_stage(stage) ((void)0)
#define bb_gb_stereo_skip(stage) false
#endif
#endif
