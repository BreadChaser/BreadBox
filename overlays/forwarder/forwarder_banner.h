#pragma once

#include "bb_forwarder.h"

bool bb_forwarder_banner_system(const char *system);
bool bb_forwarder_banner_crop(const char *system);
bool bb_forwarder_banner_patch(uint8_t *banner, size_t size, const bb_forwarder_banner *art);
unsigned bb_forwarder_tile_index(unsigned x, unsigned y, unsigned width);
