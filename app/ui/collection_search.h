#pragma once
#include "shelf.h"

#define SEARCH_QUERY 193
#define SEARCH_MIN_GAMES 50
typedef struct {
 int row, at;
 bool prefix;
 char title[SHELF_TITLE];
} search_hit;

typedef struct {
 search_hit *hit;
 int count, focus;
 char query[SEARCH_QUERY], key[sizeof(((shelf_box *)0)->key)];
 bool wall, results, card;
} collection_search;

bool search_collect(collection_search *s, const shelf_view *v, const char *query, bool refresh);
void search_focus(collection_search *s, shelf_view *v, int focus);
void search_reset(void);
bool search_keys(shelf_view *v, u32 *keys, u32 held);
void search_rebuilt(shelf_view *v);
bool search_draw(const shelf_view *v);
bool search_results(void);
bool search_card(void);
int search_wall_index(const shelf_view *v);
void search_wall_focus(shelf_view *v, int index);
void search_mark(bool wall);
u32 search_touch(shelf_view *v, u32 keys);
void search_restore(shelf_view *v);
void search_labels(void);
void search_close(void);
const char *search_label(void);
