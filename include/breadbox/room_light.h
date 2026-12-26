// The Room's light textures: who owns what, and the state the lightmapped draw leaves (room_light.c; portable, tested
// on the host in tests/room/light.c). room_scene.c supplies the GPU side as `room_light_ops`.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "room.h"

enum { ROOM_LIGHT_STYLES = 4, ROOM_LIGHT_IDLE = ROOM_LIGHT_STYLES };   // texture slots: one a style, then the idle texel

typedef struct {
	void *(*alloc)(size_t bytes);          // linear memory, NULL when there is none
	void (*release)(void *p);
	// a slot's texture from RGB8 texels in the PICA's layout; false leaves the slot without one
	bool (*tex_make)(int slot, const void *texels, unsigned w, unsigned h, size_t bytes);
	void (*tex_delete)(int slot);          // frees it and forgets its storage
	void (*uv_ready)(void *uv, size_t bytes, int style);    // the uv stream is filled: flush it, build the active style's buffer
	// the draw: texture unit 1, the two-stage combiner (lit) or the one stage every other draw uses, the four-attribute
	// layout of a style (>= 0) or the three-attribute one (-1), the room's triangles
	void (*bind)(int slot);
	void (*stage)(bool lit);
	void (*layout)(int style);
	void (*draw)(void);
} room_light_ops;

typedef struct {
	void *uv;                              // every vertex's lightmap uv (linear memory)
	bool made[ROOM_LIGHT_STYLES];          // the styles' lightmaps that exist
	bool idle;                             // the idle texel exists (from the first load to the app's exit)
} room_light;                              // all zero = nothing owned

// The lightmapped draw's vertex layout as data: four attributes (0 position + slot, four shorts; 1 uv, two shorts;
// 2 colour, four bytes; 3 lightmap uv, two shorts) from three streams. room_scene.c builds its loaders and buffers
// from these tables; tests/room/light.c holds them to each other (every attribute from exactly one stream, each
// stream's stride the bytes of what it carries).
typedef struct { unsigned char bytes, count; } room_light_attr;                 // one component's size, how many
typedef struct { unsigned char stride, attrs; unsigned short order; } room_light_stream;   // order: an attribute per nibble, 0xC = four bytes skipped
enum { ROOM_LIGHT_ATTRS = 4, ROOM_LIGHT_STREAMS = 3, ROOM_LIGHT_STREAM_VERTEX = 0, ROOM_LIGHT_STREAM_COLOUR = 1, ROOM_LIGHT_STREAM_UV = 2 };
extern const room_light_attr room_light_attrs[ROOM_LIGHT_ATTRS];
extern const room_light_stream room_light_streams[ROOM_LIGHT_STREAMS];

// Everything the active room style's light needs. On any failure nothing of this load is left behind (the idle texel may stay).
bool room_light_load(room_light *l, const room_light_ops *o, const room_file *f, const void *file, int style);
// Switch to another style's lightmap while keeping the previous style intact if allocation fails.
bool room_light_switch(room_light *l, const room_light_ops *o, const room_file *f, const void *file, int style);
// The room goes away (a game starts, a load failed): the uv stream and the styles' lightmaps. The idle texel stays:
// texture unit 1 keeps pointing at it, so nothing the GPU state names is ever freed. Safe to call again.
void room_light_release(room_light *l, const room_light_ops *o);
// The app exits: also the idle texel.
void room_light_exit(room_light *l, const room_light_ops *o);
// The room's own draw with its style's lightmap. Afterwards unit 1 holds the idle texel, the combiner is the one
// stage and the layout the three-attribute one, whatever else is drawn next.
void room_light_draw(const room_light *l, const room_light_ops *o, int style);
