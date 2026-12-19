/* LD_PRELOAD-free POSIX file-system call interposer for route-level M1/M2 cuts and I/O error sweeps.
 * Linked with -Wl,--wrap=... so it intercepts both bbfs_posix.c and direct POSIX callers
 * (safefile.c, bb_move*.c, nes_progress.c, gba_saveid.c, sys_gb.c) on paths under sdmc:. */
#ifndef ROUTE_SWEEP_FS_CUT_H
#define ROUTE_SWEEP_FS_CUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

enum {
	FS_PATH_CAP = 512,
	FS_DESC_CAP = 640,
	FS_PREIMG_CAP = 32768,
	FS_MAX_OPEN = 8,
	FS_TEAR_ASIS = 0,
	FS_TEAR_ZERO = 1,
	FS_TEAR_SHORT = 2,
	FS_TEAR_STALE = 3,
	FS_TEARS = 4,
	FS_CUT_EXIT = 42,
	FS_LOG_MAX = 4096
};

typedef enum {
	FS_FAULT_CUT = 0,          /* M1/M2 power-cut mode: _exit(42) on mutating op cut_at */
	FS_FAULT_IO_COUNT,         /* count all sdmc: reads/stats/dirs/writes + log call metadata */
	FS_FAULT_EIO_ONCE,         /* fail call ordinal target_ord once with EIO */
	FS_FAULT_EIO_PERSIST,      /* fail call ordinal target_ord and every later sdmc: call with EIO */
	FS_FAULT_ENOSPC            /* fail write-side call ordinal target_ord with ENOSPC */
} fs_fault_mode;

typedef enum {
	FS_OP_NONE = 0,
	FS_OP_MKDIR,
	FS_OP_CREATE,
	FS_OP_RENAME,
	FS_OP_UNLINK,
	FS_OP_RMDIR
} fs_op_kind;

typedef struct {
	fs_op_kind kind;
	char a[FS_PATH_CAP];
	char b[FS_PATH_CAP];
	bool has_preimg;
	size_t preimg_len;
	unsigned char preimg[FS_PREIMG_CAP];
} fs_dir_op;

typedef struct {
	bool active;
	char path[FS_PATH_CAP];
	bool existed_before;
	bool has_old;
	size_t old_len;
	unsigned char old_bytes[FS_PREIMG_CAP];
} fs_open_snap;

typedef struct {
	unsigned long ord;
	bool is_write;
	bool is_owner_rec;
	bool is_claim;
	bool is_commit_c;
	bool is_r1;
	bool is_r2;
	char op[16];
	char desc[160];
} fs_call_meta;

typedef struct {
	unsigned long cut_ord;
	unsigned long total_ops;
	char call_desc[FS_DESC_CAP];
	unsigned nwin;
	fs_dir_op win[2];
	unsigned nopen;
	fs_open_snap open_files[FS_MAX_OPEN];
	/* I/O error injection telemetry (populated in FS_FAULT_IO_COUNT / EIO / ENOSPC modes). */
	unsigned long io_total_ops;
	bool io_hit;
	bool io_hit_is_write;
	bool io_hit_owner_rec;
	bool io_mutated_after_owner_err;
	char io_hit_desc[FS_DESC_CAP];
	char io_mut_desc[FS_DESC_CAP];
	/* Scenario-maintained progress metadata valid at the moment of the cut. */
	unsigned stage;
	char stage_name[64];
	bool keep_active;
	bool b_settled;
	uint8_t a_versions;   /* bitmask of A versions expected on card */
	uint8_t b_versions;   /* bitmask of B versions expected on card */
	uint8_t a_newest;
	uint8_t b_newest;
} fs_cut_shared;

/* Power-cut mode (existing M1/M2): cut_at==0 counts mutating ops, cut_at>0 _exit(42) before op cut_at. */
void fs_cut_arm(fs_cut_shared *shared, unsigned long cut_at);
/* I/O error injection mode (EIO once, EIO persistent, ENOSPC on writes, or counting all FS calls). */
void fs_ioerr_arm(fs_cut_shared *shared, fs_fault_mode mode, unsigned long target_ord);
/* Optional call-metadata log filled during counting passes (caller owns buffer; NULL disables). */
void fs_cut_set_log(fs_call_meta *buf, unsigned cap, unsigned *len_out);
void fs_cut_disarm(void);
void fs_cut_pause(void);
void fs_cut_resume(void);
void fs_cut_settle(void);
unsigned long fs_cut_count(void);

/* Apply M2 crash transforms (drop_mask in 0..3 over last 2 dir ops, tear_mode in 0..3 over open files)
 * to a copy of the post-cut card directory rooted at card_root (cwd does not need to be card_root). */
bool fs_apply_m2(const char *card_root, const fs_cut_shared *info, unsigned drop_mask, unsigned tear_mode);

/* Raw unwrapped file helpers for the harness itself. */
int fs_raw_open(const char *path, int flags, unsigned mode);
ssize_t fs_raw_write(int fd, const void *buf, size_t n);
int fs_raw_close(int fd);

#endif
