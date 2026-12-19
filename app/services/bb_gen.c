/* A game's progress as one generation (a directory) and its replacement: build, commit by one rename, move the old
 * generation to Backups whole, rename the new one into place, verify, settle. The recovery table (bbg_recover) is
 * the only code that runs after the commit, live or after a restart. Each recovery row is named (B1, N3, U2, ...) where it is handled. */
#pragma GCC optimize("Oz")
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif
#include "bb_timing.h"
#include "bb_gen_internal.h"
#include "bb_paths.h"
#include "bb_owner_readers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

/* Game, transaction and backup folders are touched only through handles (bbg_open_dir): the raw calls are errors. */
#ifndef BB_RESIDENT_MODULE_BUILD
#pragma GCC poison bbfs_rename bbfs_list bbfs_stat bbfs_unlink bbfs_create bbfs_mkdir bbfs_open_read
#endif

enum { MAX_TX = 16, STEPS = 24, HEADROOM = 64 * 1024 };

/* ---- names ----------------------------------------------------------------------------------------------------- */
static bool tx_dir(char out[BBG_PATH], const bbg_game *g, const char *tx, const char *what)
{
	return snprintf(out, BBG_PATH, "%s/.gen-%s-%s-%s", g->system_dir, g->owner, tx, what) < BBG_PATH;
}

static bool whole_parent(char out[BBG_PATH], const bbg_game *g)
{
	return bbg_path(out, g->backup_dir, "Whole");
}

static bool placeholder(char out[BBG_PATH], const bbg_game *g, const char *tx)
{
	char parent[BBG_PATH];   /* ".slot-" + tx + "-pad" is as long as "<when10>-<tx>": B's entry is reserved */
	return whole_parent(parent, g) && snprintf(out, BBG_PATH, "%s/.slot-%s-pad0", parent, tx) < BBG_PATH;
}

/* ---- what is on the card for this owner ------------------------------------------------------------------------ */
typedef struct { char tx[BBG_OWNER]; bool next; } tx_name;
typedef struct { const bbg_game *g; tx_name t[MAX_TX]; unsigned n; bool overflow; } tx_scan;

static bool scan_visit(const char *name, bool is_dir, void *context)
{
	tx_scan *s = context;
	char prefix[32];
	snprintf(prefix, sizeof prefix, ".gen-%s-", s->g->owner);
	size_t pl = strlen(prefix);
	if (strncmp(name, prefix, pl) || strlen(name) < pl + 16 || strspn(name + pl, "0123456789abcdef") < 16) return true;
	const char *what = name + pl + 16;
	bool next = !strcmp(what, "-next"), build = !strcmp(what, "-build");
	if (!next && !build) return true;
	if (!is_dir || s->n == MAX_TX) { s->overflow = true; return false; }
	snprintf(s->t[s->n].tx, BBG_OWNER, "%.16s", name + pl);
	s->t[s->n++].next = next;
	return true;
}

/* After a listing: an entry at this owner's transaction name that holds another game's whole record is not this
 * owner's. It is dropped: not held, not counted, never read or moved (its name stays taken; new ids are fresh). */
static bbfs_rc own_only(tx_scan *s)
{
	unsigned keep = 0;
	for (unsigned i = 0; i < s->n; i++) {
		char path[BBG_PATH];
		bbg_dir h;
		if (!tx_dir(path, s->g, s->t[i].tx, s->t[i].next ? "next" : "build")) return BBFS_ERR;
		bbg_dir_state ds = bbg_open_dir(s->g, path, &h);
		if (ds == BBG_DIR_UNKNOWN) return BBFS_ERR;
		if (ds != BBG_DIR_FOREIGN) s->t[keep++] = s->t[i];
	}
	s->n = keep;
	return BBFS_OK;
}
static bbfs_rc list_own(const bbg_game *g, tx_scan *s, bool (*visit)(const char *, bool, void *), void *context)
{
	bbfs_rc rc = bbg_list_names(g->system_dir, visit, context);
	return rc == BBFS_OK && !s->overflow ? own_only(s) : rc;
}

bool bbg_tx_name(const bbg_game *g, const char *name)
{
	tx_scan s = {.g = g};
	return g && name && (!scan_visit(name, true, &s) || s.n);
}

/* G_TWIN: settled, with its manifest also still under the unsettled name (a cut inside the settle rename). */
typedef enum { G_ABSENT, G_SETTLED, G_UNSETTLED, G_NO_ID, G_BAD, G_FOREIGN, G_TWIN } g_state;

/* The file a/ra has exactly the bytes of b/rb: OK, else BAD (or the read error). */
static bbfs_rc same_bytes(const bbg_dir *a, const char *ra, const bbg_dir *b, const char *rb)
{
	uint64_t s1, s2, h1, h2;
	uint32_t c1, c2;
	bbfs_rc rc = bbg_dir_hash(a, ra, &s1, &c1, &h1);
	if (rc == BBFS_OK) rc = bbg_dir_hash(b, rb, &s2, &c2, &h2);
	return rc == BBFS_ABSENT ? BBFS_BAD : rc != BBFS_OK ? rc : s1 == s2 && c1 == c2 && h1 == h2 ? BBFS_OK : BBFS_BAD;
}

bool bbg_set_strong(bbg_game *g, const void *record, size_t len)
{
	if (!g || len > sizeof g->strong || (len && !record)) return false;
	memcpy(g->strong, record, len);
	g->strong_len = (unsigned)len;
	return true;
}

/* A game's generation names its in-game save (a game is given its name; a family, Drawings or Settings, has none): a
 * manifest of a game without the name is not a whole generation. */
static bool named_ok(const bbg_game *g, const bbg_manifest *m) { return !g->save_name[0] || m->save_name[0]; }

/* G's state and generation id (the id of a folder without .gen, made before generations existed: all zeros); gh is
 * G opened for this owner (another game's folder: G_FOREIGN, nothing in it read). */
static bbfs_rc read_g(const bbg_game *g, g_state *st, bbg_manifest *man, bbg_dir *gh)
{
	memset(man, 0, sizeof *man);
	memset(gh, 0, sizeof *gh);
	gh->state = BBG_DIR_ABSENT;
	if (!g->game_dir[0]) { *st = G_ABSENT; return BBFS_OK; }   /* no live name known */
	switch (bbg_open_dir(g, g->game_dir, gh)) {
	case BBG_DIR_ABSENT: *st = G_ABSENT; return BBFS_OK;
	case BBG_DIR_FOREIGN: *st = G_FOREIGN; return BBFS_OK;      /* never touched */
	case BBG_DIR_UNKNOWN: return BBFS_ERR;
	default: break;
	}
	if (!gh->is_dir) { *st = G_BAD; return BBFS_OK; }
	bbfs_rc rs = bbg_dir_stat(gh, BBG_GEN, NULL), ru = bbg_dir_stat(gh, BBG_GEN_UNSETTLED, NULL);
	if ((rs != BBFS_OK && rs != BBFS_ABSENT) || (ru != BBFS_OK && ru != BBFS_ABSENT)) return BBFS_ERR;
	bool twin = false;
	if (rs == BBFS_OK && ru == BBFS_OK) {                        /* one generation under both names, else a hold */
		bbfs_rc same = same_bytes(gh, BBG_GEN, gh, BBG_GEN_UNSETTLED);
		if (same == BBFS_BAD) { *st = G_BAD; return BBFS_OK; }
		if (same != BBFS_OK) return same;
		twin = true;
	}
	if (rs == BBFS_ABSENT && ru == BBFS_ABSENT) {
		*st = G_NO_ID;
		snprintf(man->gen, BBG_OWNER, "%016x", 0);
		return BBFS_OK;
	}
	bbfs_rc rc = bbg_dir_manifest(gh, rs == BBFS_OK ? BBG_GEN : BBG_GEN_UNSETTLED, man);
	if (rc == BBFS_BAD || (rc == BBFS_OK && (strcmp(man->owner, g->owner) || !named_ok(g, man)))) {
		bbg_manifest_free(man);
		*st = G_BAD;
		return BBFS_OK;
	}
	if (rc != BBFS_OK) return rc;
	*st = twin ? G_TWIN : rs == BBFS_OK ? G_SETTLED : G_UNSETTLED;
	return BBFS_OK;
}

