/* Directory tree copy, recursive removal, deterministic snapshot/diff, and payload codecs. */
#ifndef ROUTE_SWEEP_TREE_UTIL_H
#define ROUTE_SWEEP_TREE_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	SWEEP_PAY_BYTES = 8192,
	SWEEP_SNAP_PATH = 512
};

typedef enum {
	PAY_NONE = 0,
	PAY_PARTIAL,
	PAY_EXACT
} sweep_pay_kind;

typedef struct {
	char rel[SWEEP_SNAP_PATH];
	bool is_dir;
	uint64_t size;
	uint32_t crc;
	uint64_t fnv;
	sweep_pay_kind pay_kind;
	char pay_game;
	uint8_t pay_ver;
} tree_entry;

typedef struct {
	tree_entry *items;
	unsigned count;
	unsigned cap;
} tree_snap;

void sweep_payload_fill(unsigned char *buf, size_t len, char game_tag, uint8_t ver);
sweep_pay_kind sweep_payload_check(const unsigned char *buf, size_t len, char *game_out, uint8_t *ver_out);

bool tree_mkdir_p(const char *path);
bool tree_write_file(const char *path, const void *data, size_t len, bool bump_mtime);
bool tree_read_file(const char *path, unsigned char **out, size_t *len_out);
bool tree_copy(const char *src_dir, const char *dst_dir);
bool tree_rm_under(const char *work_root, const char *dir);

bool tree_snap_take(const char *root_dir, tree_snap *out);
void tree_snap_free(tree_snap *s);
bool tree_snap_equal(const tree_snap *a, const tree_snap *b);
void tree_snap_diff(const tree_snap *before, const tree_snap *after, FILE *out);

#endif
