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
#include <strings.h>
#include <stdlib.h>
static const char bios[] BB_MENU_CONST = "bios";
static const char label[] BB_MENU_CONST = "BIOS";
static const char system_id[] BB_MENU_CONST = "gba";
static const bb_setting_desc schema[] BB_MENU_CONST = {
	{.key = bios, .label = label, .kind = BB_SET_CHOICE, .category = BB_CAT_ADVANCED, .models = BB_MODEL_ALL},
};
static bb_profile *profile BB_LATE_BSS;   /* held while a settings page is open; same value on both models */
static int launch_choice BB_LATE_BSS;

/* The explicit choice's entry in the catalogue. The remembered list comes first, its file checked by date and size (no
 * read); when the list lacks the file (no list, an older list, a renamed or replaced file) the folders are listed once,
 * so a file that is on the card is found. */
static BB_MENU_CODE const bb_bios_entry *find_choice(int choice)
{
	bb_bios_settings_begin();
	const bb_bios_entry *chosen = bb_bios_resolve(BB_BIOS_GBA, choice, 0);
	if (chosen && chosen->crc == (uint32_t)choice) {
		bb_bios_validate_gba(chosen->file);
		chosen = bb_bios_resolve(BB_BIOS_GBA, choice, 0);
	}
	if (!chosen || chosen->crc != (uint32_t)choice) {
		bb_bios_refresh();
		chosen = bb_bios_resolve(BB_BIOS_GBA, choice, 0);
	}
	return chosen && chosen->crc == (uint32_t)choice ? chosen : NULL;
}

BB_MENU_CODE void gba_bios_choice_open(const char *identity)
{
	free(profile);
	profile = malloc(sizeof(*profile));
	if (!profile) return;
	bb_profile_open_identity(profile, system_id, bios, identity && *identity ? identity : NULL, schema, 1, BB_OLD);
	bb_bios_settings_begin();
	if ((uint32_t)profile->value[0] > BB_BIOS_BUILTIN) {
		if (!find_choice(profile->value[0])) bb_bios_validate_gba(BBP_GBA_BIOS_NAME);
	}
}

BB_MENU_CODE void gba_bios_choice_close(void)
{
	free(profile);
	profile = NULL;
}

BB_MENU_CODE const char *gba_bios_choice_label(void) { return profile ? bb_bios_row_label(BB_BIOS_GBA, profile->value[0]) : ""; }

BB_MENU_CODE bool gba_bios_choice_change(int direction)
{
	return profile && bb_profile_set(profile, 0, bb_bios_step(BB_BIOS_GBA, profile->value[0], direction));
}

static BB_MENU_CODE void apply_bios(int value)
{
	if (profile) bb_profile_set(profile, 0, value);
}

static BB_MENU_CODE void bios_choices(bb_setting_list *list)
{
	if (!profile) return;
	bb_bios_choices(BB_BIOS_GBA, profile->value[0], list);
	list->apply = apply_bios;
}

/* The Settings row (the model fills the rest). */
BB_MENU_CODE void gba_bios_choice_row(bool game, bb_settings_row *out)
{
	static const char section[] BB_MENU_CONST = "Compatibility";
	static const char desc[] BB_MENU_CONST = "gba.bios";
	out->choices = bios_choices;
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

BB_MENU_CODE void gba_bios_scope(bb_profile *saved,bool system)
{
 if(profile)bb_profile_scope(profile,saved,system);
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

/* A start opens no BIOS file to find the choice. The entry is valid until the next scan. */
BB_MENU_CODE const char *gba_bios_choice_file_at_launch(void)
{
	if ((uint32_t)launch_choice <= BB_BIOS_BUILTIN) return NULL;
	const bb_bios_entry *chosen = find_choice(launch_choice);
	return chosen && strcasecmp(chosen->file, BBP_GBA_BIOS_NAME) ? chosen->file : NULL;
}

BB_MENU_CODE uint32_t gba_bios_choice_at_launch(void) { return (uint32_t)launch_choice; }


#ifdef __3DS__
#include "bb_pause.h"
BB_MENU_CODE void gba_bios_prepare_session(const char *identity)
{
	gba_bios_choice_begin(identity);
	gba_state_bios_request((uint32_t)launch_choice);
	gba_state_bios_request_file(gba_bios_choice_file_at_launch());
	bb_pause_continue_note_set(launch_choice == BB_BIOS_AUTOMATIC ? NULL : bb_bios_continue_hint);
}
#endif
