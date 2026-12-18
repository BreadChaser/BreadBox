/* Loading and publishing preset packs, independent of controller input. */
#ifndef BB_PRESET_PACK_H
#define BB_PRESET_PACK_H
#include <stdbool.h>

/* Bump if preset_schema.def gains values an older parser rejects. */
#define PRESET_SCHEMA_VERSION 1
void game_presets_init(const char *builtin_dir, const char *sd_dir);
typedef struct game_preset_pack game_preset_pack;
game_preset_pack *game_presets_prepare(const char *dir, int version, unsigned files, bool (*stop)(void));
void game_presets_discard(game_preset_pack *pack);
void game_presets_publish(game_preset_pack *pack, const char *dir);
#ifndef __3DS__
bool game_presets_validate(const char *builtin_dir, const char *dir, int version, unsigned files);
#endif
int game_presets_pack(void);
int game_presets_builtin_pack(void);
int defaults_version(void);

#endif