/* The generation in d is exactly `man` (members and bytes, and its receipt when it has one). */
static bbfs_rc verify_tree(const bbg_dir *d, const bbg_manifest *man)
{
	bbfs_rc rc = bbg_dir_matches(d, &man->inv);
	if (rc != BBFS_OK || !man->has_receipt) return rc;
	uint64_t s; uint32_t c; uint64_t h;
	rc = bbg_dir_hash(d, BBG_RECEIPT, &s, &c, &h);
	if (rc == BBFS_ABSENT) return BBFS_BAD;
	if (rc != BBFS_OK) return rc;
	return s == man->rsize && c == man->rcrc && h == man->rfnv ? BBFS_OK : BBFS_BAD;
}

/* A transaction directory (opened for this owner) and its manifest: bound to this owner and transaction, and
 * complete. Another game's folder is refused by the handle before anything in it is read. */
static bbfs_rc load_tx(const bbg_game *g, const bbg_dir *d, const char *tx, const char *manifest_name, bbg_manifest *man)
{
	bbfs_rc rc = bbg_dir_manifest(d, manifest_name, man);
	if (rc == BBFS_ABSENT) return BBFS_BAD;
	if (rc != BBFS_OK) return rc;
	if (strcmp(man->owner, g->owner) || strcmp(man->tx, tx) || !named_ok(g, man)) rc = BBFS_BAD;
	if (rc == BBFS_OK) rc = verify_tree(d, man);
	if (rc != BBFS_OK) bbg_manifest_free(man);
	return rc;
}

/* B, the outgoing generation of transaction `tx`, still whole and this owner's. */
static bbfs_rc verify_whole(const bbg_game *g, const char *b, const char *tx)
{
	char out_name[64];
	bbg_dir bh;
	snprintf(out_name, sizeof out_name, BBG_GEN_OUT "%s", tx);
	bbg_dir_state ds = bbg_open_dir(g, b, &bh);
	if (ds == BBG_DIR_UNKNOWN) return BBFS_ERR;
	if (ds != BBG_DIR_OURS) return BBFS_BAD;                   /* missing, damaged or another game's: not B */
	bbg_manifest m;
	bbfs_rc rc = load_tx(g, &bh, tx, out_name, &m);
	if (rc == BBFS_OK) bbg_manifest_free(&m);
	return rc;
}

#ifdef BBG_TRACE
#define from_rc(rc) (fprintf(stderr, "bbg %s:%d rc=%d\n", __func__, __LINE__, (int)(rc)), from_rc_(rc))
#else
#define from_rc from_rc_
#endif
#ifdef BBG_TRACE
#define HOLD_AT() (fprintf(stderr, "bbg hold %s:%d\n", __func__, __LINE__), BBG_HOLD)
#else
#define HOLD_AT() BBG_HOLD
#endif
static bbg_result from_rc_(bbfs_rc rc)
{
	return rc == BBFS_NOSPACE ? BBG_NO_SPACE : rc == BBFS_BAD ? BBG_HOLD : BBG_UNKNOWN;
}

/* Old journals of the development branch (row H6): only a hold-restore moves them. */
/* Outgoing markers left by a transaction that never committed (row H5). */
typedef struct { char names[MAX_TX][BBG_REL]; unsigned n; bool overflow; } out_scan;
static bool out_visit(const char *name, bool is_dir, void *context)
{
	out_scan *o = context;
	if (is_dir || strncmp(name, BBG_GEN_OUT, strlen(BBG_GEN_OUT))) return true;
	if (o->n == MAX_TX) { o->overflow = true; return false; }
	snprintf(o->names[o->n++], BBG_REL, "%s", name);
	return true;
}

/* A development journal in the live folder (outside the fault model): a hold. The root listing also collects the
 * outgoing markers (o), so recovery reads the root once. */
typedef struct { bool found, slot_busy; out_scan *o; const char *dir; } dev_scan;
static bool dev_visit(const char *name, bool is_dir, void *context)
{
	dev_scan *d = context;
	size_t n = strlen(name);
	bool hit = !strncmp(name, ".bb-tx", 6) || !strcmp(name, ".bb-quarantine") ||
		(n > 5 && !strcmp(name + n - 5, ".prev")) || (n > 7 && !strcmp(name + n - 7, ".moving")) ||
		(n > 8 && !strcmp(name + n - 8, ".txstage"));
	if (hit) d->found = true;
	/* Save Slots manages the folder: its journal, its layout marker or its Slots.ini (and that file's staging names) */
	if (!strncmp(name, BBP_SLOT_JOURNAL, sizeof(BBP_SLOT_JOURNAL) - 1) ||
	    bbfs_name_eq(d->dir, name, BBP_SLOT_MANAGED) || bbfs_name_eq(d->dir, name, BBP_SLOT_MANIFEST_NAME) ||
	    !strncmp(name, BBP_SLOT_MANIFEST_NAME, sizeof(BBP_SLOT_MANIFEST_NAME) - 1)) d->slot_busy = true;
	if (d->o && !out_visit(name, is_dir, d->o)) return false;
	return !hit || d->o;
}

static bbfs_rc has_dev_journal(const bbg_dir *gh, bool *found, bool *slot_busy, out_scan *o)
{
	dev_scan d = {.o = o, .dir = gh ? gh->path_ : NULL};
	if (o) memset(o, 0, sizeof *o);
	bbfs_rc rc = bbg_dir_list(gh, NULL, dev_visit, &d);
	d.o = NULL;
	d.dir = NULL;
	for (unsigned s = 1; rc == BBFS_OK && !d.found && s <= 3; s++) {
		char slot[16];
		snprintf(slot, sizeof slot, "Slot %u", s);
		rc = bbg_dir_list(gh, slot, dev_visit, &d);
		if (rc == BBFS_ABSENT) rc = BBFS_OK;
	}
	*found = d.found;
	*slot_busy = d.slot_busy;
	return rc;
}

/* The folders every generation of this game has (bbg_game.dirs). One missing from a settled folder is outside the
 * fault model (each was made in the build before the commit): a hold, every byte kept. */
static bbfs_rc shape_present(const bbg_game *g, const bbg_dir *gh)
{
	for (const char *const *d = g->dirs; d && *d; d++) {
		bool dir = false;
		bbfs_rc rc = bbg_dir_stat(gh, *d, &dir);
		if (rc == BBFS_ABSENT || (rc == BBFS_OK && !dir)) return BBFS_BAD;
		if (rc != BBFS_OK) return rc;
	}
	return BBFS_OK;
}

/* No live folder and nothing in flight: a first move, unless the owner already has a whole backup (its live folder
 * went missing outside the fault model): then a hold, so no blank or loose copy takes the name. */
static bbfs_rc whole_manifest(const bbg_game *g, const char *dir, bbg_dir *wh, bbg_manifest *m);

/* A whole backup counts as evidence only when its payload verifies against its manifest: OK (m filled), BAD (not
 * evidence: not this owner's, damaged), or the I/O error (unknown). */
static bbfs_rc whole_verified(const bbg_game *g, const char *dir, bbg_manifest *m)
{
	bbg_dir wh;
	bbfs_rc rc = whole_manifest(g, dir, &wh, m);
	if (rc != BBFS_OK) return rc;
	rc = bbg_dir_matches(&wh, &m->inv);
	if (rc != BBFS_OK) bbg_manifest_free(m);
	return rc;
}

static bbg_result absent_state(const bbg_game *g)
{
	bbg_whole w[8];
	int n = bbg_whole_list(g, w, 8);
	if (n < 0) return BBG_UNKNOWN;
	for (int i = 0; i < n; i++) {
		bbg_manifest m;
		bbfs_rc rc = whole_verified(g, w[i].dir, &m);
		if (rc == BBFS_OK) { bbg_manifest_free(&m); return HOLD_AT(); }
		if (rc != BBFS_BAD) return BBG_UNKNOWN;
	}
	return BBG_ABSENT;
}

bbg_result bbg_vacant_state(const bbg_game *g) { return g ? absent_state(g) : BBG_FAILED; }

/* A live folder with no transaction: settled with its shape, or held. */
static bbg_result settled_state(const bbg_game *g, const bbg_dir *gh)
{
	bbfs_rc rc = shape_present(g, gh);
	return rc == BBFS_OK ? BBG_OK : rc == BBFS_BAD ? HOLD_AT() : from_rc(rc);
}

/* ---- the committed transaction: one step per call --------------------------------------------------------------- */
typedef enum { STEP_AGAIN, STEP_DONE } step_out;
/* What a step did to this owner's transaction names (the recovery keeps the list it read, step to step): the index of
 * the one name it moved away, TX_SAME (it changed only names inside the live folder or the backups), or TX_RELIST. */
enum { TX_SAME = -1, TX_RELIST = -2 };

