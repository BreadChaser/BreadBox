#ifndef BB_ROOM_STEAM_H
#define BB_ROOM_STEAM_H

#include <stdbool.h>

typedef struct {
	int buffer;
	unsigned frames;
} room_steam;

static inline void room_steam_reset(room_steam *steam)
{
	*steam = (room_steam){ .buffer = -1 };
}

// A fresh stream has nothing to draw until its first eye has built a buffer.
static inline int room_steam_step(room_steam *steam, bool has_indices, bool first_eye, bool *rebuild)
{
	*rebuild = false;
	if (!has_indices)
		return -1;
	if (first_eye && (steam->buffer < 0 || ++steam->frames == 3)) {
		steam->buffer = steam->buffer == 1 ? 0 : 1;
		steam->frames = 0;
		*rebuild = true;
	}
	return steam->buffer;
}

#endif
