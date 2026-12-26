#pragma once

#include <stdbool.h>

typedef enum {
	VIDEO_COPY_IDLE,
	VIDEO_COPY_PENDING,
	VIDEO_COPY_READY,
	VIDEO_COPY_CANCELLED,
} video_gpu_copy_status;

// Record on the open render queue. GPU ownership of the destination ends
// when the queue publishes READY or CANCELLED.
bool video_gpu_snapshot_copy(void *dst, const void *src, unsigned size, video_gpu_copy_status *status);
