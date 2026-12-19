// Drawings on the notebook pages: the player draws on a page with the stylus and the drawing stays on that page.
// The model (portable, host test doodle): a page's drawing is a list of pencil and eraser strokes in one fixed-size
// file per page under <SD>/doodles, written through the crash-safe file code. The app (doodle.c, components/doodle.inc)
// keeps the shown page's drawing in a texture in linear memory and draws it between the paper and the writing.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---------------------------------------------------------------- the canvas and the file (portable)
#define DOODLE_W 320                 // the drawing covers the touch screen above the button bar (sheet coordinates)
#define DOODLE_H 200
#define DOODLE_FILE_BYTES 8192       // every page's file is this size: the stroke list, then zeros
#define DOODLE_KEY_MAX 96            // a page's name, with its end
#define DOODLE_HEAD 12               // magic, check, bytes used, strokes, key length; then the key
#define DOODLE_STROKE_HEAD 6         // tool, points, first x, first y
#define DOODLE_STEP_MAX 127          // the furthest one stored step moves (longer moves are split)
#define DOODLE_INDEX_MAX 1024        // pages with a drawing the listing remembers (more: each page looks for its file)

enum { DOODLE_SOFT, DOODLE_SHARP, DOODLE_ERASER, DOODLE_TOOLS };

typedef struct {
	uint8_t file[DOODLE_FILE_BYTES];   // the file's bytes as they will be written
	uint16_t used;                     // bytes in use (header, key, strokes)
	uint16_t strokes;
	uint16_t open;                     // the stroke being drawn: its offset, 0 none
	int16_t lx, ly;                    // its last stored point
	float sx, sy;                      // the smoothed stylus
	bool full;                         // the page has no room left for the stroke being drawn
	bool changed;                      // something changed since the last save
	bool loaded, blocked;              // verified page, or a read failure that forbids editing
} doodle_t;

typedef struct { float x0, y0, x1, y1; int tool; } doodle_seg;

uint32_t doodle_key_hash(const char *key);
const char *doodle_key_norm(const char *page, char out[DOODLE_KEY_MAX]);   // the name as stored (long ones: start + hash)
void doodle_init(doodle_t *d, const char *key);
const char *doodle_key(const doodle_t *d, char out[DOODLE_KEY_MAX]);
bool doodle_empty(const doodle_t *d);
// The stylus touches (x, y) in sheet coordinates with this tool. true: *seg is a new piece to draw.
bool doodle_pen(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg);
void doodle_pen_up(doodle_t *d);
bool doodle_undo(doodle_t *d);          // the last stroke goes; false: nothing to undo
void doodle_clear(doodle_t *d);
// A whole file image is a good drawing: magic, check, length, every stroke inside the canvas, the key.
bool doodle_valid(const uint8_t *file, size_t size);
bool doodle_head_ok(const void *head);  // the first DOODLE_HEAD bytes look like a drawing

// ---------------------------------------------------------------- drawing mode's input (portable)
typedef struct { uint32_t touch, b, y, l, r, x; } doodle_keys;   // the platform's key bits
typedef struct { int tool; bool armed, pen, lift, resume; } doodle_editor;   // armed: lifted since drawing opened;
                                                                         // resume: a button ended the stroke, the stylus is still down
enum { DOODLE_DO_NOTHING, DOODLE_DO_DRAW, DOODLE_DO_UNDO, DOODLE_DO_TOOL, DOODLE_DO_ERASE_PAGE, DOODLE_DO_DONE };
enum { DOODLE_TAB_SOFT, DOODLE_TAB_SHARP, DOODLE_TAB_ERASER, DOODLE_TAB_UNDO, DOODLE_TAB_DONE, DOODLE_TABS };
void doodle_editor_open(doodle_editor *e);
// One frame: what the buttons and the stylus at (x, y) ask for. Only a touch that starts on the page draws (never the
// tap that opened drawing, never one that starts on the tray); *first: a new stroke. e->lift: a stroke ended.
int doodle_editor_step(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first);
bool doodle_pencil_hit(int x, int y);   // the pencil button's tap box
int doodle_tray_tab(int x);             // the tray tab under x

// ---------------------------------------------------------------- drawing it (portable)
// The layer is one byte of pencil per pixel (0 paper .. 255 full pencil). plot() is told a pixel and its new value.
typedef struct {
	uint8_t (*get)(void *ctx, int x, int y);
	void (*set)(void *ctx, int x, int y, uint8_t v);
	void *ctx;
	int x0, y0, x1, y1;                // the pixels touched since the caller last reset them (inclusive)
	unsigned visited;                  // pixels looked at (the cost: tests/doodle bounds it for the worst stroke)
} doodle_raster;
void doodle_stamp(doodle_raster *r, const doodle_seg *s);
void doodle_render(doodle_raster *r, const doodle_t *d);   // every stroke, in order (the caller cleared the layer)
float doodle_tool_radius(int tool);