/* d (or its child rel) renamed to `to`, fenced: a handle that is not this owner's refuses. */
static bbg_result rename_fenced(const bbg_dir *d, const char *rel, const char *to)
{
	bbfs_rc rc = bbg_dir_rename(d, rel, to);
	if (rc != BBFS_OK) return from_rc(rc == BBFS_EXISTS ? BBFS_BAD : rc);
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
}

static bbg_result park_fenced(const bbg_dir *d, const char *rel, const bbg_game *g, const char *label)
{
	bbfs_rc rc = bbg_dir_park(d, rel, g->backup_dir, label);
	if (rc != BBFS_OK) return from_rc(rc);
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
}

static bbg_result of_state(bbg_dir_state ds)
{
	return ds == BBG_DIR_FOREIGN ? BBG_FOREIGN : ds == BBG_DIR_UNKNOWN ? BBG_UNKNOWN : BBG_OK;
}

/* Hold-restore: park every held name it lists, then install. It outranks every hold row: it is the player's way out.
 * Every held name still present, and the destination, are opened for this owner first, all before the first one
 * moves: another game's folder or an unreadable one among them and nothing moves. */
static bbg_result held_all_ours(const bbg_game *g, char (*held)[BBG_PATH], unsigned n)
{
	bool dest_held = false;
	for (unsigned i = 0; i <= n; i++) {
		const char *path = i < n ? held[i] : g->game_dir;
		if (i < n && !strcmp(held[i], g->game_dir)) dest_held = true;
		if (i == n && (dest_held || !g->game_dir[0])) break;
		bbg_dir h;
		bbg_result r = of_state(bbg_open_dir(g, path, &h));
		if (r != BBG_OK) return r;
	}
	return BBG_OK;
}

static bbg_result step_hold_restore(const bbg_game *g, const bbg_dir *next, const bbg_manifest *man, step_out *out)
{
	bbg_result pre = held_all_ours(g, man->aside, man->naside);
	if (pre != BBG_OK) { *out = STEP_DONE; return pre; }
	for (unsigned i = 0; i < man->naside; i++) {
		bbg_dir h;
		bbg_dir_state ds = bbg_open_dir(g, man->aside[i], &h);
		if (ds == BBG_DIR_ABSENT) continue;
		if (ds != BBG_DIR_OURS && ds != BBG_DIR_DAMAGED) { *out = STEP_DONE; return of_state(ds); }
		char label[64];
		snprintf(label, sizeof label, "%s-held%u", man->tx, i);
		*out = STEP_AGAIN;
		return park_fenced(&h, NULL, g, label);
	}
	*out = STEP_AGAIN;
	return rename_fenced(next, NULL, g->game_dir);
}

static bbg_result step_next(const bbg_game *g, const tx_scan *s, g_state gs, const bbg_manifest *gman, const bbg_dir *gh,
	step_out *out, int *gone)
{
	*gone = TX_RELIST;
	/* On the heap: sixteen manifests and handles would take most of a 32 KiB worker stack. */
	bbg_manifest *man = calloc(MAX_TX, sizeof *man);
	bbg_dir *h = calloc(MAX_TX, sizeof *h);
	if (!man || !h) { free(man); free(h); *out = STEP_DONE; return BBG_UNKNOWN; }
	bool valid[MAX_TX] = {false};
	unsigned nexts = 0, hold_restore = MAX_TX, hold_restores = 0;
	bbg_result res = BBG_OK, read_error = BBG_OK;
	for (unsigned i = 0; i < s->n; i++) {
		if (!s->t[i].next) continue;
		nexts++;
		char path[BBG_PATH];
		if (!tx_dir(path, g, s->t[i].tx, "next")) { read_error = BBG_UNKNOWN; continue; }
		bbg_dir_state ds = bbg_open_dir(g, path, &h[i]);
		if (ds == BBG_DIR_FOREIGN) continue;   /* another game's folder at our name: not valid, never read or moved (hold) */
		if (ds == BBG_DIR_UNKNOWN) { read_error = BBG_UNKNOWN; continue; }
		if (ds == BBG_DIR_ABSENT) continue;
		bbfs_rc rc = load_tx(g, &h[i], s->t[i].tx, BBG_GEN_UNSETTLED, &man[i]);
		if (rc != BBFS_OK && rc != BBFS_BAD) { read_error = from_rc(rc); continue; }   /* the way out still wins */
		valid[i] = rc == BBFS_OK;
		if (valid[i] && man[i].kind == BBG_KIND_HOLD_RESTORE) { hold_restore = i; hold_restores++; }
	}
	if (res == BBG_OK && hold_restores != 1) res = read_error;
	unsigned only = MAX_TX;
	for (unsigned i = 0; i < s->n; i++) if (s->t[i].next) only = i;
	*out = STEP_DONE;
	if (res == BBG_OK && hold_restores != 1 && nexts == 1 && valid[only] && strcmp(man[only].live, g->game_dir))
		res = HOLD_AT();                                           /* a transaction for another live name */
	bool twin = false;
	if (res == BBG_OK && hold_restores != 1 && nexts == 1 && valid[only] && gs == G_UNSETTLED) {
		bbfs_rc rc = same_bytes(&h[only], BBG_GEN_UNSETTLED, gh, BBG_GEN_UNSETTLED);
		if (rc == BBFS_OK) twin = true;                            /* the install rename was cut: both names left */
		else if (rc != BBFS_BAD) res = from_rc(rc);
	}
	if (res != BBG_OK) {
	} else if (twin) {             /* the stale -next only renamed aside: it may share the card's entries with G */
		char label[64];
		snprintf(label, sizeof label, "%s-next", man[only].tx);
		*out = STEP_AGAIN;
		*gone = (int)only;
		res = park_fenced(&h[only], NULL, g, label);
	} else if (hold_restores == 1) {
		res = step_hold_restore(g, &h[hold_restore], &man[hold_restore], out);
	} else if (nexts > 1 || !valid[only]) {
		res = HOLD_AT();                                            /* H1 */
	} else if (!strcmp(man[only].pred, BBG_NONE)) {
		if (gs != G_ABSENT || !g->game_dir[0]) res = HOLD_AT();     /* a first move beside a live folder */
		else { *out = STEP_AGAIN; *gone = (int)only; res = rename_fenced(&h[only], NULL, g->game_dir); }   /* N3 */
	} else if (gs != G_ABSENT) {                                   /* N1, or H2 */
		char out_name[64], marker[BBG_PATH];
		snprintf(out_name, sizeof out_name, BBG_GEN_OUT "%s", man[only].tx);
		bbg_manifest om;
		bbfs_rc rc = (gs == G_SETTLED || gs == G_NO_ID) && !strcmp(gman->gen, man[only].pred)
			? load_tx(g, gh, man[only].tx, out_name, &om) : BBFS_BAD;
		if (rc == BBFS_OK) {
			bool same_gen = !strcmp(om.gen, man[only].pred);
			bbg_manifest_free(&om);
			if (!same_gen) rc = BBFS_BAD;
		}
		bbg_dir wh;
		if (rc == BBFS_OK && man[only].backup[0] && bbg_open_dir(g, man[only].backup, &wh) == BBG_DIR_OURS &&
		    same_bytes(gh, out_name, &wh, out_name) == BBFS_OK && same_bytes(gh, BBG_GEN, &wh, BBG_GEN) == BBFS_OK) {
			/* the rename into Whole was cut and left both names: Whole is this transaction's outgoing copy, the live
			 * name its stale twin, only renamed aside (it may share the card's entries); the install comes next */
			char label[64];
			snprintf(label, sizeof label, "%s-live", man[only].tx);
			*out = STEP_AGAIN;
			*gone = TX_SAME;
			res = park_fenced(gh, NULL, g, label);
		} else if (rc != BBFS_OK) {
			res = from_rc(rc);
		} else if (!placeholder(marker, g, man[only].tx)) {
			res = BBG_UNKNOWN;
		} else {
			rc = bbg_placeholder(marker, false);                   /* frees the entry B was reserved */
			if (rc != BBFS_OK) res = from_rc(rc);
			else { *out = STEP_AGAIN; *gone = TX_SAME; res = rename_fenced(gh, NULL, man[only].backup); }
		}
	} else {                                                       /* N2, or H3 */
		bbfs_rc rc = man[only].backup[0] ? verify_whole(g, man[only].backup, man[only].tx) : BBFS_BAD;
		if (rc != BBFS_OK) res = from_rc(rc);
		else { *out = STEP_AGAIN; *gone = (int)only; res = rename_fenced(&h[only], NULL, g->game_dir); }
	}
	for (unsigned i = 0; i < s->n; i++) if (valid[i]) bbg_manifest_free(&man[i]);
	free(man);
	free(h);
	return res;
}

