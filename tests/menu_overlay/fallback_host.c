/* Host test for app/ui/breadbox_credits.c resident dispatch and quarantine fallback.
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "credits_overlay.h"
#include "page_turn.h"

static bb_overlay_status g_overlay_rc = BB_OVERLAY_OK;
static bool g_apt_ok = true;
static unsigned g_overlay_calls = 0;
static unsigned g_overlay_mode = 99u;
static unsigned g_confirm_calls = 0;
static char g_last_head[64];
static char g_last_body[256];

bool aptMainLoop(void) { return g_apt_ok; }
const char *bb_app_version(void) { return "0.9.6-fb"; }

bool ui_confirm_page(const char *title, const char *body,
                     const char *a_label, const char *b_label, bool destructive)
{
 assert(title && body && a_label && b_label && !destructive);
 g_confirm_calls++;
 snprintf(g_last_head, sizeof(g_last_head), "%s", title);
 snprintf(g_last_body, sizeof(g_last_body), "%s", body);
 return true;
}

bb_overlay_status bb_menu_overlay_call(const char *name, uint32_t tag,
                                       const bb_overlay_imports *imports,
                                       void *arg, unsigned *result)
{
 (void)result;
 assert(strcmp(name, "credits") == 0);
 assert(tag == BB_OVERLAY_TAG_CREDITS);
 assert(imports && imports->abi == BB_CREDITS_OVERLAY_ABI &&
        imports->size == sizeof(bb_credits_imports) && imports->table);
 assert(arg != NULL);
 g_overlay_calls++;
 g_overlay_mode = ((const bb_credits_args *)arg)->mode;
 return g_overlay_rc;
}

#include "breadbox_credits.c"

int main(void)
{
 /* 1. Overlay succeeds: fallback is not invoked */
 g_overlay_rc = BB_OVERLAY_OK;
 g_apt_ok = true;
 g_overlay_calls = g_confirm_calls = 0;
 page_turn_host = (page_turn_host_t){0};
 bb_credits_run();
 assert(g_overlay_calls == 1u && g_overlay_mode == BB_CREDITS_MODE_CREDITS);
 assert(g_confirm_calls == 0u && page_turn_host.opened == 0 && page_turn_host.closed == 0);

 /* 2. Overlay quarantined: resident fallback runs for Credits */
 g_overlay_rc = BB_OVERLAY_QUARANTINED;
 g_overlay_calls = g_confirm_calls = 0;
 page_turn_host = (page_turn_host_t){0};
 bb_credits_run();
 assert(g_overlay_calls == 1u && g_confirm_calls == 1u);
 assert(strcmp(g_last_head, "About / Credits") == 0);
 assert(strstr(g_last_body, "BreadBox 0.9.6-fb") != NULL);
 assert(page_turn_host.opened == 1 && page_turn_host.closed == 1);

 /* 3. Overlay unavailable: resident fallback runs for Install Help */
 g_overlay_rc = BB_OVERLAY_UNAVAILABLE;
 g_overlay_calls = g_confirm_calls = 0;
 page_turn_host = (page_turn_host_t){0};
 bb_install_help_run();
 assert(g_overlay_calls == 1u && g_overlay_mode == BB_CREDITS_MODE_INSTALL);
 assert(g_confirm_calls == 1u);
 assert(strcmp(g_last_head, "How to install") == 0);
 assert(strstr(g_last_body, "Remote Install") != NULL);
 assert(page_turn_host.opened == 1 && page_turn_host.closed == 1);

 /* 4. HOME > Close before fallback skips fallback completely */
 g_apt_ok = false;
 g_overlay_calls = g_confirm_calls = 0;
 page_turn_host = (page_turn_host_t){0};
 bb_install_help_run();
 assert(g_overlay_calls == 1u && g_confirm_calls == 0u &&
        page_turn_host.opened == 0 && page_turn_host.closed == 0);

 printf("menu-overlay resident fallback tests PASS\n");
 return 0;
}
