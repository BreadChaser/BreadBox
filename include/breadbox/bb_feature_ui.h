#ifndef BB_FEATURE_UI_H
#define BB_FEATURE_UI_H
#include "bb_progress_build.h"
#include "bb_controls.h"
#include "bb_cheats.h"
extern bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *,const char *,const char *,bool);
#if BB_PROGRESS_PATHS
void bb_controls_device_open_game(bb_controls *,const struct bbp_game *,bool);
#endif
bool bb_controls_ui(bb_controls *,bool game);
struct bbp_game;
typedef void (*bb_options_cheats)(struct bbp_game *,const char *path);
void bb_options_action(const bb_profile *,const char *system,const char *key,bb_options_cheats,bool reset);
extern bb_cheats *bb_active_cheats;
extern const bb_cheat_ops bb_file_cheats;
void bb_menu_cheats_ui(bb_cheats *);
bool bb_cheats_ui(const bb_cheat_ops *,bool game);
const char *bb_cheats_keyboard(bb_cheats *);
/* The focused cheat's kind and whole description, for the top-screen description box. */
bool bb_cheats_focus_text(const char **kind,const char **text);
#endif