/* No committed transaction: park what never committed (B1, H5), then verify and settle an installed one (U1, U2). */
static bbg_result step_settle(const bbg_game *g, const tx_scan *s, g_state gs, const bbg_manifest *gman, const bbg_dir *gh,
	step_out *out, const out_scan *listed, int *gone)
{
	*out = STEP_AGAIN;
	*gone = TX_SAME;
	for (unsigned i = 0; i < s->n; i++) {
		char build[BBG_PATH], label[64];
		bbg_dir bh;
		if (!tx_dir(build, g, s->t[i].tx, "build")) return BBG_UNKNOWN;
		bbg_dir_state ds = bbg_open_dir(g, build, &bh);       /* another game's folder at this name is never parked */
		if (ds == BBG_DIR_ABSENT) continue;
		if (ds != BBG_DIR_OURS && ds != BBG_DIR_DAMAGED) { *out = STEP_DONE; return of_state(ds); }
		*gone = (int)i;
		/* B1. With no manifest it never reached the commit: copies only, removed (each failed attempt would otherwise
		 * add a copy under Set aside), the old files stay the truth. With one, a cut inside the commit rename can leave
		 * this name on the same card entries as the committed folder: only renamed (parked), nothing in it freed. */
		bbfs_rc rc = bbg_dir_stat(&bh, BBG_GEN_UNSETTLED, NULL);
		if (rc == BBFS_ABSENT) rc = bbg_dir_remove(&bh);
		else if (rc == BBFS_OK) { snprintf(label, sizeof label, "%s-build", s->t[i].tx); return park_fenced(&bh, NULL, g, label); }
		if (rc != BBFS_OK) return from_rc(rc);
		return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
	}
	if (gs != G_ABSENT && gs != G_BAD) {
		out_scan own = {.n = 0};
		const out_scan *o = listed ? listed : &own;                  /* the root this step already read, or now */
		bbfs_rc rc = listed ? BBFS_OK : bbg_dir_list(gh, NULL, out_visit, &own);
		if (rc != BBFS_OK || o->overflow) return from_rc(rc == BBFS_OK ? BBFS_ERR : rc);
		if (o->n) {
			char label[64];
			snprintf(label, sizeof label, "%.48s", o->names[0] + 1);
			return park_fenced(gh, o->names[0], g, label);        /* H5 */
		}
	}
	*out = STEP_DONE;
	if (gs == G_ABSENT) return absent_state(g);
	if (gs == G_BAD) return HOLD_AT();
	if (gs != G_UNSETTLED) return settled_state(g, gh);
	bbfs_rc rc = verify_tree(gh, gman);                            /* V */
	if (rc == BBFS_OK && strcmp(gman->pred, BBG_NONE))
		rc = gman->backup[0] ? verify_whole(g, gman->backup, gman->tx) : BBFS_BAD;
	if (rc != BBFS_OK) return from_rc(rc);                         /* H4 */
	char to[BBG_PATH];
	if (!bbg_dir_child(gh, BBG_GEN, to)) return BBG_UNKNOWN;
	bbg_result r = rename_fenced(gh, BBG_GEN_UNSETTLED, to);       /* S */
	if (r != BBG_OK) return r;
	/* Under the names lock S changes only the manifest name. Keep the
	 * verified owner and inventory, but check both names and the current
	 * caller's required directories. Reclassify an unexpected rename. */
	bbfs_rc live = bbg_dir_stat(gh, BBG_GEN, NULL);
	bbfs_rc pending = bbg_dir_stat(gh, BBG_GEN_UNSETTLED, NULL);
	if ((live != BBFS_OK && live != BBFS_ABSENT) || (pending != BBFS_OK && pending != BBFS_ABSENT))
		return BBG_UNKNOWN;
	if (live == BBFS_OK && pending == BBFS_ABSENT) return settled_state(g, gh);
	*out = STEP_AGAIN;
	return BBG_OK;
}

/* The live name a committed first move installs to, for a route that has not found the folder (its name is chosen
 * when the move starts). game_dir_out stays empty when nothing is in flight. */
/* The live name an owner's newest whole backup was moved out of: a hold with no live folder and no trustworthy
 * transaction still knows where its way out installs. */
static bool live_from_backups(const bbg_game *g, char out[BBG_PATH])
{
	bbg_whole w[8];
	int n = bbg_whole_list(g, w, 8);
	for (int i = 0; i < n; i++) {
		bbg_manifest m;
		if (whole_verified(g, w[i].dir, &m) != BBFS_OK) continue;
		bool ok = m.live[0] && snprintf(out, BBG_PATH, "%s", m.live) < BBG_PATH;
		bbg_manifest_free(&m);
		if (ok) return true;
	}
	return false;
}

/* The live name a committed first move (or a hold's way out) installs to, for a route that has not found the folder
 * (its name is chosen when the move starts). game_dir_out stays empty when nothing is in flight. A valid hold-restore
 * outranks every other transaction; an unreadable or conflicting one is not trusted for the name. */
bbg_result bbg_recover_find(const bbg_game *g, char game_dir_out[BBG_PATH])
{
	game_dir_out[0] = 0;
	if (!g || !bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	if (!bbg_ensure_boot()) return BBG_UNKNOWN;
	tx_scan s = {.g = g};
	bbfs_rc rc = list_own(g, &s, scan_visit, &s);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) return from_rc(rc);
	if (s.overflow) return HOLD_AT();
	bbg_game local = *g;
	char ordinary[BBG_PATH] = "", restore[BBG_PATH] = "";
	unsigned ordinary_n = 0;
	for (unsigned i = 0; rc == BBFS_OK && i < s.n; i++) {
		if (!s.t[i].next) continue;
		char path[BBG_PATH];
		bbg_manifest m;
		bbg_dir h;
		if (!tx_dir(path, g, s.t[i].tx, "next")) continue;
		bbg_dir_state ds = bbg_open_dir(g, path, &h);
		if (ds == BBG_DIR_FOREIGN) continue;                    /* another game's folder at our name: never counted */
		if (ds == BBG_DIR_UNKNOWN) return BBG_UNKNOWN;
		if (ds == BBG_DIR_ABSENT || load_tx(g, &h, s.t[i].tx, BBG_GEN_UNSETTLED, &m) != BBFS_OK) continue;
		if (m.kind == BBG_KIND_HOLD_RESTORE) snprintf(restore, BBG_PATH, "%s", m.live);
		else if (!ordinary_n++ || strcmp(ordinary, m.live)) snprintf(ordinary, BBG_PATH, "%s", ordinary_n > 1 ? "" : m.live);
		bbg_manifest_free(&m);
	}
	snprintf(local.game_dir, BBG_PATH, "%s", restore[0] ? restore : ordinary_n == 1 ? ordinary : "");
	/* nothing of this owner's in flight and no live name: what recovery would say, without listing again */
	bbg_result r = !s.n && !local.game_dir[0] ? absent_state(&local) : bbg_recover(&local);
	if (r == BBG_HOLD && !local.game_dir[0]) live_from_backups(g, local.game_dir);
	if (r == BBG_OK || r == BBG_HOLD || r == BBG_FOREIGN) snprintf(game_dir_out, BBG_PATH, "%s", local.game_dir);
	return r;
}

/* Read-only: the one committed, verified next generation of this owner (a first move cut before its install). */
bool bbg_committed_next(const bbg_game *g, char out[BBG_PATH])
{
	out[0] = 0;
	tx_scan s = {.g = g};
	if (!g || list_own(g, &s, scan_visit, &s) != BBFS_OK || s.overflow) return false;
	unsigned found = 0;
	for (unsigned i = 0; i < s.n; i++) {
		char path[BBG_PATH];
		bbg_manifest m;
		bbg_dir h;
		if (!s.t[i].next || !tx_dir(path, g, s.t[i].tx, "next")) continue;
		if (bbg_open_dir(g, path, &h) != BBG_DIR_OURS || load_tx(g, &h, s.t[i].tx, BBG_GEN_UNSETTLED, &m) != BBFS_OK)
			return false;
		bbg_manifest_free(&m);
		snprintf(out, BBG_PATH, "%s", path);
		found++;
	}
	if (found != 1) out[0] = 0;
	return found == 1;
}

bbg_result bbg_save_name(const bbg_game *g, char out[BBG_SAVE_NAME])
{
	out[0] = 0;
	if (!g) return BBG_FAILED;
	g_state gs;
	bbg_manifest gman;
	bbg_dir gh;
	bbfs_rc rc = read_g(g, &gs, &gman, &gh);
	if (rc != BBFS_OK) return from_rc(rc);
	if (gs == G_FOREIGN) return BBG_FOREIGN;
	if (gs == G_ABSENT) return BBG_ABSENT;
	snprintf(out, BBG_SAVE_NAME, "%s", gman.save_name);
	bbg_manifest_free(&gman);
	return BBG_OK;
}

