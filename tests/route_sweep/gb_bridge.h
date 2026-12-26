/* Host bridge compiling the real Game Boy adapter (systems/gb/sys_gb.c + gb_cart.c). */
#ifndef ROUTE_SWEEP_GB_BRIDGE_H
#define ROUTE_SWEEP_GB_BRIDGE_H

#include "bb_move.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool gb_bridge_make_rom(const char *path, const char *title, unsigned char seed,
	char full_key[32], char sampled_key[32],
	unsigned char owner_rec[44], size_t *owner_rec_len, char owner_hex16[17]);

bool gb_bridge_slot_header(const char *path, unsigned char *out);
void gb_bridge_plan_scope(bool open);
bool gb_bridge_plan_path(const char *path, bb_move_plan *out);
int gb_bridge_move_path(const char *path);
bool gb_bridge_settings_route(const char *path);
int gb_bridge_launch_folder(const char *path, char folder[512]);
int gb_bridge_launch_route(const char *path);

#endif
