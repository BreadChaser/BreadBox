/* Freestanding binding for the shared host-tested manifest model. */
#define BB_NEW_GAME_FOLDERS 1
#include "save_slots_overlay.h"
#include "../../app/services/bb_gen_internal.h"
#include "bb_progress_owner.h"
#include <stdio.h>
#include <stdlib.h>

#define bbg_lease_valid(...) bb_save_slots_io->lease_valid(__VA_ARGS__)
#define bbg_recover(...) bb_save_slots_io->recover_game(__VA_ARGS__)
#define bbg_open_dir(...) bb_save_slots_io->open_dir(__VA_ARGS__)
#define bbp_slot_receipt_state(...) bb_save_slots_io->receipt(__VA_ARGS__)
#define bbg_recover_file(...) bb_save_slots_io->recover_file(__VA_ARGS__)
#define bbg_dir_slurp(...) bb_save_slots_io->slurp(__VA_ARGS__)
#define bbg_dir_stat(...) bb_save_slots_io->dir_stat(__VA_ARGS__)
#define bbg_stage_file(...) bb_save_slots_io->stage(__VA_ARGS__)
#define bbg_install_file(...) bb_save_slots_io->install(__VA_ARGS__)
#define bbg_replace_file bb_slot_replace
#define free(...) bb_save_slots_io->free(__VA_ARGS__)
#define snprintf(...) bb_save_slots_io->format(__VA_ARGS__)
#define bbfs_mkdir(...) bb_save_slots_io->mkdir(__VA_ARGS__)
#define bbfs_stat(...) bb_save_slots_io->stat(__VA_ARGS__)
#define bbfs_list(...) bb_save_slots_io->list(__VA_ARGS__)
#define bbg_hash_mem(...) bb_save_slots_io->hash_mem(__VA_ARGS__)

/* bbg_replace_file from the app's two halves (stage, install) */
bbg_result bb_slot_replace(const bbg_dir *dir, const char *name, const void *data, size_t len, const char *aside)
{
	char leaf[BBG_REL];
	bbg_result r = bbg_recover_file(dir, name, aside);
	if (r == BBG_OK || r == BBG_ABSENT) r = bbg_stage_file(dir, name, data, len, leaf);
	return r == BBG_OK ? bbg_install_file(dir, name, leaf, aside) : r;
}

#include "../../app/services/bb_slot_store.c"
