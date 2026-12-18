#ifndef BB_GBA_SPINE_PUBLISHER_H
#define BB_GBA_SPINE_PUBLISHER_H
#include <stdint.h>

/* A GBA cartridge's identified licensee, or zero if the release is unknown. */
uint8_t gba_spine_publisher_id(const char *path);
const char *gba_spine_publisher_name(uint8_t id);

#endif