// ---------------------------------------------------------------- the SD card (portable: stdio and safefile)
void doodle_store_root(const char *dir);   // the folder (default <SD>/doodles); tests point it elsewhere
bool doodle_store_ready(void);             // a folder is set (the test-hook build has none until a session gives it)
bool doodle_path(char *out, size_t size, const char *key);   // false when no folder is set
// The page's drawing: true when one was read; false leaves d empty for key (none, damaged or unreadable).
bool doodle_load(doodle_t *d, const char *key);
// Writes the drawing (an empty one removes the file). false: not written, the old file is still there.
bool doodle_save(doodle_t *d);
// Which pages have a drawing: read once from one listing of the folder.
void doodle_index_scan(void);
bool doodle_index_maybe(const char *key);   // false only when the listing proved there is no file
int doodle_index_count(void);               // pages with a drawing, -1 unknown
void doodle_index_note(const char *key, bool present);
int doodle_clear_all(void);                 // removes every page's drawing; returns how many were removed
void doodle_index_free(void);               // the listing's memory (the menu closes); the next look lists again
// Where doodle_store's index blocks come from (NULL: malloc / free). On 3DS, doodle.c allocates its state and
// drawing in linear memory directly while doodle_store keeps thread-safe heap memory for background scans.
void doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *));
void *doodle_alloc(size_t size);
void doodle_release_block(void *p);
// Memory: a drawing is shown and edited only with this much to spare (largest heap block, free linear memory).
bool doodle_memory_ok(uint32_t heap_largest, uint32_t linear_free);
#define DOODLE_LINEAR_WANT ((1024u + 96u) * 1024u)   // linear memory a drawing needs free (doodle_model.c: the keep, then the layer)

// ---------------------------------------------------------------- the app (3DS)
#ifdef __3DS__
#include <3ds.h>
// A page that can be drawn on gives its keys and its name (NULL: nothing to draw on in this state) in its input step,
// before it reads touches: its drawing is read then, between frames. A tap on the pencil opens drawing on the page
// (which keeps drawing itself: top and bottom get ud; frame, if given, runs right before (true) and after (false)
// each presented frame, for state the page sets round its own present) and is taken; every other key passes.
typedef struct { void (*top)(void *), (*bottom)(void *); void (*frame)(void *, bool); void *ud; } doodle_page_draw;
u32 doodle_page_input(u32 keys, const char *key, const doodle_page_draw *page);
// Its draw then says so right before the shared paper: that one draw shows the page's drawing and the pencil.
// Questions, warnings and the keyboard never say it, so they never get either.
void doodle_page_next(void);
void doodle_release(void);   // a page's loop ends: its drawing's memory goes, index_hash stays across shelf visits
void doodle_release_menu(void);   // the menu closes before a game starts: releases both drawing memory and index_hash
// The shared paper (ui_card.c, the list look): this draw's page's drawing and the pencil, if it named a ready page.
// ink_z is the layer's depth: UI_CARD_Z_DOODLE on the card sheets, UI_CARD_Z_DOODLE_R15 on the Round 15 screens.
void doodle_layer(float ink_z);
// 1 while the shown page's pencil draws (the Round 15 screens keep their headers and pills clear of it).
int doodle_pencil_shown(void);
// Settings > Customize: "Clear all drawings" (asks first)
void doodle_clear_all_ask(bool show_game);
const char *doodle_clear_all_label(void);
const char *doodle_clear_all_desc_key(void);
// The pages' names: a Settings page (its settings_page index; game: a game's own Settings) and the shelf
// (systems: the systems' level; room: the Room's game card, else the list looks' shelf list). NULL: no page.
const char *doodle_settings_name(char *out, size_t size, const char *game, int page, const char *system);
const char *doodle_shelf_name(char *out, size_t size, bool room, bool systems, const char *game, const char *system);
#else   /* host builds of the menus: no drawings; the pages behave exactly as without them */
typedef struct { void (*top)(void *), (*bottom)(void *); void (*frame)(void *, bool); void *ud; } doodle_page_draw;
static inline uint32_t doodle_page_input(uint32_t keys, const char *key, const doodle_page_draw *page)
{ (void)key; (void)page; return keys; }
static inline void doodle_page_next(void) {}
static inline void doodle_layer(float ink_z) { (void)ink_z; }
static inline int doodle_pencil_shown(void) { return 0; }
static inline void doodle_release(void) {}
static inline void doodle_release_menu(void) {}
static inline void doodle_clear_all_ask(bool show_game) { (void)show_game; }
static inline const char *doodle_clear_all_label(void) { return "Clear all drawings"; }
static inline const char *doodle_clear_all_desc_key(void) { return "app.clear_drawings"; }
static inline const char *doodle_settings_name(char *out, size_t size, const char *game, int page, const char *system)
{ (void)out; (void)size; (void)game; (void)page; (void)system; return NULL; }
static inline const char *doodle_shelf_name(char *out, size_t size, bool room, bool systems, const char *game, const char *system)
{ (void)out; (void)size; (void)room; (void)systems; (void)game; (void)system; return NULL; }
#endif
