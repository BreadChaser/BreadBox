#ifndef BB_MENU_OVERLAY_TEST_UI_STUB_H
#define BB_MENU_OVERLAY_TEST_UI_STUB_H
#include <stdbool.h>
bool aptMainLoop(void);
bool ui_confirm_page(const char *title, const char *body,
                     const char *a_label, const char *b_label, bool destructive);
#endif
