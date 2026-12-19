#pragma once
#include <3ds.h>
#include <stdio.h>
#include "bb_slot_ui.h"

typedef struct {
 int displayed;  /* 0 while the active slot is unknown */
 bool chosen;    /* an explicit pill or Use, for this card only */
} shelf_card_selection;

static inline void shelf_card_answer(shelf_card_selection *selection, int active)
{
 if (!selection->chosen) selection->displayed = active;
}

static inline unsigned shelf_card_launch_slot(const shelf_card_selection *selection)
{
 return selection->chosen ? (unsigned)selection->displayed : 0;
}

static inline void shelf_card_slots_result(shelf_card_selection *selection, bb_slot_ui_result choice)
{
 if (choice >= BB_SLOT_UI_CHOSE_1 && choice <= BB_SLOT_UI_CHOSE_3) {
  selection->displayed = choice;
  selection->chosen = true;
 }
}

int shelf_game_card_step(int *row, u32 *kp, u32 *heldp, bool ready_for_a, int rows);   /* rows: how many the card shows */
