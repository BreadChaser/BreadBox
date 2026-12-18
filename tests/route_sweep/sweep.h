/* Shared types for the route-level M1/M2 cut sweep (tests/route_sweep/). */
#ifndef ROUTE_SWEEP_SWEEP_H
#define ROUTE_SWEEP_SWEEP_H

#include "fs_cut.h"
#include "tree_util.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	SWEEP_MAX_GAMES = 2
};

typedef enum {
	END_NONE = 0,
	END_LAUNCHED,         /* launched directly with own bytes */
	END_HELD_CLEARED,     /* reached hold; Back + all offered earlier copies verified; relaunched */
	END_HELD_NO_COPY,     /* reached hold with no earlier copy offered */
	END_REFUSED_FOREIGN,  /* refused cleanly because another owner holds the shared key/name */
	END_STRANDED          /* launch and Earlier saves both failed */
} game_end_state;

typedef struct {
	char tag;                          /* 'A' or 'B' */
	char name[32];
	unsigned char owner_rec[64];
	size_t owner_rec_len;
	char owner_hex16[17];              /* 16-hex bbg_game.owner prefix */
	char backup_rel[256];              /* e.g. sdmc:/3ds/BreadBox/Saves/Backups/... */
	char loose_rel[256];               /* optional loose battery path */
	bool loose_shared;                 /* true when A and B share one loose key */
	bool expect_battery;               /* true when launched folder must have a valid battery */
	bool allow_legacy_ok;              /* true if legacy route is acceptable for this game */
	bool expect_blocked_when_claimed;  /* S2: game refused when other owner holds shared key */
	bool allow_no_backup_exception;    /* I3 documented exception */
} sweep_game_desc;

typedef struct {
	int route_rc;                      /* bbp_route_result */
	game_end_state end_state;
	char live_folder[512];
	bool used_earlier_saves;
	bool earlier_saves_ok;
	bool back_checked;
	unsigned picks_offered;
	unsigned picks_tested;
	bool relaunch_ok;
	char relaunch_folder[512];
	bool has_battery;
	bool has_any_sav;
	sweep_pay_kind bat_kind;
	char bat_game;
	uint8_t bat_ver;
	bool no_backup_loss_exc;
	bool allow_unclaimed_payload;      /* S2 pre-C: B may legitimately claim unclaimed shared loose file */
	bool expect_this_game_blocked;     /* per-case override (e.g. S6b held with no backup) */
	bool expect_fresh_empty;           /* second cartridge starts fresh with empty Slot 1 */
	bool expect_old_save_taken_notice; /* first fresh publish must fire BBM_NOTICE_OLD_SAVE_TAKEN once */
	bool expect_other_save_notice;     /* S7: extra .sav in slot must fire BBM_NOTICE_OTHER_SAVE once */
	bool expect_name_used_hold;        /* S6: hold card must report BBM_PICK_HOLD_NAME_USED */
	unsigned notice_counts[4];         /* indexed by bbm_notice (0..3) across launch + relaunch */
	int pick_reason;                   /* last bbm_pick_reason seen during launch */
	bool other_touched_i5;
	char i5_detail[256];
	bool keep_i4_violated;
	char i4_detail[256];
	bool extra_fail;
	char extra_detail[256];
} restart_game_result;

typedef struct {
	restart_game_result games[SWEEP_MAX_GAMES];
	unsigned ngames;
	bool skip_i1_for_game[SWEEP_MAX_GAMES]; /* e.g. S2 pre-C when B claimed unclaimed loose file */
	bool skip_i2_unclaimed_shared;          /* S2 pre-C: unclaimed shared loose bytes may live in B */
	bool allow_rev_adoption;                /* S3/S4c: GBA rev B may legitimately hold rev A's adopted bytes */
	bool released_i4_checked;
	bool released_i4_violated;
	char released_i4_detail[256];
} restart_outcome;

