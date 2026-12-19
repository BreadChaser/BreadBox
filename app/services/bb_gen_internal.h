/* Shared helpers of bb_gen.c, bb_gen_file.c and bb_gen_io.c. */
#pragma once
#include "bb_gen.h"
#include "bbfs.h"

typedef struct { char rel[BBG_REL]; uint64_t size; uint32_t crc; uint64_t fnv; } bbg_member;
typedef struct { bbg_member *m; unsigned n, cap; } bbg_inv;

typedef struct {
	char owner[BBG_OWNER], tx[BBG_OWNER], gen[BBG_OWNER], pred[BBG_OWNER];   /* pred "none": no predecessor */
	char backup[BBG_PATH];                                                    /* expected B, "-" when none */
	char live[BBG_PATH];                                                      /* the live folder it installs to */
	char save_name[BBG_SAVE_NAME];                                            /* "N": the in-game save's name, or "" */
	bbg_kind kind;
	bool has_receipt;
	uint64_t rsize;
	uint32_t rcrc;
	uint64_t rfnv;
	bbg_inv inv;
	char (*aside)[BBG_PATH];   /* hold-restore: the names it parks after the commit */
	unsigned naside;
} bbg_manifest;

#define BBG_GEN ".gen"
#define BBG_GEN_UNSETTLED ".gen.unsettled"
#define BBG_GEN_OUT ".gen-out-"
#define BBG_RECEIPT "moved.id"
#define BBG_NONE "none"

void bbg_inv_free(bbg_inv *v);
bool bbg_inv_add(bbg_inv *v, const char *rel, uint64_t size, uint32_t crc, uint64_t fnv);
void bbg_inv_sort(bbg_inv *v);
bool bbg_rel_ok(const char *rel);
bool bbg_is_control(const char *rel);
/* Directories of a game, a transaction or a backup are read, parked and renamed only through a handle from
 * bbg_open_dir (bb_gen.h): each refuses another game's folder, an absent one and an unreadable one. rel NULL or ""
 * is the folder itself. */
bool bbg_dir_child(const bbg_dir *d, const char *rel, char out[BBG_PATH]);
bbfs_rc bbg_dir_manifest(const bbg_dir *d, const char *name, bbg_manifest *m);
bbfs_rc bbg_dir_inventory(const bbg_dir *d, bbg_inv *out);
bbfs_rc bbg_dir_inventory_given(const bbg_dir *d, const bbg_inv *given, bbg_inv *out);   /* names listed, no file read */
int bbg_given_control(const bbg_inv *given, const char *rel, uint64_t *size, uint32_t *crc, uint64_t *fnv);
bool bbg_stage_track(const char *root, bbg_inv *inv);   /* NULL root: stop; false: another build is tracked */
bool bbg_stage_track_failed(void);
bbfs_rc bbg_dir_folders(const bbg_dir *d, bbg_inv *out);   /* the folders only ("Slot 1/"), no file read */
bbfs_rc bbg_dir_matches(const bbg_dir *d, const bbg_inv *expect);
bbfs_rc bbg_dir_hash(const bbg_dir *d, const char *rel, uint64_t *size, uint32_t *crc, uint64_t *fnv);
bbfs_rc bbg_dir_slurp(const bbg_dir *d, const char *rel, size_t cap, char **out, size_t *len);
bbfs_rc bbg_dir_list(const bbg_dir *d, const char *sub, bool (*visit)(const char *, bool, void *), void *context);
bbfs_rc bbg_dir_stat(const bbg_dir *d, const char *rel, bool *is_dir);
bbfs_rc bbg_dir_park(const bbg_dir *d, const char *rel, const char *backup_dir, const char *label);
bool bbg_stop_requested(void);
bbfs_rc bbg_dir_remove(const bbg_dir *d);   /* an uncommitted build of this owner: removed with what is in it */
bbfs_rc bbg_dir_rename(const bbg_dir *d, const char *rel, const char *to);            /* no-clobber */
bbfs_rc bbg_dir_rename_child(const bbg_dir *d, const char *from_rel, const char *to_rel);
bbg_dir_state bbg_make_dir(const char *path, bbg_dir *out);
/* A folder inside a checked folder: it takes the parent's answer (absent if missing, damaged if not a folder). */
bbg_dir_state bbg_dir_sub(const bbg_dir *parent, const char *rel, bbg_dir *out);   /* a new folder (a build): ours, or refused */
bbfs_rc bbg_list_names(const char *container, bool (*visit)(const char *, bool, void *), void *context);
enum { BBG_NAME_UNKNOWN, BBG_NAME_ADDED_DIR, BBG_NAME_ADDED_FILE, BBG_NAME_REMOVED };
void bbg_set_name_hook(void (*hook)(const char *path, int what),
	bool (*source)(const char *dir, bool (*visit)(const char *, bool, void *), void *context, bbfs_rc *rc));
bbfs_rc bbg_tx_destination(const char *tx_dir, char live[BBG_PATH]);
bbfs_rc bbg_placeholder(const char *path, bool make);
bbfs_rc bbg_source_size(const char *path, uint64_t *size);

void bbg_hash_mem(const void *data, size_t len, uint32_t *crc, uint64_t *fnv);
bbfs_rc bbg_hash(const char *path, uint64_t *size, uint32_t *crc, uint64_t *fnv);
bbfs_rc bbg_put(const char *dst, const char *src, const void *data, size_t len,
	uint64_t *size, uint32_t *crc, uint64_t *fnv);
bbfs_rc bbg_mkdir_ok(const char *path);
bbfs_rc bbg_mkdir_group(const char *group);
bbfs_rc bbg_mkdirs(const char *root, const char *rel);
bool bbg_names_lock(void);
void bbg_names_unlock(void);
bool bbg_names_held(void);
bool bbg_path(char out[BBG_PATH], const char *a, const char *b);

void bbg_manifest_free(bbg_manifest *m);
bbfs_rc bbg_manifest_write(const char *path, const bbg_manifest *m);

void bbg_hex64(uint64_t v, char out[BBG_OWNER]);
uint64_t bbg_new_id(void);
long long bbg_now(void);
bool bbg_ensure_boot(void);
