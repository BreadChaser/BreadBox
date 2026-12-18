#pragma once
#include <stdbool.h>
void home_title(const char *title,const char *line,float ease);
void home_top_common(void);
void home_slow_banner(void);
const char *home_empty_help(bool at_library);
void home_storage_frame(bool setup);
float home_boot_progress(void);
bool home_setup_frame(bool *setup_seen, bool *first_frame,
                      void (*present)(void (*bottom)(void *)));
bool home_refresh_game_list(void);
void home_welcome_collection_poll(void);
