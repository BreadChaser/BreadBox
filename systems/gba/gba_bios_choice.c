/* GPL-2.0-or-later. Which BIOS a Game Boy Advance game starts with: Automatic (gba_bios.bin if it is on the card,
 * else the built-in one), Built-in, or the file. The core only ever reads gba_bios.bin; a state brings its own BIOS
 * choice along (gba_state_bios.c), so this only decides a start from the beginning. */
#include "gba_bios_choice.h"
#include "gba_paths.h"
#include "gba_state_bios.h"
#include "bb_bios.h"
#include "bb_profile.h"
#include "bb_system.h"
#include "cold_code.h"
#include <string.h>
#include <stdlib.h>
static const char bios[] BB_MENU_CONST = "bios";
static const char label[] BB_MENU_CONST = "BIOS";
static const char system_id[] BB_MENU_CONST = "gba";
static const bb_setting_desc schema[] BB_MENU_CONST = {
	{.key = bios, .label = label, .kind = BB_SET_CHOICE, .category = BB_CAT_ADVANCED, .models = BB_MODEL_ALL},
};
static bb_profile *profile BB_LATE_BSS;   /* held while a settings page is open; same value on both models */
static int launch_choice BB_LATE_BSS;

BB_MENU_CODE void gba_bios_choice_open(const char *identity)
{
	free(profile);
	profile = malloc(sizeof(*profile));
	if (!profile) return;
	bb_profile_open_identity(profile, system_id, bios, identity && *identity ? identity : NULL, schema, 1, BB_OLD);
	bb_bios_settings_begin();
	if ((uint32_t)profile->value[0] > BB_BIOS_BUILTIN) bb_bios_validate_gba(BBP_GBA_BIOS_NAME);
}

BB_MENU_CODE void gba_bios_choice_close(void)
{
	free(profile);
	profile = NULL;
}

BB_MENU_CODE const char *gba_bios_choice_label(void) { return profile ? bb_bios_label(BB_BIOS_GBA, profile->value[0]) : ""; }

BB_MENU_CODE bool gba_bios_choice_change(int direction)
{
	return profile && bb_profile_set(profile, 0, bb_bios_step(BB_BIOS_GBA, profile->value[0], direction));
}

/* The Settings row (the model fills the rest). */
BB_MENU_CODE void gba_bios_choice_row(bool game, bb_settings_row *out)
{
	static const char section[] BB_MENU_CONST = "Compatibility";
	static const char desc[] BB_MENU_CONST = "gba.bios";
	out->section = section;
	out->label = label;
	out->value = gba_bios_choice_label();
	out->desc_key = desc;
	out->tag_note = out->value;
	out->describe_long_value = true;
	const bool changed = gba_bios_choice_changed();
	out->source = game && changed ? BB_SOURCE_CHANGED : BB_SOURCE_SYSTEM;
	out->system_changed = !game && changed;
}

BB_MENU_CODE bool gba_bios_choice_clear(void) { return profile && bb_profile_clear(profile, 0); }

BB_MENU_CODE bool gba_bios_choice_changed(void)
{
	return profile && (profile->game_path[0] ? profile->overrides & 1u : profile->system_values & 1u);
}

BB_MENU_CODE void gba_bios_choice_begin(const char *identity)
{
	bb_profile p;
	bb_profile_open_identity(&p, system_id, bios, identity && *identity ? identity : NULL, schema, 1, BB_OLD);
	launch_choice = p.value[0];
}

BB_MENU_CODE uint32_t gba_bios_choice_at_launch(void) { return (uint32_t)launch_choice; }


#ifdef __3DS__
#include "bb_pause.h"
BB_MENU_CODE void gba_bios_prepare_session(const char *identity)
{
	gba_bios_choice_begin(identity);
	gba_state_bios_request((uint32_t)launch_choice);
	bb_pause_continue_note_set(launch_choice == BB_BIOS_AUTOMATIC ? NULL : bb_bios_continue_hint);
}
#endif
