#include "app_policy.h"
/* About / Credits and the install help: pages of text in the shared dialog (ui_confirm_choice,
 * the same card and button bar as every question), opened from Settings and from Share. A: next
 * page, B: previous page (the first page: close). HOME > Close ends the dialog; the callers then
 * stop (no more drawing once aptMainLoop() is false). */
#include <stdio.h>
#include "ui.h"
#include "page_turn.h"
#include "breadbox_credits.h"
#include "app_version.h"
#include "cold_code.h"

#define COLD __attribute__((noinline,section(".psx3d_cold.text")))   /* menus only: the per-frame code keeps its place */

/* Every page fits the dialog whole (7 lines; tests/ui_fit/strings.py), broken at sentence ends: one page
 * counter in the title and no half-sentence second pages (deep UI test F12 / Old P1). Full notices: CREDITS
 * and tools/art/CREDITS.md in the source. */
static const char *const credits_pages[] = {
 "BreadBox %s by BreadChaser. Free software, GPL-2.0-or-later. No Sony or Nintendo system files and no games are included.",
 "PlayStation: PCSX-ReARMed by notaz, Exophase, the PCSX team and libretro contributors. Game Boy Advance: gpSP by Exophase and libretro contributors.",
 "System files: the Game Boy Advance uses the open replacement by Normmatt and the VBA / VBA-M team (GPLv2), the PlayStation the one built into PCSX-ReARMed.",
 "Libraries: libctru, citro2d and citro3d by devkitPro; libchdr, LZMA, libcurl, libpng, mbedTLS and zlib, each under its own license. DSP firmware dump by zoogie (DSP1).",
 "Fonts: Michroma by Vernon Adams and Archivo Black by the Archivo Black Project Authors / Omnibus-Type, both SIL OFL 1.1.",
 "Menu icons by Dreamstale from Flaticon (Flaticon license, not GPL). BreadClip logo and artwork by BreadChaser, GPL-2.0-or-later.",
 "Hand model: 'Hand (low poly)' by scribbletoad (Sketchfab), CC BY 4.0, creativecommons.org /licenses/by/4.0. No endorsement implied.",
 "Modified by BreadChaser: scaled, rigged and remapped, with a cuff, sleeve and mittens added. Palm artwork by Algot Runeman and public domain silhouettes, CC0.",
 "Cheat lists and cover names: libretro contributors, CC BY-SA 4.0 (not GPL), filtered and repacked. The room's models, textures and lighting were made for BreadBox in Blender, GPL-2.0-or-later.",
 "Menu sounds: paper recordings by Joseph Sardin (BigSoundBank), Kenney and OwlishMedia, CC0 1.0. The launch sound and music are made by the project.",
 "The PlayStation logo is downloaded when needed (a Sony trademark). Not affiliated with Sony, Nintendo or libretro.",
};

/* The Game Boy page, after the emulators page. In the layout's gaps: the pages above fill the fixed read-only window
 * to its last byte, so their text stays exactly as it is. (CREDITS has the full notices.) */
BB_MENU_CONST static const char credits_game_boy[] =
 "Game Boy and Game Boy Color: Gambatte by Sindre Aamås and libretro contributors (GPLv2). Sound resampler: blipper by Hans-Kristian Arntzen (MIT).";
/* The spine capitals' font, after the fonts page; in the gaps for the same reason. */
BB_MENU_CONST static const char credits_spine_font[] =
 "PlayStation spine lettering: Libre Franklin by The Libre Franklin Project Authors, SIL OFL 1.1.";

static const char *const install_pages[] = {
 "To share BreadBox with a friend, open FBI on their 3DS, then Remote Install > Scan QR Code, and scan a code from Share.",
 "Official release needs the internet. From this 3DS needs BreadBox.cia on this 3DS's SD card (in the cias folder, for example) and both 3DS on the same Wi-Fi.",
};

static void pages_run(const char *title, const char *const *pages, unsigned n)
{
 char head[48];
 ui_page_navigate(PAGE_HELP_OPEN);
 for(unsigned page=0;page<n;) {
  if(n>1)snprintf(head,sizeof(head),"%s %u/%u",title,page+1,n);
  else snprintf(head,sizeof(head),"%s",title);
  bool next=ui_confirm_page(head,pages[page],page+1==n?"A  Done":"A  Next",page?"B  Back":"B  Close",false);
  if(!aptMainLoop())return;   /* HOME > Close: nothing more to draw */
  if (next && page + 1 < n) { page++; ui_page_navigate(PAGE_HELP_NEXT); }
  else if (!next && page) { page--; ui_page_navigate(PAGE_HELP_PREV); }
  else { ui_page_navigate(PAGE_HELP_BACK); return; }
 }
}

BB_MENU_CODE void bb_credits_run(void)   /* in the gaps: it grew by the Game Boy page */
{
 /* The first page names the installed version (bb_app_version: 0.9.5, or 0.9.4.18 for a test build). */
 enum { N = sizeof(credits_pages) / sizeof(credits_pages[0]) };
 const char *pages[N + 2];
 char first[256];
 for (unsigned i = 0, j = 0; i < N; i++) {
  pages[j++] = credits_pages[i];
  if (i == 1) pages[j++] = credits_game_boy;   /* after the PlayStation and GBA emulators */
  if (i == 4) pages[j++] = credits_spine_font;   /* after the fonts */
 }
 snprintf(first, sizeof(first), credits_pages[0], bb_app_version());
 pages[0] = first;
 pages_run("About / Credits", pages, N + 2);
}
COLD void bb_install_help_run(void) {pages_run("How to install",install_pages,sizeof(install_pages)/sizeof(install_pages[0]));}
