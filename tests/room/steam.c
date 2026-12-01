#include <assert.h>
#include "room_steam.h"

int main(void)
{
	room_steam steam;
	bool rebuild;
	room_steam_reset(&steam);
	assert(room_steam_step(&steam, true, false, &rebuild) == -1 && !rebuild);
	assert(room_steam_step(&steam, true, true, &rebuild) == 1 && rebuild);
	assert(room_steam_step(&steam, true, false, &rebuild) == 1 && !rebuild);
	assert(room_steam_step(&steam, true, true, &rebuild) == 1 && !rebuild);
	assert(room_steam_step(&steam, true, true, &rebuild) == 1 && !rebuild);
	assert(room_steam_step(&steam, true, true, &rebuild) == 0 && rebuild);
	room_steam_reset(&steam);  // the previous buffer and cadence are invalid after a reload
	assert(room_steam_step(&steam, false, true, &rebuild) == -1 && !rebuild);
	assert(room_steam_step(&steam, true, false, &rebuild) == -1 && !rebuild);
	assert(room_steam_step(&steam, true, true, &rebuild) == 1 && rebuild);
	assert(room_steam_step(&steam, false, false, &rebuild) == -1 && !rebuild);
}
