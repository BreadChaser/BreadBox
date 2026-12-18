#ifndef BB_POSTCARD_LAUNCH_H
#define BB_POSTCARD_LAUNCH_H

#include "bb_save.h"
#include "numbered_state_token.h"

typedef struct bb_postcard_launch {
 char path[512];
 char folder[512];
 char state[512];
 unsigned number;
 uint32_t generation;
 int card;
 bool ps1, loose_upgrade;
 union {
  bb_slot_token shared;
  states_token_t ps1;
 } token;
} bb_postcard_launch;

void bb_card_postcards_scope(const bb_postcard_launch *);
const bb_postcard_launch *bb_card_postcards_initial(bool ps1);
bool bb_card_postcards_match(const bb_postcard_launch *, const char *state);

bool bb_card_postcards_start(const char *base,bool *restored);
bool bb_card_postcards_reading(void);


#endif
