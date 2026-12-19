/* The welcome tour's card (welcome_card.c). */
#pragma once
#include "shelf.h"
#include "ui.h"
float welcome_card_measure(const char *s, void *ud);   /* a line's width as the card draws it */
float welcome_card_width(void);                        /* room for a line */
#ifdef __3DS__
void welcome_card_draw(const shelf_card *c, const ui_button_t *bar, int n);   /* rows in the bar card, buttons in the left rail */
#endif
u32 welcome_card_keys(const ui_button_t *bar, int n, u32 keys);   /* the keys, a tap on a button as its key */
void welcome_card_systems(shelf_card *c);                         /* page 0: title and supported systems list */
