#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_gen.h"
struct bbp_game;
#endif

enum {
 BB_SLOT_IO_PATH_BATTERY = 0,
 BB_SLOT_IO_PATH_CONTINUE = 1,
 BB_SLOT_IO_PATH_FOLDER_SAVES = 2,
 BB_SLOT_IO_SFX_MOVE = 0,
 BB_SLOT_IO_SFX_SELECT = 1,
 BB_SLOT_IO_SFX_BACK = 2,
};

typedef struct {
 int (*snprintf)(char *, size_t, const char *, ...);
 bool (*path_exists)(const char *path);
 int (*game_path)(char *out, size_t cap, int kind, const char *system_id, const char *game_key);
 bool (*apt_main_loop)(void);
 bool (*gsp_has_gpu_right)(void);
 void (*input_poll)(void);
 uint32_t (*input_keys_down)(void);
 bool (*touch_read)(float *x, float *y);
 void (*sfx_play)(int sfx_kind);
 void (*ui_begin)(void);
 void (*ui_page_present)(bool show_game, void (*top)(void *), void (*bot)(void *), void *ud);
 void (*ui_menu_top)(void *ud);
 bool (*confirm_destructive)(const char *title, const char *msg, const char *yes_label, bool show_game);
 bool (*prompt_rename)(const char *initial, char *out, size_t cap);
 void (*reserved)(bool);   /* keep the existing resident table offsets */
 int (*slots_manage)(void *req);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 /* bbp_visit_owner: runs job(owner, game, ctx) (game: the folder's slot descriptor) on the game's verified folder under its reservation */
 int (*visit_owner)(int (*shell_op)(const char *path), const char *path,
                    int (*job)(const struct bbg_game_s *owner, const struct bbp_game *game, void *ctx), void *ctx);
 void (*alert)(const char *title, const char *message, bool show_game);   /* the shared OK card (ui_confirm_ok) */
 int (*pick)(const char *title, const char *message, const char *const *answers, int n, int lit);   /* ui_confirm_pick_n */
 int (*pick_x)(const char *title, const char *message, const char *const *answers, int n, int lit);   /* X on a row: -2 - row */
 void (*changed)(void);   /* a slot action changed the card (bb_save_slots_forget: the card's look and Home read again) */
 int (*visit_owner_mode)(int (*shell_op)(const char *path), const char *path,
                         int (*job)(const struct bbg_game_s *owner, const struct bbp_game *game, void *ctx),
                         void *ctx, unsigned mode);
#endif
} bb_slot_ui_io;

void bb_slot_ui_bind(void);