/* Read-only: OK when the live folder is settled and nothing is in flight (Continue previews, settings readers). */
bbg_result bbg_peek(const bbg_game *g)
{
	if (!g) return BBG_FAILED;
	tx_scan s = {.g = g};
	bbfs_rc rc = list_own(g, &s, scan_visit, &s);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) return from_rc(rc);
	for (unsigned i = 0; i < s.n; i++) if (s.t[i].next || s.overflow) return BBG_BUSY;
	g_state gs;
	bbg_manifest gman;
	bbg_dir gh;
	if ((rc = read_g(g, &gs, &gman, &gh)) != BBFS_OK) return from_rc(rc);
	bbg_manifest_free(&gman);
	if (gs == G_FOREIGN) return BBG_FOREIGN;
	bool dev = false, slot_busy = false;
	if (gs != G_ABSENT && gs != G_BAD && (rc = has_dev_journal(&gh, &dev, &slot_busy, NULL)) != BBFS_OK) return from_rc(rc);
	if (slot_busy && !g->slot_management) return BBG_BUSY;
	if (dev || gs == G_BAD) return BBG_HOLD;
	if (gs == G_ABSENT) return absent_state(g);
	return gs == G_UNSETTLED || gs == G_TWIN ? BBG_BUSY : settled_state(g, &gh);
}

/* A vacant live name is free for this owner only when nothing else in its system folder refers to it: no entry of
 * that name, and no other owner's transaction whose manifest installs there. A next whose manifest cannot be read
 * may name it: unknown. */
typedef struct { const bbg_game *g; const char *leaf; char (*tx)[64]; unsigned n; bool taken, overflow; } name_scan;
static bool name_visit(const char *name, bool is_dir, void *context)
{
	name_scan *ns = context;
	size_t len = strlen(name);
	if (!strcasecmp(name, ns->leaf)) { ns->taken = true; return true; }
	if (!is_dir || strncmp(name, ".gen-", 5) || len < 5 + 16 + 1 + 16 + 5 || !strncmp(name + 5, ns->g->owner, 16)) return true;
	if (strcmp(name + len - 5, "-next") && strcmp(name + len - 6, "-build")) return true;
	if (ns->n == 4 * MAX_TX || len >= 64) { ns->overflow = true; return true; }
	snprintf(ns->tx[ns->n++], 64, "%s", name);
	return true;
}

/* After recovery's last listing of the system folder collected ns (no extra listing). */
static bbg_result name_free(const bbg_game *g, name_scan *ns_in)
{
	name_scan ns = *ns_in;
	bbfs_rc rc;
	bbg_result r = ns.overflow ? BBG_UNKNOWN : ns.taken ? BBG_TAKEN : BBG_OK;
	for (unsigned i = 0; r == BBG_OK && i < ns.n; i++) {
		char dir[BBG_PATH], live[BBG_PATH];
		bool next = !strcmp(ns.tx[i] + strlen(ns.tx[i]) - 5, "-next");
		if (!bbg_path(dir, g->system_dir, ns.tx[i])) { r = BBG_UNKNOWN; break; }
		rc = bbg_tx_destination(dir, live);                        /* its destination only */
		if (rc == BBFS_OK) {
			if (!strcasecmp(live, g->game_dir)) r = BBG_TAKEN;
		} else if (next || (rc != BBFS_ABSENT && rc != BBFS_BAD)) {
			r = BBG_UNKNOWN;                                  /* it may install there: not provably free */
		}
	}
	return r;
}

typedef struct { tx_scan *s; name_scan *ns; } both_scan;
static bool both_visit(const char *name, bool is_dir, void *context)
{
	both_scan *b = context;
	(void)name_visit(name, is_dir, b->ns);
	return scan_visit(name, is_dir, b->s);
}

/* ns: also collect what the vacant-name rule needs from the same listings (the last one counts). */
static bbg_result recover_ex(const bbg_game *g, name_scan *ns);
/* Recovery may park held folders and install a live name: it checks every name first and then acts, all under the
 * names lock, so no other owner publishes into a name between the check and the act. */