typedef struct {
	const char *id;                    /* "S5", "S1", "S2", "S3", "S4a", ... */
	const char *summary;
	unsigned ngames;
	bool has_two_orders;               /* true => test A-then-B and B-then-A */
	/* Build initial card inside current working directory (already chdir'd to card dir). */
	bool (*setup)(sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	/* Run the scenario script (called inside a forked child, cwd == card dir, fs_cut armed). */
	bool (*run_script)(const sweep_game_desc games[SWEEP_MAX_GAMES], fs_cut_shared *sh);
	/* Restart & recover after a cut (called inside a fresh forked child, cwd == card dir).
	 * order: 0 = A then B (or solo), 1 = B then A. */
	bool (*restart)(const sweep_game_desc games[SWEEP_MAX_GAMES], const fs_cut_shared *cut,
		int order, restart_outcome *out);
} sweep_scenario;

/* Callback adapter for real route + Earlier saves + Back & all-offered-picks hold testing. */
typedef struct {
	int (*route)(char folder[512], void *ctx);
	int (*earlier_saves)(void *ctx);
	const char *system_id;
	const char *key;
	char expected_game_tag;
	bool expect_battery;
	bool allow_unclaimed_payload;
	void *ctx;
} sweep_route_ops;

/* Deterministic hooks installed in every child before calling production routes. */
void sweep_install_hooks(void);
void sweep_set_id_epoch(uint64_t base);
void sweep_tick_wall_clock(void);

/* Configure bbm_cards callbacks (answer for ask, pick index for pick_whole). */
void sweep_set_cards(int ask_answer, int pick_index);
void sweep_reset_card_trace(void);
bool sweep_pick_was_called(bool *hold_out, int *offered_out);
int sweep_pick_reason(void);
unsigned sweep_notice_count(int what);
bool sweep_slot_has_any_sav(const char *folder);

/* Drive launch -> if held, test Back (-1) and every offered copy (0..n-1) + relaunch! */
void sweep_launch_and_verify(const sweep_route_ops *ops, int ask_answer, restart_game_result *res);

/* Shared helpers. */
bool sweep_snap_released(const char *card_root, tree_snap *out);
bool sweep_find_live_folder(const char *card_root, const char *system_folder,
	const sweep_game_desc *g, char out[512]);
bool sweep_owner_has_committed_tx(const char *card_root, const char *system_folder,
	const sweep_game_desc *g);
void sweep_inspect_battery(const char *folder, const char *system_id, const char *key,
	restart_game_result *res);
bool sweep_write_payload(const char *path, char tag, uint8_t ver, bool bump_mtime);
void sweep_fill_owner_hex16(const void *rec, size_t len, char out[17]);
bool sweep_snap_game_dirs(const char *live_folder, const char *backup_rel,
	tree_snap *live_out, tree_snap *whole_out);

/* Scenario exports. */
extern const sweep_scenario g_scenario_s5;
extern const sweep_scenario g_scenario_s1;
extern const sweep_scenario g_scenario_s2;
extern const sweep_scenario g_scenario_s3a;
extern const sweep_scenario g_scenario_s3b;
extern const sweep_scenario g_scenario_s4a;
extern const sweep_scenario g_scenario_s4b;
extern const sweep_scenario g_scenario_s4c_bak;
extern const sweep_scenario g_scenario_s4c_tmp;
extern const sweep_scenario g_scenario_s4d;
extern const sweep_scenario g_scenario_s4e;
extern const sweep_scenario g_scenario_s4f;
extern const sweep_scenario g_scenario_s6a;
extern const sweep_scenario g_scenario_s6b;
extern const sweep_scenario g_scenario_s7;
extern const sweep_scenario g_scenario_s8;
extern const sweep_scenario g_scenario_s9;

/* GBA ROM fixture helper shared by S3 and S4c. */
bool sweep_write_gba_rom(const char *path, const char code4[4], unsigned char rev_byte);

const sweep_scenario *sweep_get_scenarios(unsigned *count_out);
/* Save Slots: a new GBA revision never copies a slot-managed folder. cwd: an empty card. */
bool sweep_gba_managed_adoption(void);

#endif
