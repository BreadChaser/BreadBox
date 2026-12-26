/* BreadBox Nintendo DS engine public API (portable C11, no SDK headers). GPL-2.0-or-later.
 * Written from GBATEK and ARM architecture manuals (see systems/nds/PROVENANCE.md). */
#ifndef BB_NDS_CORE_H
#define BB_NDS_CORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BB_NDS_SCREEN_W 256
#define BB_NDS_SCREEN_H 192

/* DS input button bitmask (matches nds_stub.h BB_NDS_* values). */
enum {
	BB_NDS_BTN_A      = 1u << 0,
	BB_NDS_BTN_B      = 1u << 1,
	BB_NDS_BTN_SELECT = 1u << 2,
	BB_NDS_BTN_START  = 1u << 3,
	BB_NDS_BTN_RIGHT  = 1u << 4,
	BB_NDS_BTN_LEFT   = 1u << 5,
	BB_NDS_BTN_UP     = 1u << 6,
	BB_NDS_BTN_DOWN   = 1u << 7,
	BB_NDS_BTN_R      = 1u << 8,
	BB_NDS_BTN_L      = 1u << 9,
	BB_NDS_BTN_X      = 1u << 10,
	BB_NDS_BTN_Y      = 1u << 11
};

typedef struct bb_nds bb_nds;

/* Optional streaming reader for cartridges larger than RAM. When read is NULL, rom_data/rom_size are used. */
typedef struct {
	void *ctx;
	size_t (*read)(void *ctx, uint32_t offset, void *dst, size_t len);
	uint32_t size;
} bb_nds_rom_source;

bb_nds *bb_nds_create(void);
void bb_nds_destroy(bb_nds *nds);

/* Load a cartridge image from memory (copied or referenced while owned by caller: caller keeps `rom` alive
 * until destroy or next load) and perform HLE direct boot. Returns false if header is invalid. */
bool bb_nds_load_rom(bb_nds *nds, const uint8_t *rom, uint32_t size);
/* Load a cartridge via a read callback (for large ROMs on 3DS SD card) and perform HLE direct boot. */
bool bb_nds_load_source(bb_nds *nds, const bb_nds_rom_source *src);
void bb_nds_reset(bb_nds *nds);

/* Input state: buttons (BB_NDS_BTN_*), stylus down + 0..255 x 0..191 coordinates. */
void bb_nds_set_input(bb_nds *nds, uint32_t keys, bool touching, unsigned touch_x, unsigned touch_y);

/* Run one complete DS frame (263 scanlines, 560190 master cycles). */
void bb_nds_run_frame(bb_nds *nds);

/* RGB565 framebuffers (256 x 192 each), already routed by POWCNT1 display swap. */
const uint16_t *bb_nds_top_fb(const bb_nds *nds);
const uint16_t *bb_nds_bottom_fb(const bb_nds *nds);

/* Inspection helpers for host tests. */
uint32_t bb_nds_frame_count(const bb_nds *nds);
uint32_t bb_nds_read_main_ram32(const bb_nds *nds, uint32_t offset);
void bb_nds_write_main_ram32(bb_nds *nds, uint32_t offset, uint32_t value);

/* Recompiler & benchmark control (M5). */
typedef struct {
	uint64_t arm9_cycles;
	uint64_t arm7_cycles;
	uint64_t arm9_insns;
	uint64_t arm7_insns;
	uint32_t arm9_blocks;
	uint32_t arm7_blocks;
	uint32_t arm9_flushes;
	uint32_t arm7_flushes;
	uint64_t arm9_fallbacks;
	uint64_t arm7_fallbacks;
} bb_nds_stats;

/* Full machine-state digest for cycle-exact parity verification (host & hardware). */
typedef struct {
	uint32_t cpu9_hash;
	uint32_t cpu7_hash;
	uint32_t sys_hash;
	uint32_t ram_hash;
	uint64_t arm9_cycles;
	uint64_t arm7_cycles;
	uint64_t arm9_insns;
	uint64_t arm7_insns;
	uint64_t master_cycles;
} bb_nds_digest;

