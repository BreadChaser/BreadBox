/* Nintendo DS M7 groundwork: versioned checksummed save states, cartridge SPI backup
 * (EEPROM/Flash), rewind cost support, and cheat RAM write hook. GPL-2.0-or-later. */
#ifndef BB_NDS_STATE_H
#define BB_NDS_STATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BB_NDS_STATE_MAGIC      "BBNDS001"
#define BB_NDS_STATE_VERSION    3u
#define NDS_BACKUP_DEFAULT_SIZE (256u * 1024u)  /* default 256 KiB Flash */
#define NDS_BACKUP_MAX_SIZE     (1024u * 1024u) /* inline storage up to 1 MiB (8 MiB Flash uses ext_data) */
#define NDS_BACKUP_EXT_MAX_SIZE (8u * 1024u * 1024u)

typedef struct {
	uint8_t  data[NDS_BACKUP_MAX_SIZE]; /* authoritative committed battery save (<= 1 MiB) */
	uint8_t *ext_data;                  /* heap buffer used ONLY for > 1 MiB Flash (e.g. 8 MiB) */
	uint8_t *pending;                   /* lazy divergent shadow copy for writes after restore */
	uint32_t size;
	uint32_t generation;
	uint32_t pending_generation;
	uint32_t pending_archived_gen;
	uint8_t  type;           /* bb_nds_backup_type */
	uint8_t  status;         /* bit 1 = WEL (write enable latch) */
	uint8_t  cmd;
	uint8_t  cmd_stage;
	uint32_t cmd_addr;
	uint32_t tx_count;
	uint32_t wr_start;         /* address latched at start of current 0x02/0x0A write */
	uint32_t wr_count;         /* data bytes written in current CS-asserted write */
	bool     cs_active;
	uint8_t  auto_detect;      /* 2=detect protocol+grow, 1=grow upward only, 0=locked */
	uint8_t  loaded_family;    /* 0=none, 1=1B EEPROM, 2=2B EEPROM/FRAM, 3=3B Flash/EEPROM128K */
	bool     loaded_existing;  /* true when an existing .sav was adopted from disk */
	bool     family_confirmed; /* true once guest SPI protocol matched loaded_family */
	bool     save_mismatch;    /* true if guest SPI protocol conflicted with loaded_existing */
	bool     size_committed;   /* false until first write on a fresh game (defers .sav creation) */
	bool     fram_linear;      /* true if a 2-byte chip crossed a 128B page boundary (FRAM) */
	bool     table_matched;    /* true when documented-undetectable table selected chip */
	uint16_t unconf_len;       /* buffered bytes of first unconfirmed write */
	uint8_t  unconf_buf[264];  /* cmd + addr + up to 256 data bytes */
	bool     branch_protected; /* true after rewind/postcard restore when committed save exists */
	bool     pending_dirty;    /* true once restored guest wrote into pending[] */
	bool     pending_oom;      /* true if pending allocation failed (write discarded; data kept) */
	bool   (*on_archive)(void *ctx, const void *data, size_t size);
	void    *archive_ctx;
} nds_backup;

struct bb_nds;

void nds_backup_reset(struct bb_nds *nds, bool clear_data);
void nds_backup_select_for_header(struct bb_nds *nds);
void nds_backup_destroy(struct bb_nds *nds);
bool nds_backup_archive_for_restore(struct bb_nds *nds);
uint8_t nds_backup_spi_transfer(struct bb_nds *nds, uint8_t tx, bool hold_cs);

/* Return codes match BreadBox bb_state_result (0=OK, 1=DAMAGED, 2=PARTLY, 3=OTHER). */
size_t bb_nds_state_size(const struct bb_nds *nds);
bool bb_nds_state_save(const struct bb_nds *nds, void *buf, size_t cap, size_t *out_len);
int bb_nds_state_load(struct bb_nds *nds, const void *buf, size_t len, bool keep_battery);
bool bb_nds_battery_data(struct bb_nds *nds, void **data, size_t *size);
uint32_t bb_nds_battery_generation(const struct bb_nds *nds);
void bb_nds_cheat_write(struct bb_nds *nds, uint32_t addr, uint32_t val, unsigned size);

/* Internal zero-copy payload helpers for single-baseline streaming XOR rewind (nds_rewind.c).
 * Rewind NEVER includes cartridge battery data or backup SPI permissions/transactions. */
typedef struct {
	const void *ptr;
	size_t      bytes;
	bool        skippable; /* true if caller already verified region unchanged since base */
} nds_state_seg;

#define NDS_STATE_MAX_SEGS 20u
size_t nds_state_payload_size(void);
void nds_state_save_payload(const struct bb_nds *nds, void *dst_payload);
bool nds_state_load_payload(struct bb_nds *nds, const void *src_payload, bool keep_battery);
unsigned nds_state_collect_segs(const struct bb_nds *nds, void *regs_scratch, size_t regs_cap,
                                nds_state_seg *segs, const uint32_t *prev_vram_ver,
                                bool prev_gpu3d_active);

#endif
