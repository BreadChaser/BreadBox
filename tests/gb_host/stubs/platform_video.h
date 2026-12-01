#pragma once
#include <3ds.h>
#include <citro2d.h>
void video_hold(void);
bool video_gpu_has_previous(void);
bool video_gpu_retire(void);
bool video_gpu_wait_readers(void);
void video_texture_unbind(void);