bool bb_nds_attach_jit(bb_nds *nds, void *exec_buf, size_t exec_bytes);
void bb_nds_set_jit_enabled(bb_nds *nds, bool enabled);
bool bb_nds_jit_enabled(const bb_nds *nds);
void bb_nds_set_skip_video(bb_nds *nds, bool skip);
void bb_nds_get_stats(const bb_nds *nds, bb_nds_stats *out);
void bb_nds_reset_stats(bb_nds *nds);
void bb_nds_digest_state(const bb_nds *nds, bb_nds_digest *out);

/* Sound (M6) and Save-State / Backup / Cheat / Postcard (M7) public APIs. */
typedef enum {
	BB_NDS_BACKUP_FLASH_256K = 0,
	BB_NDS_BACKUP_EEPROM_512,
	BB_NDS_BACKUP_EEPROM_8K,
	BB_NDS_BACKUP_FRAM_32K,
	BB_NDS_BACKUP_EEPROM_64K,
	BB_NDS_BACKUP_FLASH_512K,
	BB_NDS_BACKUP_FLASH_1M,
	BB_NDS_BACKUP_NONE,
	BB_NDS_BACKUP_EEPROM_128K,
	BB_NDS_BACKUP_FLASH_8M
} bb_nds_backup_type;

size_t bb_nds_audio_read(bb_nds *nds, int16_t *dst_stereo, size_t max_frames);
void bb_nds_audio_clear(bb_nds *nds);
size_t bb_nds_state_size(const bb_nds *nds);
bool bb_nds_state_save(const bb_nds *nds, void *buf, size_t cap, size_t *out_len);
int bb_nds_state_load(bb_nds *nds, const void *buf, size_t len, bool keep_battery);
bool bb_nds_battery_data(bb_nds *nds, void **data, size_t *size);
uint32_t bb_nds_battery_generation(const bb_nds *nds);
typedef bool (*bb_nds_pending_archive_fn)(void *ctx, const void *data, size_t size);

bool bb_nds_backup_set_type(bb_nds *nds, bb_nds_backup_type type);
bb_nds_backup_type bb_nds_backup_get_type(const bb_nds *nds);
bool bb_nds_battery_native_size(size_t bytes);
bool bb_nds_backup_type_for_size(size_t bytes, bb_nds_backup_type *out);
bool bb_nds_backup_adopt_size(bb_nds *nds, size_t bytes);
void bb_nds_backup_commit_size(bb_nds *nds);
bool bb_nds_backup_save_mismatch(const bb_nds *nds);
bool bb_nds_backup_lookup_game_code(const char code[4], bb_nds_backup_type *out);
bool bb_nds_backup_is_protected(const bb_nds *nds);
bool bb_nds_backup_has_pending(const bb_nds *nds);
bool bb_nds_backup_pending_oom(const bb_nds *nds);
uint32_t bb_nds_backup_pending_generation(const bb_nds *nds);
bool bb_nds_backup_pending_data(bb_nds *nds, void **data, size_t *size);
void bb_nds_backup_set_archive_cb(bb_nds *nds, bb_nds_pending_archive_fn fn, void *ctx);
bool bb_nds_backup_commit_pending(bb_nds *nds);
bool bb_nds_backup_replace_committed(bb_nds *nds, const void *data, size_t size);
void bb_nds_backup_discard_pending(bb_nds *nds);
void bb_nds_cheat_write(bb_nds *nds, uint32_t addr, uint32_t val, unsigned size);
bool bb_nds_make_dual_thumbnail(const uint16_t *top_fb, const uint16_t *bot_fb,
                                uint16_t *out_rgb565, unsigned *out_w, unsigned *out_h);

#endif
