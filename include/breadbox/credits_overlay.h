/* Credits and Install Help menu overlay ABI contract. GPL-2.0-or-later. */
#ifndef BB_CREDITS_OVERLAY_H
#define BB_CREDITS_OVERLAY_H
#include <stdbool.h>
#include <stdint.h>
#include "menu_overlay.h"

enum {
 BB_CREDITS_OVERLAY_ABI = 1u,
 BB_CREDITS_MODE_CREDITS = 0u,
 BB_CREDITS_MODE_INSTALL = 1u,
};

typedef struct {
 void (*page_navigate)(unsigned route);
 bool (*confirm_page)(const char *title, const char *body,
                      const char *a_label, const char *b_label, bool destructive);
 bool (*apt_main_loop)(void);
 const char *(*app_version)(void);
 int (*format)(char *dst, size_t cap, const char *fmt, ...);
} bb_credits_imports;
_Static_assert(sizeof(bb_credits_imports) == 5 * sizeof(void *), "credits import table");

typedef struct {
 unsigned mode;
} bb_credits_args;
#endif
