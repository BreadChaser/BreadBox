#include "app_policy.h"
/* Resident entry and fallback for About / Credits and How to install.
 * Full multi-page presentation lives in romfs:/overlays/credits.bbo; when
 * overlays are unavailable or quarantined, a one-page resident notice runs.
 * After HOME > Close (aptMainLoop() false) every caller stops drawing. */
#include <stdio.h>
#include "ui.h"
#include "page_turn.h"
#include "breadbox_credits.h"
#include "app_version.h"
#include "cold_code.h"
#include "credits_overlay.h"

#define COLD __attribute__((noinline,section(".psx3d_cold.text")))

static COLD void credits_navigate(unsigned route)
{
 ui_page_navigate((page_route)route);
}

static COLD bool credits_apt_loop(void)
{
 return aptMainLoop();
}

static COLD void run_mode(unsigned mode, const char *head, const char *fallback)
{
 static const bb_credits_imports table = {
  .page_navigate = credits_navigate,
  .confirm_page = ui_confirm_page,
  .apt_main_loop = credits_apt_loop,
  .app_version = bb_app_version,
  .format = snprintf,
 };
 const bb_overlay_imports imports = {
  .abi = BB_CREDITS_OVERLAY_ABI,
  .size = sizeof(table),
  .table = &table,
 };
 bb_credits_args args = {.mode = mode};
 if(bb_menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &imports, &args, NULL) == BB_OVERLAY_OK)
  return;
 if(!aptMainLoop())
  return;
 ui_page_navigate(PAGE_HELP_OPEN);
 (void)ui_confirm_page(head, fallback, "A  Done", "B  Close", false);
 if(!aptMainLoop())
  return;
 ui_page_navigate(PAGE_HELP_BACK);
}

COLD void bb_credits_run(void)
{
 char body[160];
 snprintf(body, sizeof(body),
          "BreadBox %s by BreadChaser. Free software, GPL-2.0-or-later. See CREDITS in the source for full notices.",
          bb_app_version());
 run_mode(BB_CREDITS_MODE_CREDITS, "About / Credits", body);
}

COLD void bb_install_help_run(void)
{
 run_mode(BB_CREDITS_MODE_INSTALL, "How to install",
          "Open FBI on the other 3DS, choose Remote Install > Scan QR Code, and scan a code from Share.");
}
