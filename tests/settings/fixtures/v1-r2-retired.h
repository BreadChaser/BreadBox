/* What the frozen v1-r2 settings fixture calls that production no longer has. Include it before the fixture.
 * ui_list_input_sections: the list input that skips section headings (app/ui/ui.c before its removal; its last
 * production user was the 2D game library). The fixture's Settings pages still use it, so the test keeps its copy. */
#ifndef V1_R2_RETIRED_H
#define V1_R2_RETIRED_H
static u32 ui_list_input_sections(const flist_t *f,int n,int *sel,u32 keys,bool horizontal,
 bool (*heading)(int,void *),void *ud)
{
 int before=*sel;
 keys=ui_list_input(f,n,sel,keys,horizontal);
 if(heading && n>0 && heading(*sel,ud)) {
  if(keys&KEY_TOUCH) {*sel=before;keys&=~KEY_A;}
  else {
   int dir=*sel<before?-1:1,row=*sel;
   while(row>=0 && row<n && heading(row,ud))row+=dir;
   *sel=row>=0 && row<n?row:before;
  }
 }
 return keys;
}
#endif

/* The retired v1-r2 settings page asks for each option's help and impact line (options.c dropped them when the
 * top-screen description replaced the help pager); the fixture keeps BreadBox's own notes it was written against. */
// What each option does and what it costs, shown on the top screen while
// it's selected. BreadBox's own notes win over the core's text; the impact
// line is ours (measured on 3DS where it says so).
static const char *const notes[][3] = {
	{ "pcsx_rearmed_memcard1", "Reopen the game to apply", "Per game uses " APP_NAME "'s usual memory card file for each game. Per disc keeps a separate card for each disc; Shared uses one card across games. Off removes this card." },
	{ "pcsx_rearmed_memcard2", "Reopen the game to apply", "Choose a separate card per disc, a card shared across games, or Off for an empty second memory-card slot." },
	{ "pcsx_rearmed_psxclock", "Usually leave Auto", "How fast the game's PS1 CPU runs. Auto is the real PS1 speed. Higher can raise the picture rate on New 3DS; on Old 3DS any change usually slows the game." },
	{ "pcsx_rearmed_frameskip_type", "Auto balances speed and smooth pictures", "Auto skips drawing to help game speed, while targeting at least 15 pictures per second when possible. Off draws every picture and can slow busy scenes." },
	{ "pcsx_rearmed_alt_flip", "Usually leave Auto", "Changes when the game's picture is taken for the screen. Try Early or Late only if a game flickers or shows half-drawn pictures." },
	{ "pcsx_rearmed_gpu_slow_llists", "May be slower", "Draws every part of the picture strictly in the game's order. Turn on only if parts of a game are missing or drawn wrongly." },
	{ "pcsx_rearmed_analog_axis_modifier", "Changes stick response", "Choose the shape of the analog stick's movement range. Most games work best with Square." },
	{ "pcsx_rearmed_analog_combo", "Controller shortcut", "Choose the PlayStation button combination that switches between digital and analog controls, or Off to disable the shortcut." },
	{ "pcsx_rearmed_icache_emulation", "More accurate, may be slower", "Emulate the PS1 CPU's instruction cache. Some games need this to run correctly." },
	{ "pcsx_rearmed_exception_emulation", "More accurate, may be slower", "Handle PS1 CPU errors more accurately. Some games need this to run correctly." },
	{ "pcsx_rearmed_cd_turbo", "May break games", "Load data faster than a real PlayStation disc drive. Some games may crash or stop working." },
	{ "pcsx_rearmed_nocompathacks", "Usually keep Off", "Turn off the emulator's automatic game fixes. Some games need those fixes to work, so normally leave this Off." },
	{ "pcsx_rearmed_nolddelay", "May break games", "Simplify the timing of PS1 memory loads. Only useful for games modified to expect an older emulator." },
	{ "pcsx_rearmed_nosmccheck", "May crash games or break saves", "Skip checks for games that change their own running code. May improve speed, but unsafe for games that need those checks." },
	{ "pcsx_rearmed_gteregsunneeded", "Faster, may cause glitches", "Skip some 3D calculation results that games rarely use. Turn off if a game draws incorrectly." },
	{ "pcsx_rearmed_nogteflags", "Faster, may cause glitches", "Simplify checks used when drawing 3D objects. Turn off if parts of a game disappear or draw incorrectly." },
	{ "pcsx_rearmed_nostalls", "Faster, may break games", "Simplify PS1 CPU timing. Some games need the original timing to work correctly." },
	{ "pcsx_rearmed_display_info", "Debug only", "Show extra messages from the emulator for troubleshooting." },
};

static const char *options_info(int i)
{
	const option_t *o = (i >= 0 && i < nvisible) ? &opts[visible[i]] : NULL;
	if (!o)
		return "";
	for (size_t n = 0; n < sizeof(notes) / sizeof(notes[0]); n++)
		if (!strcmp(notes[n][0], o->key) && notes[n][2])
			return notes[n][2];
	return "";   /* the historical fixture has no core text: only BreadBox's own notes */
}

static const char *options_impact(int i)
{
	const option_t *o = (i >= 0 && i < nvisible) ? &opts[visible[i]] : NULL;
	if (!o)
		return NULL;
	for (size_t n = 0; n < sizeof(notes) / sizeof(notes[0]); n++)
		if (!strcmp(notes[n][0], o->key))
			return notes[n][1];
	return NULL;
}

