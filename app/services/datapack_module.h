/* App services used by the boot-loaded data-pack state machine.
 * The app retains network scheduling, filesystem and preset/cheat ownership. */
#ifndef BB_DATAPACK_MODULE_H
#define BB_DATAPACK_MODULE_H
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "app_version.h"
#include "bb_cheatdb.h"
#include "datapack_internal.h"
#include "preset_pack.h"
#include "safefile.h"

void log_printf(const char *fmt, ...);

struct bb_datapack_io {
	int *(*error)(void);
	bool (*card_space)(unsigned *cluster, unsigned long long *bytes);
	long long (*now_ms)(void);
	__typeof__(time) *time;
	__typeof__(malloc) *malloc;
	__typeof__(calloc) *calloc;
	__typeof__(free) *free;
	__typeof__(log_printf) *log_printf;
	__typeof__(fopen) *fopen;
	__typeof__(fread) *fread;
	__typeof__(ferror) *ferror;
	__typeof__(feof) *feof;
	__typeof__(fclose) *fclose;
	__typeof__(fprintf) *fprintf;
	__typeof__(sscanf) *sscanf;
	__typeof__(snprintf) *snprintf;
	__typeof__(stat) *stat;
	__typeof__(mkdir) *mkdir;
	__typeof__(rename) *rename;
	__typeof__(unlink) *unlink;
	__typeof__(bb_app_data_version) *bb_app_data_version;
	__typeof__(defaults_version) *defaults_version;
	__typeof__(safe_recover) *safe_recover;
	__typeof__(safe_begin) *safe_begin;
	__typeof__(safe_finish) *safe_finish;
	__typeof__(dp_clear) *dp_clear;
	__typeof__(dp_manifest_move) *dp_manifest_move;
	__typeof__(dp_read) *dp_read;
	__typeof__(dp_unpack) *dp_unpack;
	__typeof__(dp_verify) *dp_verify;
	__typeof__(bb_cheatdb_close) *bb_cheatdb_close;
	__typeof__(bb_cheatdb_set_packs) *bb_cheatdb_set_packs;
	__typeof__(bb_cheatdb_verify) *bb_cheatdb_verify;
	__typeof__(game_presets_builtin_pack) *game_presets_builtin_pack;
	__typeof__(game_presets_init) *game_presets_init;
	__typeof__(game_presets_discard) *game_presets_discard;
	__typeof__(game_presets_prepare) *game_presets_prepare;
	__typeof__(game_presets_publish) *game_presets_publish;
};

#endif
