#ifndef BB_SPINE_KEPT_H
#define BB_SPINE_KEPT_H
/* What the shelf tells the kept shelf (spine_kept.c) when a game starts: a visible box's known colours, by cover name
 * (covers_name_hash of its key). */
#include <stdbool.h>
#include <stdint.h>
struct bb_system;
typedef struct { uint64_t key; uint32_t color, accent; bool nocover; int game; } spine_kept_color;   // key: the box's key hash; game: its cover id
int shelf_scene_keep_colors(spine_kept_color *out, int cap, const struct bb_system **sys);   // shelf_scene_spines.c
#endif
