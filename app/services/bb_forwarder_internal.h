#pragma once

#include <stdbool.h>
#include <stdint.h>

bool bb_forwarder_utf8_next(const uint8_t **text, uint32_t *scalar);