bbg_result bbg_recover(const bbg_game *g)
{
	if (!g || !bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	if (!bbg_names_lock()) return BBG_BUSY;              /* the menu thread, while a move holds the names */
	bbg_result r = recover_ex(g, NULL);
	bbg_names_unlock();
	return r;
}

static bbg_result recover_ex(const bbg_game *g, name_scan *ns)
{
	if (!g || !bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	if (!bbg_ensure_boot()) return BBG_UNKNOWN;
	char dev_gen[BBG_OWNER] = "";
	bool dev_was = false, have_list = false;
	tx_scan s = {.g = g};
	for (unsigned step = 0; step < STEPS; step++) {
		bbfs_rc rc = BBFS_OK;
		/* The system folder is read once per call: each step changes one known name of this owner's (or only names
		 * inside the live folder), so the list is kept; a step with another effect, or a vacancy check, reads it again */
		if (!have_list || ns) {
			s = (tx_scan){.g = g};
			if (ns) { ns->n = 0; ns->taken = ns->overflow = false; }
			both_scan both = {&s, ns};
			rc = ns ? list_own(g, &s, both_visit, &both) : list_own(g, &s, scan_visit, &s);
			if (rc == BBFS_ABSENT) { rc = BBFS_OK; s.n = 0; }
			if (rc != BBFS_OK) return from_rc(rc);
			if (s.overflow) return HOLD_AT();
			have_list = true;
		}
		g_state gs;
		bbg_manifest gman;
		bbg_dir gh;
		if ((rc = read_g(g, &gs, &gman, &gh)) != BBFS_OK) return from_rc(rc);
		if (gs == G_FOREIGN) return BBG_FOREIGN;
		if (gs == G_TWIN) {   /* S was cut after .gen was written: the stale name only renamed aside, nothing freed */
			char label[64];
			snprintf(label, sizeof label, "%.40s-unsettled", gman.gen);
			bbg_manifest_free(&gman);
			bbg_result r = park_fenced(&gh, BBG_GEN_UNSETTLED, g, label);
			if (r != BBG_OK) return r;
			continue;
		}
		bool nexts = false, dev = false, listed = false, slot_busy = false;
		out_scan o;
		for (unsigned i = 0; i < s.n; i++) nexts |= s.t[i].next;
		/* A committed swap is finished first whatever the folder holds, so the folder is searched only without one,
		 * and once per generation in this call: no step writes a journal into it. */
		if (!nexts && gs != G_ABSENT && gs != G_BAD) {
			if (gman.gen[0] && !strcmp(gman.gen, dev_gen)) dev = dev_was;
			else if ((rc = has_dev_journal(&gh, &dev, &slot_busy, &o)) != BBFS_OK) { bbg_manifest_free(&gman); return from_rc(rc); }
			else listed = true;
			snprintf(dev_gen, sizeof dev_gen, "%s", gman.gen);
			dev_was = dev;
		}
		step_out out;
		bbg_result r;
		int gone = TX_SAME;
		if (nexts) r = step_next(g, &s, gs, &gman, &gh, &out, &gone);
		else if (slot_busy && !g->slot_management) { r = BBG_BUSY; out = STEP_DONE; }
		else if (dev) { r = HOLD_AT(); out = STEP_DONE; }          /* H6 */
		else r = step_settle(g, &s, gs, &gman, &gh, &out, listed ? &o : NULL, &gone);
		bbg_manifest_free(&gman);
		if (r != BBG_OK && r != BBG_ABSENT) return r;
		if (out == STEP_DONE) return r;
		if (gone == TX_RELIST) have_list = false;
		else if (gone >= 0 && (unsigned)gone < s.n) s.t[gone] = s.t[--s.n];   /* that name is gone: order is not used */
	}
	return HOLD_AT();
}

/* ---- the swap ------------------------------------------------------------------------------------------------ */
typedef struct {
	const bbg_game *g;
	char tx[BBG_OWNER], build[BBG_PATH], next[BBG_PATH], b[BBG_PATH];
	bbg_dir bh;                 /* the build, made by this swap */
	bbg_manifest in, out;
	bool have_g;
} swap_t;

static void swap_free(swap_t *w)
{
	bbg_manifest_free(&w->in);
	bbg_manifest_free(&w->out);
}

/* The folders every generation of this game has, made in the build (empty or not). */
static bbfs_rc make_shape(const char *build, const bbg_game *g)
{
	for (const char *const *d = g->dirs; d && *d; d++) {
		char full[BBG_PATH];
		bbfs_rc rc = bbg_path(full, build, *d) ? bbg_mkdirs(build, *d) : BBFS_ERR;
		if (rc == BBFS_OK) rc = bbg_mkdir_ok(full);
		if (rc != BBFS_OK) return rc;
	}
	return BBFS_OK;
}

/* The build's folders join the members ("Slot 1/"): the verified shape includes them. */
static bbfs_rc add_dirs(const bbg_dir *build, bbg_inv *inv)
{
	bbg_inv all;
	bbfs_rc rc = bbg_dir_folders(build, &all);   /* the files were verified as they were written: folders only here */
	if (rc != BBFS_OK) return rc;
	for (unsigned i = 0; rc == BBFS_OK && i < all.n; i++) {
		size_t n = strlen(all.m[i].rel);
		if (n && all.m[i].rel[n - 1] == '/' && !bbg_inv_add(inv, all.m[i].rel, 0, 0, 0)) rc = BBFS_ERR;
	}
	bbg_inv_free(&all);
	bbg_inv_sort(inv);
	return rc;
}

static bbg_result write_manifest_fenced(swap_t *w)
{
	char mpath[BBG_PATH];
	if (!bbg_dir_child(&w->bh, BBG_GEN_UNSETTLED, mpath)) return BBG_FAILED;
	bbfs_rc rc = bbg_manifest_write(mpath, &w->in);
	if (rc != BBFS_OK) return from_rc(rc == BBFS_EXISTS ? BBFS_ERR : rc);
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;                     /* P1 ends fenced, even with no G */
}

/* A source that writes the build itself (the mover's verified copies): the manifest is what is in the build. */
static bbg_result build_filled(swap_t *w, const bbg_source *src)
{
	bbg_inv given;   /* what the writers reported, read back from the card (bbg_stage_note) */
	bool reported = src->reports_files && bbg_stage_track(w->build, &given);
	bbg_result r = src->fill(w->build, src->context);
	if (reported) bbg_stage_track(NULL, NULL);
	if (r == BBG_OK && reported && bbg_stage_track_failed()) r = BBG_FAILED;
	if (r != BBG_OK) { if (reported) bbg_inv_free(&given); return r; }
	bbfs_rc rc = reported ? bbg_dir_inventory_given(&w->bh, &given, &w->in.inv) : bbg_dir_inventory(&w->bh, &w->in.inv);
	int receipt = rc == BBFS_OK && reported ?
		bbg_given_control(&given, BBG_RECEIPT, &w->in.rsize, &w->in.rcrc, &w->in.rfnv) : 0;
	if (reported) bbg_inv_free(&given);
	if (rc != BBFS_OK) return from_rc(rc);
	rc = receipt ? BBFS_OK : bbg_dir_hash(&w->bh, BBG_RECEIPT, &w->in.rsize, &w->in.rcrc, &w->in.rfnv);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) return from_rc(rc);
	w->in.has_receipt = rc == BBFS_OK;
	if ((r = write_manifest_fenced(w)) != BBG_OK) return r;
	return src->still_same && !src->still_same(src->context) ? BBG_CHANGED : BBG_OK;
}

/* P1 and P2: every member copied into the build and read back; derived files from the staged bytes; then the source
 * read again whole. */
static bbg_result build(swap_t *w, const bbg_source *src)
{
	bbg_dir_state made = bbg_make_dir(w->build, &w->bh);
	if (made != BBG_DIR_OURS) return made == BBG_DIR_FOREIGN ? BBG_UNKNOWN : BBG_UNKNOWN;   /* the name was taken */
	bbfs_rc rc = make_shape(w->build, w->g);
	if (rc != BBFS_OK) return from_rc(rc);
	if (src->fill) return build_filled(w, src);
	for (unsigned i = 0; i < src->count; i++) {
		bbg_item it;
		memset(&it, 0, sizeof it);
		if (!src->item(i, &it, src->context)) return BBG_FAILED;
		if (!bbg_rel_ok(it.rel) || bbg_is_control(it.rel)) return BBG_FAILED;
		char dst[BBG_PATH];
		uint64_t s; uint32_t c; uint64_t h;
		if (!bbg_dir_child(&w->bh, it.rel, dst)) return BBG_FAILED;
		if ((rc = bbg_mkdirs(w->build, it.rel)) != BBFS_OK) return from_rc(rc);
		if (it.is_dir) {                                       /* a folder of the generation's shape */
			if ((rc = bbg_mkdir_ok(dst)) != BBFS_OK) return from_rc(rc);
			continue;
		}
		rc = bbg_put(dst, it.src, it.data, it.len, &s, &c, &h);
		if (rc == BBFS_BAD && it.src) return BBG_CHANGED;
		if (rc != BBFS_OK) return from_rc(rc == BBFS_EXISTS ? BBFS_ERR : rc);
		if (it.has_expect && (s != it.size || c != it.crc || h != it.fnv)) return BBG_CHANGED;
		if (!bbg_inv_add(&w->in.inv, it.rel, s, c, h)) return BBG_FAILED;
	}
	bbg_inv_sort(&w->in.inv);
	for (unsigned i = 1; i < w->in.inv.n; i++)
		if (!strcmp(w->in.inv.m[i - 1].rel, w->in.inv.m[i].rel)) return BBG_FAILED;
	if ((rc = add_dirs(&w->bh, &w->in.inv)) != BBFS_OK) return from_rc(rc);   /* the folders are part of the shape */
	if (src->receipt) {
		char dst[BBG_PATH];
		if (!bbg_dir_child(&w->bh, BBG_RECEIPT, dst)) return BBG_FAILED;
		rc = bbg_put(dst, NULL, src->receipt, src->receipt_len, &w->in.rsize, &w->in.rcrc, &w->in.rfnv);
		if (rc != BBFS_OK) return from_rc(rc == BBFS_EXISTS ? BBFS_ERR : rc);
		w->in.has_receipt = true;
	}
	bbg_result r = write_manifest_fenced(w);
	if (r != BBG_OK) return r;
	for (unsigned i = 0; i < src->count; i++) {                    /* P2 */
		bbg_item it;
		memset(&it, 0, sizeof it);
		if (!src->item(i, &it, src->context)) return BBG_FAILED;
		if (!it.src || it.is_dir) continue;
		uint64_t s; uint32_t c; uint64_t h;
		rc = bbg_hash(it.src, &s, &c, &h);
		if (rc == BBFS_ABSENT) return BBG_CHANGED;
		if (rc != BBFS_OK) return from_rc(rc);
		const bbg_member *m = NULL;
		for (unsigned k = 0; k < w->in.inv.n && !m; k++) if (!strcmp(w->in.inv.m[k].rel, it.rel)) m = &w->in.inv.m[k];
		if (!m || m->size != s || m->crc != c || m->fnv != h) return BBG_CHANGED;
	}
	return src->still_same && !src->still_same(src->context) ? BBG_CHANGED : BBG_OK;
}

static uint64_t space_needed(const bbg_source *src)
{
	uint64_t n = HEADROOM + src->fill_bytes;
	for (unsigned i = 0; i < src->count; i++) {
		bbg_item it;
		memset(&it, 0, sizeof it);
		if (!src->item(i, &it, src->context)) return UINT64_MAX;
		uint64_t size = it.len;
		if (it.src && bbg_source_size(it.src, &size) != BBFS_OK) return UINT64_MAX;
		n += size + 512;
	}
	return n + src->receipt_len;
}

/* P0: parents of B and Set aside, B's entry reserved, the outgoing inventory taken. */
static bbg_result prepare(swap_t *w, const bbg_source *src, const char *pred)
{
	const bbg_game *g = w->g;
	uint64_t room = g->free_bytes ? g->free_bytes() : bbfs_free_bytes(g->system_dir);
	if (space_needed(src) > room) return BBG_NO_SPACE;
	char hex[BBG_OWNER], parent[BBG_PATH], aside[BBG_PATH];
	bbg_hex64(bbg_new_id(), hex);
	snprintf(w->tx, BBG_OWNER, "%s", hex);
	if (!tx_dir(w->build, g, w->tx, "build") || !tx_dir(w->next, g, w->tx, "next") || !whole_parent(parent, g) ||
	    !bbg_path(aside, g->backup_dir, "Set aside") ||
	    snprintf(w->b, BBG_PATH, "%s/%010lld-%s", parent, bbg_now() % 10000000000ll, w->tx) >= BBG_PATH)
		return BBG_FAILED;
	bbfs_rc rc = bbg_mkdir_group(g->backup_dir);
	if (rc == BBFS_OK) rc = bbg_mkdir_ok(parent);
	if (rc == BBFS_OK) rc = bbg_mkdir_ok(aside);
	if (rc != BBFS_OK) return from_rc(rc);
	snprintf(w->in.owner, BBG_OWNER, "%s", g->owner);
	snprintf(w->in.tx, BBG_OWNER, "%s", w->tx);
	snprintf(w->in.gen, BBG_OWNER, "%s", w->tx);
	w->in.kind = src->kind;
	snprintf(w->in.pred, BBG_OWNER, "%s", pred ? pred : BBG_NONE);
	snprintf(w->in.live, BBG_PATH, "%s", g->game_dir);
	if (pred) {                                                    /* an outgoing generation: reserve B's entry */
		char marker[BBG_PATH];
		if (!placeholder(marker, g, w->tx)) return BBG_FAILED;
		if ((rc = bbg_placeholder(marker, true)) != BBFS_OK) return from_rc(rc);
		snprintf(w->in.backup, BBG_PATH, "%s", w->b);
	}
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
}

/* P3: the outgoing generation's inventory, written into G before it leaves. */
static bbg_result mark_outgoing(swap_t *w, const bbg_manifest *gman, const bbg_dir *gh)
{
	const bbg_game *g = w->g;
	bbg_manifest *o = &w->out;
	snprintf(o->owner, BBG_OWNER, "%s", g->owner);
	snprintf(o->tx, BBG_OWNER, "%s", w->tx);
	snprintf(o->gen, BBG_OWNER, "%s", gman->gen);
	snprintf(o->pred, BBG_OWNER, "%s", BBG_NONE);
	snprintf(o->live, BBG_PATH, "%s", g->game_dir);   /* where a hold's way out puts it back */
	o->kind = gman->kind;
	snprintf(o->save_name, sizeof o->save_name, "%s", gman->save_name);   /* the Whole copy keeps its name */
	bbfs_rc rc = bbg_dir_inventory(gh, &o->inv);
	if (rc != BBFS_OK) return from_rc(rc);
	char mpath[BBG_PATH], name[64];
	rc = bbg_dir_hash(gh, BBG_RECEIPT, &o->rsize, &o->rcrc, &o->rfnv);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) return from_rc(rc);
	o->has_receipt = rc == BBFS_OK;
	snprintf(name, sizeof name, BBG_GEN_OUT "%s", w->tx);
	if (!bbg_dir_child(gh, name, mpath)) return BBG_FAILED;
	if ((rc = bbg_manifest_write(mpath, o)) != BBFS_OK) return from_rc(rc == BBFS_EXISTS ? BBFS_ERR : rc);
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
}

