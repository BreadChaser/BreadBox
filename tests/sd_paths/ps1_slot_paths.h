/* PlayStation Save Slot cases for ps1_move.c. */
/* The all-games values and defaults.ini a card mode falls back on (app_config.h, presets.h in the app). */
static const char *all_games_card[2];
const char *config_core_override(const char *key)
{
	return !strcmp(key, "pcsx_rearmed_memcard1") ? all_games_card[0] :
		!strcmp(key, "pcsx_rearmed_memcard2") ? all_games_card[1] : NULL;
}
const char *defaults_core(const char *core_key, bool *forced)
{
	*forced = false;
	return !strcmp(core_key, "pcsx_rearmed_memcard1") ? "libretro" : !strcmp(core_key, "pcsx_rearmed_memcard2") ? "shared" : NULL;
}

static void put32le(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16), p[3] = (unsigned char)(v >> 24);
}

/* A Slots.ini as the slot store writes it (bb_slot_wire.h): the records' generations and the Active slot. */
static void write_slots_ini(const char *folder, unsigned active, const uint32_t gen[3], uint32_t last)
{
	unsigned char w[WIRE_BYTES];
	char path[600];
	memset(w, 0, sizeof w);
	memcpy(w, "BBSLOTS3", 8);
	put32le(w + 8, 1);
	put32le(w + 12, last);
	for (unsigned i = 0; i < 3; i++)
		put32le(w + HEADER_BYTES + i * RECORD_BYTES, gen[i]);
	put32le(w + WIRE_ACTIVE, active);
	uint32_t crc;
	uint64_t fnv;
	bbg_hash_mem(w, WIRE_BYTES - 4, &crc, &fnv);
	put32le(w + WIRE_BYTES - 4, crc);
	snprintf(path, sizeof path, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
	write_bytes(path, w, sizeof w);
}

static bool ends_with(const char *s, const char *tail)
{
	size_t n = strlen(s), t = strlen(tail);
	return n >= t && !strcmp(s + n - t, tail);
}

static void check_text(const char *path, const char *want)
{
	assert_file_matches(path, want, strlen(want));
}

static void test_save_slot_paths(void)
{
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		init_fresh_card_dir("slot-paths");
		assert(bbg_boot(BB_PROGRESS_ROOT));
		const char *disc = "sdmc:/roms/Slotty.bin";
		write_bytes(disc, "SLOTTY-DISC-IMAGE", 17);
		write_valid_card(BBP_SAVES_DIR "/Slotty.srm", 40);
		write_bytes(BBP_STATES_DIR "/Slotty.sta", "CONT-095", 8);
		write_valid_card(BBP_SAVES_DIR "/pcsx-card2.mcd", 41);      /* shared: no game's */
		write_valid_card(BBP_SAVES_DIR "/SLUS-00777_1.mcd", 42);    /* Game Code: no game's */
		unsigned char *shared = copy_of(BBP_SAVES_DIR "/pcsx-card2.mcd", 131072);
		unsigned char *code = copy_of(BBP_SAVES_DIR "/SLUS-00777_1.mcd", 131072);
		unsigned char *moved_card = copy_of(BBP_SAVES_DIR "/Slotty.srm", 131072);
		assert(ps1_move_path(disc) == 0);
		char folder[512], p[640], want[64];
		assert(ps1_route_for_save(disc, "Slotty", folder, sizeof folder) == BBP_ROUTE_NEW);
		snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr", folder);
		assert_file_matches(p, moved_card, 131072);                   /* the move's target is Slot 1 */
		snprintf(p, sizeof p, "%s/Slot 1/Continue.state", folder);
		check_text(p, "CONT-095");

		/* Three sessions, each on the slot the pre-launch verified: every file the session names is its slot's */
		static const uint32_t gen[3] = {1, 5, 9};
		for (unsigned n = 1; n <= 3; n++) {
			bbp_launch_begin(0);
			assert(bbp_launch_verified(folder, BBG_OK, n, gen[n - 1]) == 0);
			assert(ps1_launch_progress_for_save(disc, "Slotty") == BBP_ROUTE_NEW);
			bbp_launch_end();
			char slot[48];
			snprintf(slot, sizeof slot, "/Slot %u/", n);
			assert(ps1_route_progress(p, sizeof p, BBP_SAVES_DIR, "Slotty", ".srm") > 0 && strstr(p, slot) &&
			       ends_with(p, "/Memory card 1.mcr"));
			snprintf(want, sizeof want, "CARD-%u", n);
			write_bytes(p, want, strlen(want));
			assert(ps1_route_progress(p, sizeof p, BBP_STATES_DIR, "Slotty", BBP_LOOSE_AUTO_EXT) > 0 && strstr(p, slot) &&
			       ends_with(p, "/Continue.state"));
			snprintf(want, sizeof want, "CONT-%u", n);
			write_bytes(p, want, strlen(want));
			assert(ps1_route_progress(p, sizeof p, BBP_STATES_DIR, "Slotty", ".st12") > 0 && strstr(p, slot) &&
			       ends_with(p, "/Quick.state"));
			char ext[16];
			assert(!strcmp(ps1_progress_slot_ring_ext(p, ext), ".st12"));
			write_bytes(p, "QUICK", 5);
			assert(ps1_route_progress(p, sizeof p, BBP_STATES_DIR, "Slotty", ".st0") > 0 && strstr(p, slot) &&
			       ends_with(p, "/Postcard 1.state"));
			snprintf(want, sizeof want, "PC-%u", n);
			write_bytes(p, want, strlen(want));
			assert(ps1_progress_cheat_path(p, sizeof p, "Slotty", ".codes") && strstr(p, slot) && ends_with(p, "/Cheats on.ini"));
			snprintf(want, sizeof want, "SW-%u", n);
			write_bytes(p, want, strlen(want));
			assert(ps1_progress_cheat_path(p, sizeof p, "Slotty", ".cht") && !strstr(p, "/Slot ") && ends_with(p, "/Cheats.cht"));
			char group[64];
			snprintf(group, sizeof group, "-%u", gen[n - 1]);
			assert(ps1_route_backup_group(p, sizeof p, "Slotty") > 0 && ends_with(p, group) && strstr(p, "/ps1-"));
			assert(ps1_progress_ring_group(ps1_progress_active_dir()) == ps1_progress_active_backup_group());
			/* no private copy given: Slot 1 of a game that never had another playthrough shares the 0.9.5 file; a slot
			 * past the first never opens it */
			assert(ps1_progress_card_route(p, sizeof p, BBP_SAVES_DIR "/pcsx-card2.mcd") == (n == 1 ? 0 : -1));
			assert(!ps1_progress_card_path(p, sizeof p, BBP_SAVES_DIR "/pcsx-card2.mcd"));
			ps1_progress_clear();
			bbp_session_end();
		}
		for (unsigned n = 1; n <= 3; n++) {   /* every slot holds its own bytes, none overwrote another */
			snprintf(p, sizeof p, "%s/Slot %u/Memory card 1.mcr", folder, n);
			snprintf(want, sizeof want, "CARD-%u", n);
			check_text(p, want);
			snprintf(p, sizeof p, "%s/Slot %u/Continue.state", folder, n);
			snprintf(want, sizeof want, "CONT-%u", n);
			check_text(p, want);
			snprintf(p, sizeof p, "%s/Slot %u/Quick.state", folder, n);
			check_text(p, "QUICK");
			snprintf(p, sizeof p, "%s/Slot %u/Postcard 1.state", folder, n);
			snprintf(want, sizeof want, "PC-%u", n);
			check_text(p, want);
			snprintf(p, sizeof p, "%s/Slot %u/Cheats on.ini", folder, n);
			snprintf(want, sizeof want, "SW-%u", n);
			check_text(p, want);
		}
		assert_file_matches(BBP_SAVES_DIR "/pcsx-card2.mcd", shared, 131072);   /* shared and Game Code originals kept */
		assert_file_matches(BBP_SAVES_DIR "/SLUS-00777_1.mcd", code, 131072);
		check_text(BBP_STATES_DIR "/Slotty.sta", "CONT-095");                   /* and the 0.9.5 files */

		/* A private copy of the shared port 2 card is the session slot's */
		unsigned char mode = 2;
		snprintf(p, sizeof p, "%s/" BBP_PS1_PRIVATE_CARDS, folder);
		write_bytes(p, &mode, 1);
		bbp_launch_begin(0);
		assert(bbp_launch_verified(folder, BBG_OK, 3, gen[2]) == 0);
		assert(ps1_launch_progress_for_save(disc, "Slotty") == BBP_ROUTE_NEW);
		bbp_launch_end();
		assert(ps1_progress_card_path(p, sizeof p, BBP_SAVES_DIR "/pcsx-card2.mcd") && ends_with(p, "/Slot 3/Memory card 2.mcr"));
		ps1_progress_clear();
		bbp_session_end();
		snprintf(p, sizeof p, "%s/" BBP_PS1_PRIVATE_CARDS, folder);
		assert(!unlink(p));

		/* Menu reads (Home's Continue, the room): the bound slot, else the published Active slot, else Slot 1. Home's
		 * shown slot and the occupied slots come from that same read (seen), never from a second one. */
		assert(bbp_bind_playthrough(NULL, 0, 0));
		const bbp_game home = {.key = "Slotty", .progress_dir = folder};
		unsigned seen[2] = {9, 9};
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 1"));
		assert(seen[0] == 1 && seen[1] == 0);                          /* no Slots.ini: the implicit Slot 1 */
		write_slots_ini(folder, 3, gen, 9);
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 3"));
		assert(seen[0] == 3 && seen[1] == 0x87);
		assert(ps1_progress_state_path(p, sizeof p, &home, BBP_STATES_DIR "/Slotty" BBP_LOOSE_AUTO_EXT) == p &&
		       ends_with(p, "/Slot 3/Continue.state"));
		check_text(p, "CONT-3");
		assert(ps1_progress_cheat_in_folder(p, sizeof p, folder, ".codes") && ends_with(p, "/Slot 3/Cheats on.ini"));
		/* Home shows Slot 2 (Slots 1 and 2 in use) and its own Continue point; Slot 3 made Active before the press:
		 * the launch is refused (Home looks again), never started on a slot Home did not show */
		const uint32_t two_of_three[3] = {gen[0], gen[1], 0};
		write_slots_ini(folder, 2, two_of_three, 9);
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 2"));
		assert(seen[0] == 2 && seen[1] == 0x83);
		assert(ps1_progress_state_path(p, sizeof p, &home, BBP_STATES_DIR "/Slotty" BBP_LOOSE_AUTO_EXT) == p &&
		       ends_with(p, "/Slot 2/Continue.state"));
		check_text(p, "CONT-2");
		unsigned shown = seen[0];
		write_slots_ini(folder, 3, gen, 9);
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && seen[0] == 3);   /* the launch's own read */
		bbp_launch_begin(BBP_LAUNCH_SHOWN | shown);
		assert(bbp_launch_verified(folder, BBG_OK, seen[0], gen[seen[0] - 1]) == BBG_CHANGED);
		bbp_launch_end();
		unsigned bound_n;
		uint32_t bound_g;
		assert(!bbp_bound_playthrough(folder, &bound_n, &bound_g));
		bbp_launch_begin(BBP_LAUNCH_SHOWN | seen[0]);                    /* shown again: Slot 3, that one plays */
		assert(bbp_launch_verified(folder, BBG_OK, seen[0], gen[seen[0] - 1]) == 0);
		assert(ps1_launch_progress_for_save(disc, "Slotty") == BBP_ROUTE_NEW);
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 3") && seen[0] == 3);
		bbp_launch_end();
		ps1_progress_clear();
		bbp_session_end();
		assert(bbp_bind_playthrough(NULL, 0, 0));
		static const uint32_t two_gone[3] = {1, 0, 9};
		write_slots_ini(folder, 2, two_gone, 9);                       /* the Active slot deleted: the lowest in use */
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 1"));
		assert(seen[0] == 1 && seen[1] == 0x85);
		static const uint32_t none[3] = {0, 0, 0};
		write_slots_ini(folder, 1, none, 9);                            /* every slot deleted: no Continue, no slot */
		seen[0] = seen[1] = 9;
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) < 0 && seen[0] == 9 && seen[1] == 9);
		assert(!ps1_progress_state_path(p, sizeof p, &home, BBP_STATES_DIR "/Slotty" BBP_LOOSE_AUTO_EXT));
		write_slots_ini(folder, 3, gen, 9);
		snprintf(p, sizeof p, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
		FILE *f = fopen(p, "r+b");
		assert(f && !fseek(f, 40, SEEK_SET) && fputc(0x5a, f) != EOF && !fclose(f));   /* damaged: never guessed */
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) < 0 && seen[0] == 9 && seen[1] == 9);
		snprintf(p, sizeof p, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
		assert(!unlink(p));
		snprintf(p, sizeof p, "%s/" BBP_SLOT_MANAGED, folder);
		write_bytes(p, "1", 1);                                         /* slot-managed, no Slots.ini */
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) < 0 && seen[0] == 9 && seen[1] == 9);
		/* a session on a slot-managed folder the route did not bind is never an implicit Slot 1 */
		assert(!ps1_progress_activate("Slotty", folder, BBP_PROGRESS_BACKUPS_DIR "/ps1-x-1"));
		assert(bbp_bind_playthrough(folder, 2, gen[1]));                  /* bound: that slot, whatever is published */
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 2"));
		assert(seen[0] == 2 && seen[1] == 0);                          /* bound: no Slots.ini read */
		assert(ps1_progress_activate("Slotty", folder, BBP_PROGRESS_BACKUPS_DIR "/ps1-x-5"));
		assert(ps1_progress_slot_dir(p, sizeof p, folder, seen) > 0 && ends_with(p, "/Slot 2"));
		assert(seen[0] == 2 && seen[1] == 0);                          /* the session's route */
		assert(ps1_route_progress(p, sizeof p, BBP_STATES_DIR, "Slotty", ".st0") > 0 && strstr(p, "/Slot 2/"));
		ps1_progress_clear();
		assert(bbp_bind_playthrough(NULL, 0, 0));
		snprintf(p, sizeof p, "%s/" BBP_SLOT_MANAGED, folder);
		assert(!unlink(p));

		/* The shared card of the original Slot 1: kept only when no other playthrough ever
		 * existed; the answer is the three-way route, never only its bool */
		static const uint32_t only_first[3] = {1, 0, 0};
		const char *shared2 = BBP_SAVES_DIR "/pcsx-card2.mcd";
		struct { const char *what; uint32_t last; bool marker, damaged; unsigned number; int want; } cases[] = {
			{"no slot records", 0, false, false, 1, 0},
			{"a rename only (last generation still the first)", 1, false, false, 1, 0},
			{"a second slot made and deleted", 9, false, false, 1, -1},
			{"a slot folder action's marker", 1, true, false, 1, -1},
			{"a Slots.ini that cannot be read", 1, false, true, 1, -1},
			{"Slot 2 of a rename-only game", 1, false, false, 2, -1},
		};
		char ini[640], marker[640];
		snprintf(ini, sizeof ini, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
		snprintf(marker, sizeof marker, "%s/" BBP_SLOT_MANAGED, folder);
		for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
			if (cases[c].last) write_slots_ini(folder, 1, only_first, cases[c].last);
			if (cases[c].damaged) {
				FILE *d = fopen(ini, "r+b");
				assert(d && !fseek(d, 40, SEEK_SET) && fputc(0x5a, d) != EOF && !fclose(d));
			}
			if (cases[c].marker) write_bytes(marker, "1", 1);
			assert(bbp_bind_playthrough(folder, cases[c].number, cases[c].number == 1 ? 1 : 5));
			assert(ps1_progress_activate("Slotty", folder, BBP_PROGRESS_BACKUPS_DIR "/ps1-x-1"));
			int route = ps1_progress_card_route(p, sizeof p, shared2);
			if (route != cases[c].want) fprintf(stderr, "card route, %s: %d\n", cases[c].what, route);
			assert(route == cases[c].want);
			assert(ps1_progress_card_route(p, sizeof p, BBP_SAVES_DIR "/SLUS-00777_1.mcd") == 0);   /* Game Code */
			assert(ps1_progress_card_route(p, sizeof p, BBP_SAVES_DIR "/Slotty.srm") == 0);         /* not a port */
			ps1_progress_clear();
			assert(bbp_bind_playthrough(NULL, 0, 0));
			if (cases[c].marker) assert(!unlink(marker));
			if (cases[c].last) assert(!unlink(ini));
		}
		/* an existing private copy is used whatever the metadata; a private path that cannot be named is refused */
		snprintf(p, sizeof p, "%s/" BBP_PS1_PRIVATE_CARDS, folder);
		write_bytes(p, &mode, 1);
		write_slots_ini(folder, 1, only_first, 9);
		assert(bbp_bind_playthrough(folder, 1, 1) && ps1_progress_activate("Slotty", folder, BBP_PROGRESS_BACKUPS_DIR "/ps1-x-1"));
		char routed[640], tiny[8];
		assert(ps1_progress_card_route(routed, sizeof routed, shared2) == 1 && ends_with(routed, "/Slot 1/Memory card 2.mcr"));
		assert(ps1_progress_card_route(tiny, sizeof tiny, shared2) == -1);
		assert(ps1_progress_card_route(routed, sizeof routed, BBP_SAVES_DIR "/pcsx-card1.mcd") == -1);   /* port 1: no copy */
		ps1_progress_clear();
		assert(bbp_bind_playthrough(NULL, 0, 0));
		assert(!unlink(ini));
		snprintf(p, sizeof p, "%s/" BBP_PS1_PRIVATE_CARDS, folder);
		assert(!unlink(p));

		/* Save Slots' question before a new playthrough: which card ports the game's own settings share */
		unsigned mask = 7;
		char settings[640];
		snprintf(settings, sizeof settings, "%s/Settings.ini", folder);
		(void)unlink(settings);
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 2);               /* defaults: port 2 shared */
		bool switch_mode;
		assert(ps1_import_ports(folder, &mask, &switch_mode) && mask == 2 && !switch_mode);
		/* Save Slots' glue (bb_save_slots_manage) with this resolver, not a stand-in: a Create or Copy into Slot 2 or 3
		 * carries the shared ports; Slot 1 and other systems are not asked */
		const bbp_game slot_game = {.system = "ps1", .key = "Slotty", .progress_dir = folder};
		bb_slot_request req = {.game = &slot_game, .action = BB_SLOT_CREATE, .target = 2};
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_OK && req.shared_cards == 2);
		req = (bb_slot_request){.game = &slot_game, .action = BB_SLOT_COPY, .source = 1, .target = 3};
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_OK && req.shared_cards == 2);
		req = (bb_slot_request){.game = &slot_game, .action = BB_SLOT_CREATE, .target = 1, .shared_cards = 7};
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_OK && req.shared_cards == 7);
		all_games_card[0] = "shared";
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 3);               /* the all-games value */
		all_games_card[0] = NULL;
		write_bytes(settings, "smooth=1\no.memcard1=shared\no.memcard2=serial\n", 45);
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 1);               /* the game's own, both ports */
		write_bytes(settings, "o.memcard2=none\n", 16);
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 0);               /* changed: true with nothing shared */
		assert(ps1_import_ports(folder, &mask, &switch_mode) && !mask && !switch_mode);
		write_bytes(settings, "o.memcard2=serial\n", 18);
		assert(ps1_import_ports(folder, &mask, &switch_mode) && !mask && !switch_mode);
		write_bytes(settings, "o.memcard2=none\n", 16);
		all_games_card[0] = "serial";
		assert(ps1_import_ports(folder, &mask, &switch_mode) && !mask && switch_mode);
		all_games_card[0] = "none";
		assert(ps1_import_ports(folder, &mask, &switch_mode) && !mask && switch_mode);
		all_games_card[0] = NULL;
		write_bytes(settings, "o.memcard2=libretro\n", 20);                      /* not a port 2 value: its default */
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 2);
		snprintf(p, sizeof p, "%s/" BBP_PS1_PRIVATE_CARDS, folder);
		write_bytes(p, &mode, 1);                                                /* already private: the same answer */
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 2);
		assert(!unlink(p));
		char line[300];
		memset(line, 'x', sizeof line);
		memcpy(line, "o.memcard1=", 11);
		line[sizeof line - 1] = '\n';
		write_bytes(settings, line, sizeof line);                                /* a line no reader takes: unknown */
		assert(!ps1_slot_shared_ports(folder, &mask) && mask == 0);
		req = (bb_slot_request){.game = &slot_game, .action = BB_SLOT_CREATE, .target = 3, .shared_cards = 5};
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_BUSY && req.shared_cards == 5);   /* unknown: refused */
		assert(!unlink(settings));
		char bak[660];
		snprintf(bak, sizeof bak, "%s.bak", settings);
		write_bytes(bak, line, sizeof line);                                     /* only its copy, unreadable: unknown */
		assert(!ps1_slot_shared_ports(folder, &mask));
		assert(!unlink(bak));
		assert(!__real_mkdir(settings, 0700));                                   /* not a file: unknown */
		assert(!ps1_slot_shared_ports(folder, &mask));
		assert(!rmdir(settings));
		assert(!ps1_slot_shared_ports(BBP_SAVES_DIR, &mask) && !ps1_slot_shared_ports(NULL, &mask));
		/* a settings change of the game not on the card yet: asked again later, then answered from it */
		assert(ps1_settings_bind("Slotty", folder));
		gamecfg_open("Slotty");
		gamecfg_set("o.memcard1", "shared");
		assert(!ps1_slot_shared_ports(folder, &mask));
		req = (bb_slot_request){.game = &slot_game, .action = BB_SLOT_COPY, .source = 1, .target = 2};
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_BUSY && !req.shared_cards);   /* pending: asked again */
		gamecfg_end();
		drain_settings();
		assert(ps1_slot_shared_ports(folder, &mask) && mask == 3);
		assert(bb_slot_card_ports(&req, ps1_slot_shared_ports) == BBG_OK && req.shared_cards == 3);
		assert(ps1_settings_bind(NULL, NULL));
		free(shared);
		free(code);
		free(moved_card);
		_exit(0);
	}
	int st;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	puts("ps1-move: Save Slots: Slot 1/2/3 sessions write their own card, Continue, postcards, cheat switches and ring; "
		"menu reads take the published Active slot; ambiguous or unreadable slots fail closed; shared ports answered read only");
}
