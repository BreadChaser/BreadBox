#pragma once
#include <stdint.h>

typedef struct {
	uint8_t *data;
	uint16_t w, h;
	uint8_t light, publisher;
} spine_logo_pixels;

enum spine_logo_answer { SPINE_LOGO_FOUND, SPINE_LOGO_MISSING, SPINE_LOGO_RETRY, SPINE_LOGO_STOP };
