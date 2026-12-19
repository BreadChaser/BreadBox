/* Credits and Install Help menu overlay (read-only, no save I/O). GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include "credits_overlay.h"
#include "page_turn.h"

/* Every page fits the dialog whole (7 lines; tests/ui_fit/strings.py), broken at sentence ends:
 * one page counter in the title and no half-sentence second pages. Full notices: CREDITS and
 * tools/art/CREDITS.md in the source. */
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

static const char credits_game_boy[] =
 "Game Boy and Game Boy Color: Gambatte by Sindre Aamås and libretro contributors (GPLv2). Sound resampler: blipper by Hans-Kristian Arntzen (MIT).";
static const char credits_spine_font[] =
 "PlayStation spine lettering: Libre Franklin by The Libre Franklin Project Authors. Text fonts: Kalam, JetBrains Mono, Pixelify Sans and Nunito by their authors. All SIL OFL 1.1.";

static const char *const install_pages[] = {
 "To share BreadBox with a friend, open FBI on their 3DS, then Remote Install > Scan QR Code, and scan a code from Share.",
 "Official release needs the internet. From this 3DS needs BreadBox.cia on this 3DS's SD card (in the cias folder, for example) and both 3DS on the same Wi-Fi.",
};

static unsigned pages_run(const bb_credits_imports *imp, const char *title,
                          const char *const *pages, unsigned n)
{
 char head[48];
 imp->page_navigate(PAGE_HELP_OPEN);
 for(unsigned page = 0; page < n;) {
  if(n > 1)
   imp->format(head, sizeof(head), "%s %u/%u", title, page + 1u, n);
  else
   imp->format(head, sizeof(head), "%s", title);
  bool next = imp->confirm_page(head, pages[page], page + 1u == n ? "A  Done" : "A  Next",
                                page ? "B  Back" : "B  Close", false);
  if(!imp->apt_main_loop())
   return 0u;   /* HOME > Close: nothing more to draw */
  if(next && page + 1u < n) {
   page++;
   imp->page_navigate(PAGE_HELP_NEXT);
  } else if(!next && page) {
   page--;
   imp->page_navigate(PAGE_HELP_PREV);
  } else {
   imp->page_navigate(PAGE_HELP_BACK);
   return 1u;
  }
 }
 return 1u;
}

unsigned bb_credits_overlay_entry(const bb_overlay_imports *imports, void *arg)
{
 if(!imports || imports->abi != BB_CREDITS_OVERLAY_ABI ||
    imports->size < sizeof(bb_credits_imports) || !imports->table || !arg)
  return 0u;
 const bb_credits_imports *imp = imports->table;
 const bb_credits_args *args = arg;
 if(!imp->page_navigate || !imp->confirm_page || !imp->apt_main_loop ||
    !imp->app_version || !imp->format)
  return 0u;

 if(args->mode == BB_CREDITS_MODE_INSTALL)
  return pages_run(imp, "How to install", install_pages,
                   (unsigned)(sizeof(install_pages) / sizeof(install_pages[0])));

 enum { N = sizeof(credits_pages) / sizeof(credits_pages[0]) };
 const char *pages[N + 2];
 char first[256];
 for(unsigned i = 0, j = 0; i < N; i++) {
  pages[j++] = credits_pages[i];
  if(i == 1)
   pages[j++] = credits_game_boy;
  if(i == 4)
   pages[j++] = credits_spine_font;
 }
 imp->format(first, sizeof(first), credits_pages[0], imp->app_version());
 pages[0] = first;
 return pages_run(imp, "About / Credits", pages, N + 2u);
}
