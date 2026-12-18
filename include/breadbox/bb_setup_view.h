/* Synchronous notebook presentation. The caller owns input and work polling. */
#ifndef BB_SETUP_VIEW_H
#define BB_SETUP_VIEW_H
typedef struct ui_button ui_button_t;

typedef enum { BB_SETUP_VIEW_HELD, BB_SETUP_VIEW_READY, BB_SETUP_VIEW_BACKGROUND } bb_setup_page;
void bb_setup_view_draw(bb_setup_page page, const ui_button_t *back);
void bb_setup_draw_selected_cover(int game);

#endif
