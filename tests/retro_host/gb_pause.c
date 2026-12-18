/* Exercise the GB adapter’s menu callbacks with host fixtures. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../systems/gb/sys_gb.c"

static bool can_recover;
static unsigned repairs;
static const char *notice;

int bb_retro_ctr_rewind_state(void) { return BB_RETRO_REWIND_ON; }
int bb_speed_back(void) { return BB_SPEED_RESTART; }
bool bb_retro_ctr_finish_failed_rewind(void) { repairs++; return can_recover; }
void bb_pause_notice(const char *message) { notice = message; }
const char *bb_pause_hotkey(int index) { (void)index; return ""; }
void bb_speed_ff_next(void) { assert(0); }

static void check_spine_eligibility(void)
{
 unsigned char header[BB_GB_HEADER_SIZE] = {0};
 static const struct { const char *path; unsigned char flag; bool eligible; } cases[] = {
  {"mono.gb", 0, true}, {"MONO.GB", 0, true}, {"enhanced.gb", 0x80, false},
  {"color-only.gb", 0xc0, false}, {"mono.gbc", 0, false}, {"color.gbc", 0x80, false},
 };
 for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
  header[0x143] = cases[i].flag;
  FILE *file = fopen(cases[i].path, "wb");
  assert(file && fwrite(header, sizeof(header), 1, file) == 1 && !fclose(file));
  assert(spine_art.eligible(cases[i].path) == cases[i].eligible);
 }
}

int main(void)
{
 for(unsigned i = 0; i < SETTING_COUNT; i++)
  assert(strcmp(settings[i].key, "audio") && strcmp(settings[i].label, "Audio"));
 assert(!strcmp(settings[SETTING_PALETTE].key, "palette"));
 assert(!strcmp(settings[SETTING_REWIND].key, "rewind"));
 check_spine_eligibility();
 const bb_pause_row *rewind = NULL;
 for(size_t i = 0; i < sizeof(pause_rows) / sizeof(pause_rows[0]); i++)
  if(!strcmp(pause_rows[i].label, "Rewind"))
   rewind = &pause_rows[i];

 assert(rewind && rewind->activate(1));
 assert(repairs == 1 && notice && strstr(notice, "Restart the game to continue"));

 can_recover = true;
 assert(rewind->activate(1));
 assert(repairs == 2 && notice && strstr(notice, "game was restarted"));
}
