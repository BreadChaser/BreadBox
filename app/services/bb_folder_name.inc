/* A game folder's name, "<title part> [<tag>]", for the folder module (bb_progress_owner.c) and the app's first-play
 * publisher (bb_first_folder.c, which names it before the save worker makes it). GPL-2.0-or-later. */
#ifndef BBP_FOLDER_NAME_LINKAGE
#define BBP_FOLDER_NAME_LINKAGE
#endif
enum { GAME_NAME_MAX = 100, GAME_TAG_MAX = 31 };
static bool tag_valid(const char *tag)
{
	size_t length = strlen(tag);
	if (!length || length > GAME_TAG_MAX) return false;
	for (const unsigned char *p = (const unsigned char *)tag; *p; p++)
		if (!((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') ||
		      (*p >= 'a' && *p <= 'z') || *p == '-' || *p == '_'))
			return false;
	return true;
}

static bool title_character(unsigned char c)
{
	return c >= 0x20 && c < 0x7f && !strchr("\\/:*?\"<>|", c);
}

static bool system_folder_valid(const char *name)
{
	if (!*name || name[strlen(name) - 1] == ' ' || name[strlen(name) - 1] == '.') return false;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++)
		if (!title_character(*p)) return false;
	return true;
}

/* The title part of a game folder's name (without its tag and without a "(2)" prefix): also the in-game save's name. */
static size_t title_part(char name[GAME_NAME_MAX + 1], const char *title, const char *tag)
{
	size_t used = 0, limit = GAME_NAME_MAX - strlen(tag) - 3;
	for (const unsigned char *p = (const unsigned char *)(title ? title : ""); *p && used < limit; p++) {
		char c = title_character(*p) ? (char)*p : ' ';
		if (!used && (c == ' ' || c == '.')) continue;
		if (c != ' ' || name[used - 1] != ' ') name[used++] = c;
	}
	while (used && (name[used - 1] == ' ' || name[used - 1] == '.')) used--;
	name[used] = 0;
	return used;
}

BBP_FOLDER_NAME_LINKAGE bool bbp_game_folder_path(char *out, size_t cap, const char *system_folder,
	const char *title, const char *tag)
{
	if (cap) out[0] = 0;
	if (!tag_valid(tag) || !system_folder_valid(system_folder)) return false;

	char name[GAME_NAME_MAX + 1];
	size_t used = title_part(name, title, tag);
	if (used) name[used++] = ' ';
	snprintf(name + used, sizeof name - used, "[%s]", tag);

	int n = snprintf(out, cap, "%s/%s/%s", BB_PROGRESS_ROOT, system_folder, name);
	if (n >= 0 && (size_t)n < cap) return true;
	if (cap) out[0] = 0;
	return false;
}
