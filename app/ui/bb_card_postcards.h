#ifndef BB_CARD_POSTCARDS_H
#define BB_CARD_POSTCARDS_H

#include "bb_postcard_launch.h"
#include "library_model.h"

const char *bb_card_postcards_value(const bb_library_game *,unsigned slot);
int bb_card_postcards_step(const bb_library_game *,unsigned slot,bool *open);
const bb_postcard_launch *bb_card_postcards_request(const char *path);
void bb_card_postcards_handoff(const char *path);
void bb_card_postcards_clear(void);
void bb_card_postcards_leave(void);
bool bb_card_postcards_ready(void);
void bb_card_postcards_drain(const char *title,void (*top)(void *));

#endif