static bbg_result swap_run(const bbg_game *g, const bbg_source *src, bbg_result want, char (*held)[BBG_PATH], unsigned nheld)
{
	if (!g || !src || !bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	/* A first move or a hold-restore may install to a vacant name: the names lock is taken before recovery reads
	 * the system folder, so the name check below sees what every other owner has committed. */
	bool may_vacate = src->kind == BBG_KIND_MOVE || src->kind == BBG_KIND_HOLD_RESTORE;
	name_scan ns = {.g = g};
	const char *leaf = strrchr(g->game_dir, '/');
	ns.leaf = leaf ? leaf + 1 : g->game_dir;
	/* every swap: its recovery and checks run under the names lock, next to its commit */
	if (may_vacate && !(ns.tx = calloc(4 * MAX_TX, sizeof *ns.tx))) return BBG_UNKNOWN;
	if (!bbg_names_lock()) { free(ns.tx); return BBG_BUSY; }   /* the menu thread, while a move holds the names */
	bbg_result r = recover_ex(g, may_vacate ? &ns : NULL);
	if (r != want && !(want == BBG_OK && r == BBG_ABSENT && src->kind == BBG_KIND_MOVE)) {
		{ bbg_names_unlock(); free(ns.tx); }
		return r == BBG_OK ? BBG_FAILED : r;
	}
	swap_t w = {.g = g, .have_g = r == BBG_OK};
	if ((src->kind == BBG_KIND_MOVE) == w.have_g && want == BBG_OK) {
		{ bbg_names_unlock(); free(ns.tx); }
		return BBG_FAILED;
	}
	g_state gs = G_ABSENT;
	bbg_manifest gman;
	bbg_dir gh;
	memset(&gman, 0, sizeof gman);
	memset(&gh, 0, sizeof gh);
	if (w.have_g) {
		bbfs_rc rc = read_g(g, &gs, &gman, &gh);
		if (rc != BBFS_OK) {
			{ bbg_names_unlock(); free(ns.tx); }
			return from_rc(rc);
		}
	}
	/* Installing to a vacant name: checked and committed under the names lock, so two owners never install to one. */
	r = may_vacate && !w.have_g && !ns.taken ? name_free(g, &ns) : BBG_OK;   /* no entry of that name: vacant */
	if (r == BBG_OK) r = prepare(&w, src, want == BBG_OK && w.have_g ? gman.gen : NULL);
	/* the recorded save name, written with the build (fenced with it): the live one's, else the source's, else the
	 * name this game is first published with */
	const char *name = gman.save_name[0] ? gman.save_name : src->save_name && *src->save_name ? src->save_name : g->save_name;
	if (r == BBG_OK && *name && !bbg_save_name_valid(name)) r = BBG_FAILED;
	if (r == BBG_OK) snprintf(w.in.save_name, sizeof w.in.save_name, "%s", name);
	/* a hold restore parks every name it holds after the commit: all of them are checked first, under the lock */
	char (*held_now)[BBG_PATH] = NULL;
	if (r == BBG_OK && src->kind == BBG_KIND_HOLD_RESTORE) {
		tx_scan s = {.g = g};
		bbfs_rc lrc = list_own(g, &s, scan_visit, &s);
		if (lrc == BBFS_ABSENT) { lrc = BBFS_OK; s.n = 0; }       /* the system folder itself is gone: none held */
		held_now = calloc(MAX_TX + 1, sizeof *held_now);
		nheld = 0;
		if (lrc != BBFS_OK || s.overflow || !held_now) r = lrc == BBFS_OK ? BBG_HOLD : from_rc(lrc);
		else {
			snprintf(held_now[nheld++], BBG_PATH, "%s", g->game_dir);
			for (unsigned i = 0; i < s.n; i++)
				if (s.t[i].next && tx_dir(held_now[nheld], g, s.t[i].tx, "next")) nheld++;
			r = held_all_ours(g, held_now, nheld);
			held = held_now;
		}
	}
	if (r == BBG_OK && nheld) {
		w.in.aside = calloc(nheld, sizeof *w.in.aside);
		if (!w.in.aside) r = BBG_FAILED;
		for (unsigned i = 0; r == BBG_OK && i < nheld; i++) snprintf(w.in.aside[w.in.naside++], BBG_PATH, "%s", held[i]);
	}
	BB_TIMING("gen recovered and prepared\n");
	if (r == BBG_OK) r = build(&w, src);
	BB_TIMING("gen build done\n");
	if (r == BBG_OK && w.have_g && want == BBG_OK) r = mark_outgoing(&w, &gman, &gh);
	bbg_manifest_free(&gman);
	if (r == BBG_OK && src->kind == BBG_KIND_MOVE && bbg_stop_requested()) r = BBG_CHANGED;
	if (r == BBG_OK) {                                               /* C: the commit */
		bbfs_rc rc = bbg_dir_rename(&w.bh, NULL, w.next);
		r = rc != BBFS_OK ? from_rc(rc == BBFS_EXISTS ? BBFS_BAD : rc) : bbg_fence() ? BBG_OK : BBG_UNKNOWN;
	} else if (w.bh.state == BBG_DIR_OURS) {
		/* A failure known before the commit was tried: the build holds copies only and is removed now, so a retry on a
		 * nearly full card has its room. A failed or cut rename may have left both names on one set of clusters (FAT):
		 * that build stays for recovery to park. */
		(void)bbg_dir_remove(&w.bh);
	}
	{ bbg_names_unlock(); free(ns.tx); }
	free(held_now);
	swap_free(&w);
	BB_TIMING("gen committed\n");
	bbg_result tidy = bbg_recover(g);                               /* forward after C; parks the build before it */
	BB_TIMING("gen installed and settled\n");
	return r == BBG_OK ? tidy : r;
}

bbg_result bbg_swap(const bbg_game *g, const bbg_source *src)
{
	if (!src || src->kind == BBG_KIND_HOLD_RESTORE) return BBG_FAILED;
	return swap_run(g, src, BBG_OK, NULL, 0);
}

/* ---- whole backups ---------------------------------------------------------------------------------------------- */
typedef struct { char (*names)[64]; unsigned n, cap; bool full; } whole_scan;
static bool whole_visit(const char *name, bool is_dir, void *context)
{
	whole_scan *w = context;
	if (!is_dir || name[0] == '.' || strlen(name) >= 64) return true;
	if (w->n == w->cap) {
		unsigned next = w->cap ? w->cap * 2 : 32;
		char (*nn)[64] = realloc(w->names, (size_t)next * sizeof *nn);
		if (!nn) { w->full = true; return false; }
		w->names = nn;
		w->cap = next;
	}
	snprintf(w->names[w->n++], 64, "%s", name);
	return true;
}

/* The transaction id of a whole backup (its name's tail) and its manifest, owner-bound; wh: it, opened for this
 * owner (another game's, or a damaged one: not this owner's whole backup). */
static bbfs_rc whole_manifest(const bbg_game *g, const char *dir, bbg_dir *wh, bbg_manifest *m)
{
	const char *leaf = strrchr(dir, '/');
	leaf = leaf ? leaf + 1 : dir;
	size_t n = strlen(leaf);
	memset(m, 0, sizeof *m);
	if (n != 27 || leaf[10] != '-') return BBFS_BAD;
	char name[64];
	snprintf(name, sizeof name, BBG_GEN_OUT "%s", leaf + 11);
	bbg_dir_state ds = bbg_open_dir(g, dir, wh);
	if (ds == BBG_DIR_UNKNOWN) return BBFS_ERR;
	if (ds != BBG_DIR_OURS) return BBFS_BAD;
	bbfs_rc rc = bbg_dir_manifest(wh, name, m);
	if (rc == BBFS_ABSENT) return BBFS_BAD;
	if (rc == BBFS_OK && (strcmp(m->owner, g->owner) || strcmp(m->tx, leaf + 11) || !named_ok(g, m))) {
		bbg_manifest_free(m);
		rc = BBFS_BAD;
	}
	return rc;
}

static int whole_cmp(const void *a, const void *b)
{
	const bbg_whole *x = a, *y = b;
	return x->when < y->when ? 1 : x->when > y->when ? -1 : strcmp(y->dir, x->dir);
}

/* Every whole backup of this owner, newest first; the first `max`. */
int bbg_whole_list(const bbg_game *g, bbg_whole *out, int max)
{
	char parent[BBG_PATH];
	whole_scan s = {0};
	if (!g || !out || max <= 0 || !whole_parent(parent, g)) return -1;
	bbfs_rc rc = bbg_list_names(parent, whole_visit, &s);
	if (rc == BBFS_ABSENT) return 0;
	bbg_whole *all = rc == BBFS_OK && !s.full ? calloc(s.n ? s.n : 1, sizeof *all) : NULL;
	int count = all ? 0 : -1;
	for (unsigned i = 0; all && i < s.n; i++) {
		bbg_whole e;
		bbg_manifest m;
		bbg_dir wh;
		bbfs_rc mr = bbg_path(e.dir, parent, s.names[i]) ? whole_manifest(g, e.dir, &wh, &m) : BBFS_ERR;
		if (mr == BBFS_BAD) continue;                         /* not this owner's, or not a whole backup */
		if (mr != BBFS_OK) { count = -1; break; }              /* unreadable: unknown, never "none" */
		e.when = atoll(s.names[i]);
		e.members = m.inv.n;
		bbg_manifest_free(&m);
		all[count++] = e;
	}
	if (all && count >= 0) {
		qsort(all, (size_t)count, sizeof *all, whole_cmp);
		if (count > max) count = max;
		memcpy(out, all, (size_t)count * sizeof *out);
	}
	free(all);
	free(s.names);
	return count;
}

typedef struct { const bbg_dir *wh; const bbg_manifest *m; char path[BBG_PATH]; } whole_src;
static bool whole_item(unsigned index, bbg_item *it, void *context)
{
	whole_src *w = context;
	if (index >= w->m->inv.n) return false;
	const bbg_member *e = &w->m->inv.m[index];
	size_t n = strlen(e->rel);
	if (n && e->rel[n - 1] == '/') {                          /* a folder of its shape */
		snprintf(it->rel, sizeof it->rel, "%.*s", (int)(n - 1), e->rel);
		it->is_dir = true;
		return true;
	}
	if (!bbg_dir_child(w->wh, e->rel, w->path)) return false;   /* used before the next call only */
	it->src = w->path;
	snprintf(it->rel, sizeof it->rel, "%s", e->rel);
	it->has_expect = true;
	it->size = e->size;
	it->crc = e->crc;
	it->fnv = e->fnv;
	return true;
}

/* A restore copies a whole backup (it stays listed) and carries the current receipt: the old location's answer is
 * not undone by putting back an earlier copy. */
static bbg_result restore_from(const bbg_game *g, const char *whole_dir, bool from_hold)
{
	if (!g || !whole_dir || !bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	/* The live folder's state first: another game's folder is never read or parked; a held game whose engine state
	 * is settled (its hold is the receipt's) is restored by a normal swap, which keeps the held files whole in B. */
	bbg_result now = bbg_recover(g);
	if (now != BBG_OK && !(from_hold && now == BBG_HOLD)) return now == BBG_HOLD ? BBG_FAILED : now;
	bbg_manifest m;
	bbg_dir wh, gh;
	bbfs_rc rc = bbg_mkdir_ok(g->system_dir);               /* the system folder deleted outside: made again */
	if (rc != BBFS_OK) return from_rc(rc);
	rc = whole_manifest(g, whole_dir, &wh, &m);
	if (rc != BBFS_OK) return from_rc(rc);
	if (bbg_dir_matches(&wh, &m.inv) != BBFS_OK) { bbg_manifest_free(&m); return BBG_FAILED; }
	char *bytes = NULL;
	size_t len = 0;
	bbg_dir_state live = g->game_dir[0] ? bbg_open_dir(g, g->game_dir, &gh) : BBG_DIR_ABSENT;   /* its owner first */
	if (live == BBG_DIR_FOREIGN || live == BBG_DIR_UNKNOWN) { bbg_manifest_free(&m); return of_state(live); }
	rc = live == BBG_DIR_ABSENT ? BBFS_ABSENT : bbg_dir_slurp(&gh, BBG_RECEIPT, BBG_RECEIPT_MAX, &bytes, &len);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) { bbg_manifest_free(&m); return from_rc(rc); }
	/* the live receipt is carried when it is this game's and whole; else (absent or damaged) the backup's own,
	 * checked the same way; neither: none */
	for (unsigned pass = 0; g->carry_receipt && pass < 2; pass++) {
		void *fit = NULL;
		size_t fit_len = 0;
		if (rc == BBFS_OK && g->carry_receipt(g, bytes, len, &fit, &fit_len)) {
			free(bytes);
			bytes = fit;
			len = fit_len;
			break;
		}
		free(bytes);
		bytes = NULL;
		len = 0;
		rc = pass ? BBFS_ABSENT : bbg_dir_slurp(&wh, BBG_RECEIPT, BBG_RECEIPT_MAX, &bytes, &len);
		if (rc != BBFS_OK && rc != BBFS_ABSENT) { bbg_manifest_free(&m); return from_rc(rc); }
	}
	if (!g->carry_receipt && rc == BBFS_ABSENT)               /* none live: the backup's own receipt */
		rc = bbg_dir_slurp(&wh, BBG_RECEIPT, BBG_RECEIPT_MAX, &bytes, &len);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) { bbg_manifest_free(&m); return from_rc(rc); }
	whole_src ws = {.wh = &wh, .m = &m};
	bbg_source src = {.kind = now == BBG_HOLD ? BBG_KIND_HOLD_RESTORE : BBG_KIND_RESTORE, .count = m.inv.n,
		.item = whole_item, .context = &ws, .receipt = bytes, .receipt_len = len, .save_name = m.save_name};
	bbg_result r;
	if (now == BBG_OK) {
		r = swap_run(g, &src, BBG_OK, NULL, 0);
	} else {
		r = swap_run(g, &src, BBG_HOLD, NULL, 0);       /* its held names are listed and checked under the lock */
	}
	free(bytes);
	bbg_manifest_free(&m);
	return r;
}

bbg_result bbg_restore(const bbg_game *g, const char *whole_dir) { return restore_from(g, whole_dir, false); }
bbg_result bbg_hold_restore(const bbg_game *g, const char *whole_dir) { return restore_from(g, whole_dir, true); }

#endif
