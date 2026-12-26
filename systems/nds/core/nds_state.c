/* Nintendo DS M7 groundwork: cartridge SPI backup (Flash/EEPROM), atomic checksummed
 * save-state serialization, zero-copy streaming segments for rewind, and SMC-safe cheat
 * RAM patching. GPL-2.0-or-later. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "nds_internal.h"

/* ---- Cartridge SPI Backup (GBATEK: DS Cartridge Backup EEPROM / FRAM / Flash) ---- */
static uint32_t backup_type_size(bb_nds_backup_type t)
{
	switch (t) {
	case BB_NDS_BACKUP_NONE:        return 0u;
	case BB_NDS_BACKUP_EEPROM_512:  return 512u;
	case BB_NDS_BACKUP_EEPROM_8K:   return 8u * 1024u;
	case BB_NDS_BACKUP_FRAM_32K:    return 32u * 1024u;
	case BB_NDS_BACKUP_EEPROM_64K:  return 64u * 1024u;
	case BB_NDS_BACKUP_EEPROM_128K: return 128u * 1024u;
	case BB_NDS_BACKUP_FLASH_256K:  return 256u * 1024u;
	case BB_NDS_BACKUP_FLASH_512K:  return 512u * 1024u;
	case BB_NDS_BACKUP_FLASH_1M:    return 1024u * 1024u;
	case BB_NDS_BACKUP_FLASH_8M:    return 8u * 1024u * 1024u;
	default:                        return NDS_BACKUP_DEFAULT_SIZE;
	}
}

static uint8_t *backup_buf(nds_backup *b) { return b->ext_data ? b->ext_data : b->data; }
static const uint8_t *backup_cbuf(const nds_backup *b) { return b->ext_data ? b->ext_data : b->data; }

static unsigned backup_addr_bytes(const nds_backup *b)
{
	switch ((bb_nds_backup_type)b->type) {
	case BB_NDS_BACKUP_EEPROM_512: return 1u;
	case BB_NDS_BACKUP_EEPROM_8K:
	case BB_NDS_BACKUP_FRAM_32K:
	case BB_NDS_BACKUP_EEPROM_64K: return 2u;
	default:                       return 3u;
	}
}

static uint32_t backup_page_mask(const nds_backup *b)
{
	if (b->fram_linear) return 0u;
	switch ((bb_nds_backup_type)b->type) {
	case BB_NDS_BACKUP_EEPROM_512:  return 0x0Fu;  /* 16-byte page */
	case BB_NDS_BACKUP_EEPROM_8K:   return 0x1Fu;  /* 32-byte page */
	case BB_NDS_BACKUP_FRAM_32K:    return 0u;     /* linear byte-writable FRAM (no page wrap) */
	case BB_NDS_BACKUP_EEPROM_64K:  return 0x7Fu;  /* 128-byte page */
	default:                        return 0xFFu;  /* 256-byte EEPROM 128K / Flash page */
	}
}

static uint8_t backup_family_of(bb_nds_backup_type t)
{
	switch (t) {
	case BB_NDS_BACKUP_EEPROM_512: return 1u;
	case BB_NDS_BACKUP_EEPROM_8K:
	case BB_NDS_BACKUP_FRAM_32K:
	case BB_NDS_BACKUP_EEPROM_64K: return 2u;
	case BB_NDS_BACKUP_NONE:       return 0u;
	default:                       return 3u;
	}
}

static bool backup_is_growable(bb_nds_backup_type t)
{
	return t == BB_NDS_BACKUP_EEPROM_8K || t == BB_NDS_BACKUP_FRAM_32K
	    || t == BB_NDS_BACKUP_FLASH_256K || t == BB_NDS_BACKUP_FLASH_512K;
}

static bool backup_is_flash(const nds_backup *b)
{
	return b->type == BB_NDS_BACKUP_FLASH_256K
	    || b->type == BB_NDS_BACKUP_FLASH_512K
	    || b->type == BB_NDS_BACKUP_FLASH_1M
	    || b->type == BB_NDS_BACKUP_FLASH_8M;
}

static bool backup_ensure_storage(nds_backup *b, uint32_t new_size, bool fill_ff, uint32_t preserve)
{
	if (new_size > NDS_BACKUP_MAX_SIZE) {
		uint8_t *ext = malloc(new_size);
		if (!ext) return false;
		uint32_t keep = preserve < b->size ? preserve : b->size;
		if (keep > new_size) keep = new_size;
		if (keep > 0u) memcpy(ext, backup_cbuf(b), keep);
		if (fill_ff && new_size > keep) memset(ext + keep, 0xFF, new_size - keep);
		free(b->ext_data);
		b->ext_data = ext;
		return true;
	}
	uint32_t keep = preserve < b->size ? preserve : b->size;
	if (keep > new_size) keep = new_size;
	if (b->ext_data) {
		if (keep > 0u) memcpy(b->data, b->ext_data, keep);
		free(b->ext_data);
		b->ext_data = NULL;
	}
	if (fill_ff && new_size > keep)
		memset(b->data + keep, 0xFF, new_size - keep);
	return true;
}

static void backup_reset_spi_idle(nds_backup *b)
{
	b->status &= (uint8_t)~0x02u; /* clear WEL: never restore stale write permission! */
	b->cmd = 0;
	b->cmd_stage = 0;
	b->cmd_addr = 0;
	b->tx_count = 0;
	b->wr_start = 0;
	b->wr_count = 0;
	b->unconf_len = 0;
	b->cs_active = false;
}

static bool backup_has_committed_data(const nds_backup *b)
{
	if (b->size == 0u) return false;
	if (b->generation > 0u) return true;
	const uint8_t *buf = backup_cbuf(b);
	for (uint32_t i = 0; i < b->size; i++)
		if (buf[i] != 0xFFu) return true;
	return false;
}

static void backup_clear_pending(nds_backup *b)
{
	free(b->pending);
	b->pending = NULL;
	b->pending_dirty = false;
	b->pending_oom = false;
	b->pending_archived_gen = 0u;
}

bool nds_backup_archive_for_restore(bb_nds *nds)
{
	if (!nds) return false;
	nds_backup *b = &nds->backup;
	if (!b->pending_dirty || !b->pending) return true;
	if (b->pending_archived_gen != 0u && b->pending_archived_gen == b->pending_generation)
		return true;
	if (!b->on_archive) return true;
	if (!b->on_archive(b->archive_ctx, b->pending, b->size))
		return false; /* Keep pending copy & live state intact when neither destination succeeded! */
	b->pending_archived_gen = b->pending_generation;
	return true;
}

static uint8_t *backup_write_target(nds_backup *b, bool *is_committed)
{
	if (!b->branch_protected) {
		*is_committed = true;
		return backup_buf(b);
	}
	*is_committed = false;
	if (!b->pending) {
		b->pending = malloc(b->size);
		if (!b->pending) {
			b->pending_oom = true;
			return NULL; /* OOM-safe: discard write, never touch committed data */
		}
		memcpy(b->pending, backup_cbuf(b), b->size);
	}
	return b->pending;
}

void nds_backup_destroy(bb_nds *nds)
{
	if (!nds) return;
	backup_clear_pending(&nds->backup);
	free(nds->backup.ext_data);
	nds->backup.ext_data = NULL;
}

void nds_backup_reset(bb_nds *nds, bool clear_data)
{
	nds_backup *b = &nds->backup;
	backup_clear_pending(b);
	b->branch_protected = false;
	if (clear_data) {
		free(b->ext_data);
		b->ext_data = NULL;
		memset(b->data, 0xFF, sizeof(b->data));
		b->type = (uint8_t)BB_NDS_BACKUP_FLASH_256K;
		b->size = backup_type_size((bb_nds_backup_type)b->type);
		b->generation = 0;
		b->auto_detect = 2u;
		b->loaded_family = 0u;
		b->loaded_existing = false;
		b->family_confirmed = false;
		b->save_mismatch = false;
		b->size_committed = true;
		b->fram_linear = false;
		b->table_matched = false;
	} else if (b->type != BB_NDS_BACKUP_NONE && (b->size == 0u || b->size > NDS_BACKUP_EXT_MAX_SIZE)) {
		free(b->ext_data);
		b->ext_data = NULL;
		b->type = (uint8_t)BB_NDS_BACKUP_FLASH_256K;
		b->size = backup_type_size((bb_nds_backup_type)b->type);
	}
	b->status = 0;
	backup_reset_spi_idle(b);
}

/* Minimal GBATEK-documented table ONLY for backup chips that SPI protocol commands cannot
 * distinguish reliably before the first write / JEDEC ID check (see systems/nds/PROVENANCE.md):
 *   - C2S: 128 KiB EEPROM (3-byte address sharing 0x02/0x03 with Flash without erase/RDID).
 *   - VAA: 8 MiB Flash (MX25L6445EZNI-10G, exceeds inline 1 MiB storage, JEDEC ID 0x17).
 * All other cartridges (512B/8K/64K EEPROM, 32K FRAM, 256K/512K/1M Flash) are detected
 * strictly from the SPI commands, page-write bursts, and address ranges the game issues. */
bool bb_nds_backup_lookup_game_code(const char code[4], bb_nds_backup_type *out)
{
	if (!code) return false;
	static const struct { char prefix[4]; uint8_t type; } gbatek[] = {
		{ "C2S", BB_NDS_BACKUP_EEPROM_128K }, /* GBATEK: Explorers of Sky (128K 3-byte EEPROM) */
		{ "VAA", BB_NDS_BACKUP_FLASH_8M    }, /* GBATEK: Art Academy TWL-VAAV (8M Flash, MX25L6445EZNI-10G) */
	};
	for (unsigned i = 0; i < sizeof(gbatek) / sizeof(gbatek[0]); i++) {
		if (memcmp(code, gbatek[i].prefix, 3u) == 0) {
			if (out) *out = (bb_nds_backup_type)gbatek[i].type;
			return true;
		}
	}
	return false;
}

void nds_backup_select_for_header(bb_nds *nds)
{
	if (!nds) return;
	bb_nds_backup_type t = BB_NDS_BACKUP_FLASH_256K;
	if (bb_nds_backup_lookup_game_code((const char *)(nds->header_copy + 0x0Cu), &t)) {
		if (bb_nds_backup_set_type(nds, t)) {
			nds->backup.table_matched = true;
			return;
		}
	}
	nds_backup_reset(nds, true);
	/* Defer fixing the on-disk .sav size until the game actually writes (unless an existing file is loaded). */
	nds->backup.size_committed = false;
}

bool bb_nds_backup_set_type(bb_nds *nds, bb_nds_backup_type type)
{
	if (!nds || (unsigned)type > (unsigned)BB_NDS_BACKUP_FLASH_8M) return false;
	nds_backup *b = &nds->backup;
	uint32_t new_size = backup_type_size(type);
	if (!backup_ensure_storage(b, new_size, true, 0u)) return false;
	backup_clear_pending(b);
	b->branch_protected = false;
	b->auto_detect = 0u;
	b->loaded_family = 0u;
	b->loaded_existing = false;
	b->family_confirmed = false;
	b->save_mismatch = false;
	b->size_committed = true;
	b->fram_linear = (type == BB_NDS_BACKUP_FRAM_32K);
	b->table_matched = false;
	b->type = (uint8_t)type;
	b->size = new_size;
	b->generation = 0u;
	b->status = 0;
	backup_reset_spi_idle(b);
	return true;
}

bb_nds_backup_type bb_nds_backup_get_type(const bb_nds *nds)
{
	return nds ? (bb_nds_backup_type)nds->backup.type : BB_NDS_BACKUP_FLASH_256K;
}

bool bb_nds_backup_type_for_size(size_t bytes, bb_nds_backup_type *out)
{
	bb_nds_backup_type t;
	switch (bytes) {
	case 512u:     t = BB_NDS_BACKUP_EEPROM_512;  break;
	case 8192u:    t = BB_NDS_BACKUP_EEPROM_8K;   break;
	case 32768u:   t = BB_NDS_BACKUP_FRAM_32K;    break;
	case 65536u:   t = BB_NDS_BACKUP_EEPROM_64K;  break;
	case 131072u:  t = BB_NDS_BACKUP_EEPROM_128K; break;
	case 262144u:  t = BB_NDS_BACKUP_FLASH_256K;  break;
	case 524288u:  t = BB_NDS_BACKUP_FLASH_512K;  break;
	case 1048576u: t = BB_NDS_BACKUP_FLASH_1M;    break;
	case 8388608u: t = BB_NDS_BACKUP_FLASH_8M;    break;
	default:       return false;
	}
	if (out) *out = t;
	return true;
}

bool bb_nds_battery_native_size(size_t bytes)
{
	return bb_nds_backup_type_for_size(bytes, NULL);
}

bool bb_nds_backup_adopt_size(bb_nds *nds, size_t bytes)
{
	bb_nds_backup_type t;
	if (!nds || !bb_nds_backup_type_for_size(bytes, &t)) return false;
	nds_backup *b = &nds->backup;
	/* If the minimal GBATEK-documented table already identified this cartridge's chip
	 * (C2S 128K EEPROM or VAA 8M Flash) and the file on disk does not match its size,
	 * refuse to adopt it so bb_save_begin raises SAFE_DAMAGED before frame 0! */
	if (b->table_matched && b->size != bytes) {
		b->size_committed = true;
		return true;
	}
	if (b->size != bytes) {
		if (!backup_ensure_storage(b, (uint32_t)bytes, true, b->size)) return false;
		backup_clear_pending(b);
		b->branch_protected = false;
		b->type = (uint8_t)t;
		b->size = (uint32_t)bytes;
	}
	b->auto_detect = backup_is_growable((bb_nds_backup_type)b->type) ? 1u : 0u;
	b->loaded_existing = true;
	b->loaded_family = backup_family_of((bb_nds_backup_type)b->type);
	b->family_confirmed = false;
	b->save_mismatch = false;
	b->size_committed = true;
	b->fram_linear = (b->type == BB_NDS_BACKUP_FRAM_32K);
	backup_reset_spi_idle(b);
	return true;
}

void bb_nds_backup_commit_size(bb_nds *nds)
{
	if (nds) nds->backup.size_committed = true;
}

bool bb_nds_backup_save_mismatch(const bb_nds *nds)
{
	return nds && nds->backup.save_mismatch;
}

bool bb_nds_backup_is_protected(const bb_nds *nds)
{
	return nds && nds->backup.branch_protected;
}

bool bb_nds_backup_has_pending(const bb_nds *nds)
{
	return nds && nds->backup.pending_dirty && nds->backup.pending != NULL;
}

bool bb_nds_backup_pending_oom(const bb_nds *nds)
{
	return nds && nds->backup.pending_oom;
}

uint32_t bb_nds_backup_pending_generation(const bb_nds *nds)
{
	return nds ? nds->backup.pending_generation : 0u;
}

bool bb_nds_backup_pending_data(bb_nds *nds, void **data, size_t *size)
{
	if (!nds || !data || !size || !nds->backup.pending_dirty || !nds->backup.pending)
		return false;
	*data = nds->backup.pending;
	*size = nds->backup.size;
	return true;
}

void bb_nds_backup_set_archive_cb(bb_nds *nds, bb_nds_pending_archive_fn fn, void *ctx)
{
	if (!nds) return;
	nds->backup.on_archive = fn;
	nds->backup.archive_ctx = ctx;
}

bool bb_nds_backup_commit_pending(bb_nds *nds)
{
	if (!nds) return false;
	nds_backup *b = &nds->backup;
	if (b->pending_dirty && b->pending) {
		memcpy(backup_buf(b), b->pending, b->size);
		b->generation++;
	}
	backup_clear_pending(b);
	b->branch_protected = false;
	return true;
}

bool bb_nds_backup_replace_committed(bb_nds *nds, const void *data, size_t size)
{
	bb_nds_backup_type t;
	if (!nds || !data || !bb_nds_backup_type_for_size(size, &t)) return false;
	nds_backup *b = &nds->backup;
	if (size != b->size) {
		if (!backup_ensure_storage(b, (uint32_t)size, false, 0u)) return false;
		b->type = (uint8_t)t;
		b->size = (uint32_t)size;
	}
	memcpy(backup_buf(b), data, size);
	b->generation++;
	b->auto_detect = backup_is_growable((bb_nds_backup_type)b->type) ? 1u : 0u;
	b->size_committed = true;
	b->save_mismatch = false;
	backup_clear_pending(b);
	b->branch_protected = false;
	backup_reset_spi_idle(b);
	return true;
}

void bb_nds_backup_discard_pending(bb_nds *nds)
{
	if (!nds) return;
	backup_clear_pending(&nds->backup);
}

static void backup_grow_to(nds_backup *b, bb_nds_backup_type new_type)
{
	uint32_t new_size = backup_type_size(new_type);
	if (new_size <= b->size || new_size > NDS_BACKUP_MAX_SIZE) return; /* grow only, never shrink */
	uint32_t old_size = b->size;
	if (b->pending) {
		uint8_t *np = realloc(b->pending, new_size);
		if (!np) { b->pending_oom = true; return; }
		memset(np + old_size, 0xFF, new_size - old_size);
		b->pending = np;
	}
	memset(backup_buf(b) + old_size, 0xFF, new_size - old_size);
	b->type = (uint8_t)new_type;
	b->size = new_size;
	if (new_type == BB_NDS_BACKUP_FRAM_32K) b->fram_linear = true;
}

static void backup_maybe_grow(nds_backup *b)
{
	if (b->auto_detect == 0u || (b->auto_detect == 2u && b->generation == 0u) || b->save_mismatch)
		return;
	if (b->loaded_existing && !b->family_confirmed) return;
	if (backup_is_flash(b)) {
		if (b->cmd_addr >= 0x80000u && b->size < 1024u * 1024u)
			backup_grow_to(b, BB_NDS_BACKUP_FLASH_1M);
		else if (b->cmd_addr >= 0x40000u && b->size < 512u * 1024u)
			backup_grow_to(b, BB_NDS_BACKUP_FLASH_512K);
	} else if (backup_family_of((bb_nds_backup_type)b->type) == 2u) {
		if (b->cmd_addr >= 0x8000u && b->size < 64u * 1024u)
			backup_grow_to(b, BB_NDS_BACKUP_EEPROM_64K);
		else if (b->cmd_addr >= 0x2000u && b->size < 32u * 1024u)
			backup_grow_to(b, b->fram_linear ? BB_NDS_BACKUP_FRAM_32K : BB_NDS_BACKUP_EEPROM_64K);
	}
}

/* Classify a completed SPI transfer's address-width protocol family:
 *   0 = ambiguous / status-only (0x05/0x06/0x04/0x01, or 0x03 len=5 which is 2B+2data or 3B+1data)
 *   1 = 1-byte EEPROM (512B): 0x0B, 0x03/0x02 len=3, 0x03 len>=6 && len%4==2, 0x0A len=3 or (len<=18 && len%4==2)
 *   2 = 2-byte EEPROM/FRAM (8K/32K/64K): 0x03/0x02 len=4 or (len>=7 && len%4==3)
 *   3 = 3-byte Flash (256K..1M): 0x9F/0xDB/0xD8, 0x0A len>18 or (len>=8 && len%4==0), 0x03/0x02 len>=8 && len%4==0 */
static uint8_t backup_classify_tx(const nds_backup *b, uint8_t c, uint32_t n)
{
	if (c == 0x9Fu || c == 0xDBu || c == 0xD8u) return 3u;
	if (c == 0x0Bu) return (n >= 3u) ? 1u : 0u;
	if (c == 0x0Au) {
		if (n > 18u || (n >= 8u && (n & 3u) == 0u)) return 3u;
		if (n == 3u || (n <= 18u && (n & 3u) == 2u)) return 1u;
		if (n == 5u && (!b->loaded_existing || b->loaded_family == 3u)) return 3u;
		if (b->loaded_existing && b->loaded_family == 2u && n >= 3u) return 3u; /* 2B EEPROM never uses 0x0A */
		return 0u;
	}
	if (c == 0x03u || c == 0x02u) {
		if (n == 3u || (c == 0x03u && n >= 6u && (n & 3u) == 2u)
		    || (c == 0x02u && n >= 6u && n <= 18u && (n & 3u) == 2u)) return 1u;
		if (n == 4u || (n >= 7u && (n & 3u) == 3u)) return 2u;
		if (n >= 8u && (n & 3u) == 0u) return 3u;
	}
	return 0u;
}

static void backup_apply_write_byte(nds_backup *b, uint8_t eff_cmd, uint8_t tx)
{
	if (b->save_mismatch || !(b->status & 0x02u)) return;
	bool is_flash = backup_is_flash(b);
	if (!is_flash && b->auto_detect == 1u && backup_family_of((bb_nds_backup_type)b->type) == 2u
	    && (!b->loaded_existing || b->family_confirmed)) {
		if (b->wr_count == 0u) {
			b->wr_start = b->cmd_addr;
		} else {
			uint32_t next_a = b->wr_start + b->wr_count;
			if (((b->wr_start ^ next_a) & ~127u) != 0u) {
				b->fram_linear = true;
				if (b->size < 32u * 1024u) backup_grow_to(b, BB_NDS_BACKUP_FRAM_32K);
				b->cmd_addr = next_a;
			} else if (((b->wr_start ^ next_a) & ~31u) != 0u && b->type == BB_NDS_BACKUP_EEPROM_8K) {
				backup_grow_to(b, BB_NDS_BACKUP_EEPROM_64K);
				b->cmd_addr = next_a;
			}
		}
	}
	backup_maybe_grow(b);
	uint32_t off = b->cmd_addr & (b->size - 1u);
	bool is_committed = true;
	uint8_t *dst = backup_write_target(b, &is_committed);
	if (dst) {
		uint8_t nv = (is_flash && eff_cmd == 0x02u) ? (uint8_t)(dst[off] & tx) : tx;
		if (dst[off] != nv) {
			dst[off] = nv;
			if (is_committed) { b->generation++; b->size_committed = true; }
			else { b->pending_dirty = true; b->pending_generation++; }
		}
	}
	b->wr_count++;
	uint32_t pm = backup_page_mask(b);
	if (pm != 0u)
		b->cmd_addr = (b->cmd_addr & ~pm) | ((b->cmd_addr + 1u) & pm);
	else
		b->cmd_addr++;
}

static void backup_exec_erase(nds_backup *b, uint8_t eff_cmd)
{
	if (b->save_mismatch || !backup_is_flash(b) || !(b->status & 0x02u)) return;
	backup_maybe_grow(b);
	uint32_t elen = (eff_cmd == 0xDBu) ? 256u : 65536u;
	uint32_t base = (b->cmd_addr & ~(elen - 1u)) & (b->size - 1u);
	bool is_committed = true;
	uint8_t *dst = backup_write_target(b, &is_committed);
	if (!dst) return;
	bool changed = false;
	for (uint32_t i = 0; i < elen && base + i < b->size; i++) {
		if (dst[base + i] != 0xFFu) {
			dst[base + i] = 0xFFu;
			changed = true;
		}
	}
	if (changed) {
		if (is_committed) { b->generation++; b->size_committed = true; }
		else { b->pending_dirty = true; b->pending_generation++; }
	}
}

static void backup_replay_unconf(nds_backup *b)
{
	if (b->unconf_len < 2u || b->save_mismatch) return;
	uint8_t c = b->unconf_buf[0];
	bool is_e512 = (b->type == BB_NDS_BACKUP_EEPROM_512);
	unsigned ab = backup_addr_bytes(b);
	uint8_t eff = c;
	if (is_e512 && eff == 0x0Bu) eff = 0x03u;
	if (is_e512 && eff == 0x0Au) eff = 0x02u;
	if (b->unconf_len <= ab) return;
	b->cmd_addr = (is_e512 && (c == 0x0Au || c == 0x0Bu)) ? 0x100u : 0u;
	for (unsigned i = 1u; i <= ab; i++)
		b->cmd_addr = is_e512 ? ((b->cmd_addr & 0x100u) | b->unconf_buf[i])
		                      : ((b->cmd_addr << 8) | b->unconf_buf[i]);
	b->wr_count = 0;
	if (eff == 0xDBu || eff == 0xD8u) {
		backup_exec_erase(b, eff);
	} else if (eff == 0x02u || eff == 0x0Au) {
		for (unsigned i = ab + 1u; i < b->unconf_len; i++)
			backup_apply_write_byte(b, eff, b->unconf_buf[i]);
	}
}

static void backup_on_cs_end(nds_backup *b, uint8_t c)
{
	uint8_t obs = backup_classify_tx(b, c, b->tx_count);
	if (b->loaded_existing && !b->family_confirmed && !b->save_mismatch) {
		if (obs != 0u && obs != b->loaded_family) {
			b->save_mismatch = true;
			b->unconf_len = 0;
			return;
		}
		if (obs == b->loaded_family) {
			b->family_confirmed = true;
			if (b->unconf_len > 0u) backup_replay_unconf(b);
		}
		b->unconf_len = 0;
		return;
	}
	if (b->auto_detect == 2u && b->generation == 0u && !b->branch_protected) {
		if (obs == 1u) {
			b->type = (uint8_t)BB_NDS_BACKUP_EEPROM_512;
			b->size = 512u;
			b->auto_detect = 0u;
		} else if (obs == 2u) {
			b->type = (uint8_t)BB_NDS_BACKUP_EEPROM_8K;
			b->size = 8u * 1024u;
			b->auto_detect = 1u; /* grow 8K -> 32K FRAM / 64K EEPROM on burst or addr */
		} else if (obs == 3u) {
			b->auto_detect = 1u; /* Flash confirmed; grow 256K -> 512K -> 1M */
		}
	}
	if (b->unconf_len > 0u) {
		backup_replay_unconf(b);
		b->unconf_len = 0;
	}
}

uint8_t nds_backup_spi_transfer(bb_nds *nds, uint8_t tx, bool hold_cs)
{
	nds_backup *b = &nds->backup;
	if (b->type == BB_NDS_BACKUP_NONE || b->size == 0u) {
		if (!hold_cs) backup_reset_spi_idle(b);
		return 0xFFu;
	}
	uint8_t rx = 0xFFu;
	unsigned abytes = backup_addr_bytes(b);
	bool is_flash = backup_is_flash(b);
	bool is_e512 = (b->type == BB_NDS_BACKUP_EEPROM_512);
	bool defer_wr = (b->loaded_existing && !b->family_confirmed)
	             || (b->auto_detect == 2u && b->generation == 0u && !b->branch_protected);

	if (!b->cs_active) {
		b->cs_active = true;
		b->cmd = tx;
		b->cmd_stage = 1u;
		b->cmd_addr = 0;
		b->tx_count = 1u;
		b->wr_start = 0;
		b->wr_count = 0;
		b->unconf_len = 0;
		if (defer_wr && (tx == 0x02u || tx == 0x0Au || tx == 0xDBu || tx == 0xD8u))
			b->unconf_buf[b->unconf_len++] = tx;
		if (is_e512 && (tx == 0x0Bu || tx == 0x0Au))
			b->cmd_addr = 0x100u;
		if (tx == 0x06u) b->status |= 0x02u;       /* WREN */
		else if (tx == 0x04u) b->status &= ~0x02u; /* WRDI */
	} else {
		b->tx_count++;
		uint8_t eff_cmd = b->cmd;
		if (is_e512 && eff_cmd == 0x0Bu) eff_cmd = 0x03u;
		if (is_e512 && eff_cmd == 0x0Au) eff_cmd = 0x02u;
		if (b->unconf_len > 0u && b->unconf_len < sizeof(b->unconf_buf))
			b->unconf_buf[b->unconf_len++] = tx;

		switch (eff_cmd) {
		case 0x05u: rx = b->status; break;
		case 0x01u:
			if (b->status & 0x02u)
				b->status = (uint8_t)((b->status & 0x03u) | (tx & 0x8Cu));
			break;
		case 0x9Fu:
			if (is_flash) {
				uint8_t cap_id = (b->type == BB_NDS_BACKUP_FLASH_8M) ? 0x17u
				               : (b->type == BB_NDS_BACKUP_FLASH_1M) ? 0x14u
				               : (b->type == BB_NDS_BACKUP_FLASH_512K ? 0x13u : 0x12u);
				rx = (b->cmd_stage == 1u) ? 0x20u : (b->cmd_stage == 2u ? 0x40u : cap_id);
				if (b->cmd_stage < 4u) b->cmd_stage++;
			}
			break;
		case 0x03u:
		case 0x0Bu:
			if (b->cmd_stage <= abytes) {
				b->cmd_addr = is_e512 ? ((b->cmd_addr & 0x100u) | tx) : ((b->cmd_addr << 8) | tx);
				b->cmd_stage++;
			} else if (eff_cmd == 0x0Bu && is_flash && b->cmd_stage == abytes + 1u) {
				b->cmd_stage++;
				rx = 0x00u;
			} else {
				backup_maybe_grow(b);
				uint32_t off = b->cmd_addr & (b->size - 1u);
				const uint8_t *src = (b->pending_dirty && b->pending) ? b->pending : backup_cbuf(b);
				rx = src[off];
				b->cmd_addr++;
			}
			break;
		case 0x02u:
		case 0x0Au:
			if (b->unconf_len > 0u) break;
			if (b->cmd_stage <= abytes) {
				b->cmd_addr = is_e512 ? ((b->cmd_addr & 0x100u) | tx) : ((b->cmd_addr << 8) | tx);
				b->cmd_stage++;
			} else {
				backup_apply_write_byte(b, eff_cmd, tx);
			}
			break;
		case 0xDBu:
		case 0xD8u:
			if (b->unconf_len > 0u) break;
			if (is_flash && b->cmd_stage <= 3u) {
				b->cmd_addr = (b->cmd_addr << 8) | tx;
				b->cmd_stage++;
				if (b->cmd_stage == 4u) backup_exec_erase(b, eff_cmd);
			}
			break;
		default: break;
		}
	}
	if (!hold_cs) {
		uint8_t c = b->cmd;
		backup_on_cs_end(b, c);
		if (c == 0x01u || c == 0x02u || c == 0x0Au || c == 0xDBu || c == 0xD8u)
			b->status &= ~0x02u;
		b->cs_active = false;
		b->cmd_stage = 0;
		b->tx_count = 0;
		b->wr_count = 0;
		b->unconf_len = 0;
	}
	return rx;
}

/* ---- Versioned, Checksummed Full Machine-State Serialization --------------- */
typedef struct {
	char     magic[8];
	uint32_t version;
	uint32_t payload_bytes;
	uint32_t checksum;
	uint32_t reserved;
} nds_state_hdr;

typedef struct {
	uint32_t r[16], cpsr, spsr[5];
	uint32_t usr_r8_12[5], fiq_r8_12[5], bank_r13_14[6][2];
	uint32_t vector_base;
	uint64_t cycles, instructions;
	uint8_t  flags; /* bit0=irq_line, bit1=fiq_line, bit2=halted, bit3=branched, bit4=yield_req */
	uint8_t  pad[3];
} nds_cpu_snap;

typedef struct {
	uint32_t dispcnt;
	uint16_t bgcnt[4], bghofs[4], bgvofs[4];
	int16_t  bgpa[2], bgpb[2], bgpc[2], bgpd[2];
	int32_t  bgx[2], bgy[2], ref_x[2], ref_y[2], ref_x_mos[2], ref_y_mos[2];
	uint16_t winh[2], winv[2], winin, winout, mosaic, bldcnt, bldalpha, bldy, master_bright;
	uint16_t pad;
} nds_ppu_snap;

typedef struct {
	nds_spu_ch  ch[NDS_SPU_CHANNELS];
	nds_spu_cap cap[NDS_SPU_CAPTURES];
	uint16_t    soundcnt, soundbias;
	uint32_t    sample_acc;
	int32_t     last_mix_l, last_mix_r;
} nds_spu_snap;

typedef struct {
	nds_cpu_snap  arm9, arm7;
	nds_cp15      cp15;
	uint8_t       wramcnt, postflg[2], capture_active;
	uint16_t      exmemcnt, powcnt1, powcnt2, dispstat[2], vcount, rcnt;
	uint16_t      keyinput, keycnt[2], extkeyin;
	uint32_t      dispcapcnt;
	uint32_t      ime[2], ie[2], if_reg[2];
	uint32_t      touch_x, touch_y;
	uint8_t       touching, pad1[3];
	nds_timer     timer[2][4];
	nds_dma_ch    dma[2][4];
	nds_ipc       ipc;
	nds_cart      cart;
	nds_spi       spi;
	nds_rtc       rtc;
	nds_math      math;
	nds_ppu_snap  ppu[2];
	nds_spu_snap  spu;
	nds_intr_wait intr_wait[2];
	uint64_t      master_cycles;
	uint32_t      frame_count, a9_debt, a7_debt;
	uint16_t      sched_line, sched_line_cyc;
	uint8_t       sched_phase, has_gpu3d;
	uint8_t       vram_cnt[VRAM_BANK_COUNT];
	uint8_t       pad_vram[1];
} nds_state_regs;

typedef struct {
	nds_state_regs regs;
	/* Contiguous bulk memory (4-byte aligned for fast streaming XOR-RLE rewind deltas).
	 * Cartridge backup memory is intentionally EXCLUDED from rewind payloads so battery
	 * saves and their SPI write-enable latch NEVER travel back in time! */
	uint8_t        main_ram[NDS_MAIN_RAM_SIZE];
	uint8_t        vram_data[NDS_VRAM_TOTAL_SIZE];
	uint8_t        arm7_wram[NDS_ARM7_WRAM_SIZE];
	uint8_t        swram[NDS_SWRAM_SIZE];
	uint8_t        itcm[NDS_ITCM_SIZE];
	uint8_t        dtcm[NDS_DTCM_SIZE];
	uint8_t        palette[NDS_PALETTE_SIZE];
	uint8_t        oam[NDS_OAM_SIZE];
	uint8_t        gpu3d[NDS_G3D_SERIAL_BYTES];
} nds_state_payload;

_Static_assert((sizeof(nds_state_regs) & 3u) == 0u, "nds_state_regs must be 4-byte aligned");
_Static_assert((NDS_G3D_SERIAL_BYTES & 3u) == 0u, "nds_gpu3d serial prefix must be 4-byte aligned");
_Static_assert((sizeof(nds_state_payload) & 3u) == 0u, "nds_state_payload must be 4-byte aligned");

static uint32_t state_fnv32(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static void save_cpu(const bb_arm *c, nds_cpu_snap *s)
{
	memcpy(s->r, c->r, sizeof(s->r));
	s->cpsr = c->cpsr;
	memcpy(s->spsr, c->spsr, sizeof(s->spsr));
	memcpy(s->usr_r8_12, c->usr_r8_12, sizeof(s->usr_r8_12));
	memcpy(s->fiq_r8_12, c->fiq_r8_12, sizeof(s->fiq_r8_12));
	memcpy(s->bank_r13_14, c->bank_r13_14, sizeof(s->bank_r13_14));
	s->vector_base = c->vector_base;
	s->cycles = c->cycles;
	s->instructions = c->instructions;
	s->flags = (uint8_t)((c->irq_line ? 1u : 0u) | (c->fiq_line ? 2u : 0u)
	                     | (c->halted ? 4u : 0u) | (c->branched ? 8u : 0u)
	                     | (c->yield_req ? 16u : 0u));
	memset(s->pad, 0, sizeof(s->pad));
}

static void load_cpu(bb_arm *c, const nds_cpu_snap *s)
{
	memcpy(c->r, s->r, sizeof(c->r));
	c->cpsr = s->cpsr;
	memcpy(c->spsr, s->spsr, sizeof(c->spsr));
	memcpy(c->usr_r8_12, s->usr_r8_12, sizeof(c->usr_r8_12));
	memcpy(c->fiq_r8_12, s->fiq_r8_12, sizeof(c->fiq_r8_12));
	memcpy(c->bank_r13_14, s->bank_r13_14, sizeof(c->bank_r13_14));
	c->vector_base = s->vector_base;
	c->cycles = s->cycles;
	c->instructions = s->instructions;
	c->irq_line = (s->flags & 1u) != 0;
	c->fiq_line = (s->flags & 2u) != 0;
	c->halted = (s->flags & 4u) != 0;
	c->branched = (s->flags & 8u) != 0;
	c->yield_req = (s->flags & 16u) != 0;
}

static void fill_regs(const bb_nds *nds, nds_state_regs *r)
{
	if (nds->timer_pending_m || nds->spu.pending_m || nds->rtc_pending_m) {
		bb_nds *m = (bb_nds *)nds;
		nds_timers_flush(m);
		nds_spu_flush(m);
		nds_rtc_flush(m);
	}
	memset(r, 0, sizeof(*r));
	save_cpu(&nds->arm9, &r->arm9);
	save_cpu(&nds->arm7, &r->arm7);
	r->cp15 = nds->cp15;
	r->wramcnt = nds->wramcnt;
	r->postflg[0] = nds->postflg[0]; r->postflg[1] = nds->postflg[1];
	r->capture_active = nds->capture_active ? 1u : 0u;
	r->exmemcnt = nds->exmemcnt;
	r->powcnt1 = nds->powcnt1; r->powcnt2 = nds->powcnt2;
	r->dispstat[0] = nds->dispstat[0]; r->dispstat[1] = nds->dispstat[1];
	r->vcount = nds->vcount; r->rcnt = nds->rcnt;
	r->keyinput = nds->keyinput; r->extkeyin = nds->extkeyin;
	r->keycnt[0] = nds->keycnt[0]; r->keycnt[1] = nds->keycnt[1];
	r->dispcapcnt = nds->dispcapcnt;
	memcpy(r->ime, nds->ime, sizeof(r->ime));
	memcpy(r->ie, nds->ie, sizeof(r->ie));
	memcpy(r->if_reg, nds->if_reg, sizeof(r->if_reg));
	r->touching = nds->touching ? 1u : 0u;
	r->touch_x = nds->touch_x; r->touch_y = nds->touch_y;
	memcpy(r->timer, nds->timer, sizeof(r->timer));
	memcpy(r->dma, nds->dma, sizeof(r->dma));
	r->ipc = nds->ipc; r->cart = nds->cart; r->spi = nds->spi; r->rtc = nds->rtc; r->math = nds->math;
	for (unsigned e = 0; e < 2u; e++) {
		const nds_ppu_engine *pe = &nds->ppu[e];
		nds_ppu_snap *ps = &r->ppu[e];
		ps->dispcnt = pe->dispcnt;
		memcpy(ps->bgcnt, pe->bgcnt, sizeof(ps->bgcnt));
		memcpy(ps->bghofs, pe->bghofs, sizeof(ps->bghofs));
		memcpy(ps->bgvofs, pe->bgvofs, sizeof(ps->bgvofs));
		memcpy(ps->bgpa, pe->bgpa, sizeof(ps->bgpa));
		memcpy(ps->bgpb, pe->bgpb, sizeof(ps->bgpb));
		memcpy(ps->bgpc, pe->bgpc, sizeof(ps->bgpc));
		memcpy(ps->bgpd, pe->bgpd, sizeof(ps->bgpd));
		memcpy(ps->bgx, pe->bgx, sizeof(ps->bgx));
		memcpy(ps->bgy, pe->bgy, sizeof(ps->bgy));
		memcpy(ps->ref_x, pe->ref_x, sizeof(ps->ref_x));
		memcpy(ps->ref_y, pe->ref_y, sizeof(ps->ref_y));
		memcpy(ps->ref_x_mos, pe->ref_x_mos, sizeof(ps->ref_x_mos));
		memcpy(ps->ref_y_mos, pe->ref_y_mos, sizeof(ps->ref_y_mos));
		memcpy(ps->winh, pe->winh, sizeof(ps->winh));
		memcpy(ps->winv, pe->winv, sizeof(ps->winv));
		ps->winin = pe->winin; ps->winout = pe->winout; ps->mosaic = pe->mosaic;
		ps->bldcnt = pe->bldcnt; ps->bldalpha = pe->bldalpha; ps->bldy = pe->bldy;
		ps->master_bright = pe->master_bright;
	}
	memcpy(r->spu.ch, nds->spu.ch, sizeof(r->spu.ch));
	memcpy(r->spu.cap, nds->spu.cap, sizeof(r->spu.cap));
	r->spu.soundcnt = nds->spu.soundcnt; r->spu.soundbias = nds->spu.soundbias;
	r->spu.sample_acc = nds->spu.sample_acc;
	r->spu.last_mix_l = nds->spu.last_mix_l; r->spu.last_mix_r = nds->spu.last_mix_r;
	memcpy(r->intr_wait, nds->intr_wait, sizeof(r->intr_wait));
	r->master_cycles = nds->master_cycles;
	r->frame_count = nds->frame_count;
	r->a9_debt = nds->a9_debt; r->a7_debt = nds->a7_debt;
	r->sched_line = nds->sched_line;
	r->sched_line_cyc = nds->sched_line_cyc;
	r->sched_phase = nds->sched_phase;
	r->has_gpu3d = (nds->gpu3d != NULL) ? 1u : 0u;
	memcpy(r->vram_cnt, nds->vram.cnt, sizeof(r->vram_cnt));
}

static void apply_regs(bb_nds *nds, const nds_state_regs *r)
{
	load_cpu(&nds->arm9, &r->arm9);
	load_cpu(&nds->arm7, &r->arm7);
	nds->cp15 = r->cp15;
	nds->wramcnt = r->wramcnt;
	nds->postflg[0] = r->postflg[0]; nds->postflg[1] = r->postflg[1];
	nds->capture_active = r->capture_active != 0;
	nds->exmemcnt = r->exmemcnt;
	nds->powcnt1 = r->powcnt1; nds->powcnt2 = r->powcnt2;
	nds->dispstat[0] = r->dispstat[0]; nds->dispstat[1] = r->dispstat[1];
	nds->vcount = r->vcount; nds->rcnt = r->rcnt;
	nds->keyinput = r->keyinput; nds->extkeyin = r->extkeyin;
	nds->keycnt[0] = r->keycnt[0]; nds->keycnt[1] = r->keycnt[1];
	nds->dispcapcnt = r->dispcapcnt;
	memcpy(nds->ime, r->ime, sizeof(nds->ime));
	memcpy(nds->ie, r->ie, sizeof(nds->ie));
	memcpy(nds->if_reg, r->if_reg, sizeof(nds->if_reg));
	nds->touching = r->touching != 0;
	nds->touch_x = r->touch_x; nds->touch_y = r->touch_y;
	memcpy(nds->timer, r->timer, sizeof(nds->timer));
	memcpy(nds->dma, r->dma, sizeof(nds->dma));
	nds->ipc = r->ipc; nds->cart = r->cart; nds->spi = r->spi; nds->rtc = r->rtc; nds->math = r->math;
	for (unsigned e = 0; e < 2u; e++) {
		nds_ppu_engine *pe = &nds->ppu[e];
		const nds_ppu_snap *ps = &r->ppu[e];
		pe->dispcnt = ps->dispcnt;
		memcpy(pe->bgcnt, ps->bgcnt, sizeof(pe->bgcnt));
		memcpy(pe->bghofs, ps->bghofs, sizeof(pe->bghofs));
		memcpy(pe->bgvofs, ps->bgvofs, sizeof(pe->bgvofs));
		memcpy(pe->bgpa, ps->bgpa, sizeof(pe->bgpa));
		memcpy(pe->bgpb, ps->bgpb, sizeof(pe->bgpb));
		memcpy(pe->bgpc, ps->bgpc, sizeof(pe->bgpc));
		memcpy(pe->bgpd, ps->bgpd, sizeof(pe->bgpd));
		memcpy(pe->bgx, ps->bgx, sizeof(pe->bgx));
		memcpy(pe->bgy, ps->bgy, sizeof(pe->bgy));
		memcpy(pe->ref_x, ps->ref_x, sizeof(pe->ref_x));
		memcpy(pe->ref_y, ps->ref_y, sizeof(pe->ref_y));
		memcpy(pe->ref_x_mos, ps->ref_x_mos, sizeof(pe->ref_x_mos));
		memcpy(pe->ref_y_mos, ps->ref_y_mos, sizeof(pe->ref_y_mos));
		memcpy(pe->winh, ps->winh, sizeof(pe->winh));
		memcpy(pe->winv, ps->winv, sizeof(pe->winv));
		pe->winin = ps->winin; pe->winout = ps->winout; pe->mosaic = ps->mosaic;
		pe->bldcnt = ps->bldcnt; pe->bldalpha = ps->bldalpha; pe->bldy = ps->bldy;
		pe->master_bright = ps->master_bright;
	}
	nds->ppu_ver[0]++;
	nds->ppu_ver[1]++;
	memcpy(nds->spu.ch, r->spu.ch, sizeof(nds->spu.ch));
	memcpy(nds->spu.cap, r->spu.cap, sizeof(nds->spu.cap));
	nds->spu.soundcnt = r->spu.soundcnt; nds->spu.soundbias = r->spu.soundbias;
	nds->spu.sample_acc = r->spu.sample_acc;
	nds->spu.last_mix_l = r->spu.last_mix_l; nds->spu.last_mix_r = r->spu.last_mix_r;
	nds->spu.pending_m = 0u;
	nds_spu_clear_ring(nds);
	nds_spu_sync_state(nds);
	memcpy(nds->intr_wait, r->intr_wait, sizeof(nds->intr_wait));
	nds->master_cycles = r->master_cycles;
	nds->frame_count = r->frame_count;
	nds->a9_debt = r->a9_debt; nds->a7_debt = r->a7_debt;
	nds->sched_line = (r->sched_line < NDS_SCANLINES_TOTAL) ? r->sched_line : 0u;
	nds->sched_line_cyc = (r->sched_line_cyc < NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK)
	                    ? r->sched_line_cyc : 0u;
	nds->sched_phase = (r->sched_phase <= 2u) ? r->sched_phase : 0u;
	nds->running_cpu = 2u; nds->in_arm9_step = false;
	nds->spec_fail_streak = 0u; nds->spec_backoff = 0u;
	nds->spec_slice = 64u;
	nds->timer_pending_m = 0u;
	nds->rtc_pending_m = 0u;
	nds_timers_recompute(nds);
	/* SAVE SAFETY RULE: Never restore stale backup SPI write-enable (WEL) or mid-transfer
	 * state on rewind or postcard load, AND protect any newer committed battery save from
	 * being silently overwritten by writes originating from restored RAM (e.g. a staged old
	 * save buffer). Caller (nds_state_load_payload) already verified durability via
	 * nds_backup_archive_for_restore before mutating live state. */
	backup_clear_pending(&nds->backup);
	backup_reset_spi_idle(&nds->backup);
	nds->backup.branch_protected = backup_has_committed_data(&nds->backup);
}

size_t nds_state_payload_size(void) { return sizeof(nds_state_payload); }

void nds_state_save_payload(const bb_nds *nds, void *dst_payload)
{
	uint8_t *dst = (uint8_t *)dst_payload;
	nds_state_regs r;
	fill_regs(nds, &r);
	memcpy(dst + offsetof(nds_state_payload, regs), &r, sizeof(r));
	memcpy(dst + offsetof(nds_state_payload, main_ram), nds->main_ram, sizeof(nds->main_ram));
	memcpy(dst + offsetof(nds_state_payload, vram_data), nds->vram.data, sizeof(nds->vram.data));
	memcpy(dst + offsetof(nds_state_payload, arm7_wram), nds->arm7_wram, sizeof(nds->arm7_wram));
	memcpy(dst + offsetof(nds_state_payload, swram), nds->swram, sizeof(nds->swram));
	memcpy(dst + offsetof(nds_state_payload, itcm), nds->itcm, sizeof(nds->itcm));
	memcpy(dst + offsetof(nds_state_payload, dtcm), nds->dtcm, sizeof(nds->dtcm));
	memcpy(dst + offsetof(nds_state_payload, palette), nds->palette, sizeof(nds->palette));
	memcpy(dst + offsetof(nds_state_payload, oam), nds->oam, sizeof(nds->oam));
	if (nds->gpu3d) {
		if (nds->gpu3d_hw_ready && nds->gpu3d_materialize_sw) {
			bb_nds *m = (bb_nds *)nds;
			m->gpu3d_materialize_sw(m, m->gpu3d);
			m->gpu3d_hw_ready = false;
		}
		memcpy(dst + offsetof(nds_state_payload, gpu3d), nds->gpu3d, NDS_G3D_SERIAL_BYTES);
	} else {
		memset(dst + offsetof(nds_state_payload, gpu3d), 0, NDS_G3D_SERIAL_BYTES);
	}
}

bool nds_state_load_payload(bb_nds *nds, const void *src_payload, bool keep_battery)
{
	(void)keep_battery; /* battery data is outside nds_state_payload and never touched here */
	/* First ensure any unsaved post-restore progress is durably archived BEFORE mutating state. */
	if (!nds_backup_archive_for_restore(nds))
		return false;
	const uint8_t *src = (const uint8_t *)src_payload;
	nds_state_regs r;
	memcpy(&r, src + offsetof(nds_state_payload, regs), sizeof(r));
	if (r.has_gpu3d) {
		if (!nds_gpu3d_load_state(nds, src + offsetof(nds_state_payload, gpu3d), NDS_G3D_SERIAL_BYTES))
			return false;
	} else {
		nds_gpu3d_destroy(nds);
	}
	apply_regs(nds, &r);
	memcpy(nds->main_ram, src + offsetof(nds_state_payload, main_ram), sizeof(nds->main_ram));
	memset(nds->rw_dirty_main, 1, sizeof(nds->rw_dirty_main));
	memcpy(nds->vram.data, src + offsetof(nds_state_payload, vram_data), sizeof(nds->vram.data));
	for (unsigned b = 0; b < VRAM_BANK_COUNT; b++) {
		nds_vram_write_cnt(&nds->vram, b, r.vram_cnt[b]);
		nds->vram.bank_ver[b]++;
	}
	memcpy(nds->arm7_wram, src + offsetof(nds_state_payload, arm7_wram), sizeof(nds->arm7_wram));
	memcpy(nds->swram, src + offsetof(nds_state_payload, swram), sizeof(nds->swram));
	memcpy(nds->itcm, src + offsetof(nds_state_payload, itcm), sizeof(nds->itcm));
	memcpy(nds->dtcm, src + offsetof(nds_state_payload, dtcm), sizeof(nds->dtcm));
	memcpy(nds->palette, src + offsetof(nds_state_payload, palette), sizeof(nds->palette));
	memcpy(nds->oam, src + offsetof(nds_state_payload, oam), sizeof(nds->oam));
	nds->pal_ver[0]++; nds->pal_ver[1]++;
	nds->oam_ver[0]++; nds->oam_ver[1]++;
	nds_jit_on_reset(nds);
	nds_jit_on_cp15_change(nds);
	nds_jit_on_wramcnt_change(nds);
	return true;
}

unsigned nds_state_collect_segs(const bb_nds *nds, void *regs_scratch, size_t regs_cap,
                                nds_state_seg *segs, const uint32_t *prev_vram_ver,
                                bool prev_gpu3d_active)
{
	assert(regs_cap >= sizeof(nds_state_regs));
	fill_regs(nds, (nds_state_regs *)regs_scratch);
	static const uint32_t vbank_sz[VRAM_BANK_COUNT] = {
		128u*1024u, 128u*1024u, 128u*1024u, 128u*1024u,
		 64u*1024u,  16u*1024u,  16u*1024u,  32u*1024u, 16u*1024u
	};
	unsigned n = 0;
	segs[n++] = (nds_state_seg){ regs_scratch, sizeof(nds_state_regs), false };
	segs[n++] = (nds_state_seg){ nds->main_ram, sizeof(nds->main_ram), false };
	uint32_t voff = 0;
	for (unsigned b = 0; b < VRAM_BANK_COUNT; b++) {
		bool unchanged = prev_vram_ver && (prev_vram_ver[b] == nds->vram.bank_ver[b]);
		segs[n++] = (nds_state_seg){ nds->vram.data + voff, vbank_sz[b], unchanged };
		voff += vbank_sz[b];
	}
	segs[n++] = (nds_state_seg){ nds->arm7_wram, sizeof(nds->arm7_wram), false };
	segs[n++] = (nds_state_seg){ nds->swram, sizeof(nds->swram), false };
	segs[n++] = (nds_state_seg){ nds->itcm, sizeof(nds->itcm), false };
	segs[n++] = (nds_state_seg){ nds->dtcm, sizeof(nds->dtcm), false };
	segs[n++] = (nds_state_seg){ nds->palette, sizeof(nds->palette), false };
	segs[n++] = (nds_state_seg){ nds->oam, sizeof(nds->oam), false };
	if (!nds->gpu3d && !prev_gpu3d_active)
		segs[n++] = (nds_state_seg){ NULL, NDS_G3D_SERIAL_BYTES, true };
	else
		segs[n++] = (nds_state_seg){ nds->gpu3d, NDS_G3D_SERIAL_BYTES, false };
	assert(n <= NDS_STATE_MAX_SEGS);
	return n;
}

size_t bb_nds_state_size(const bb_nds *nds)
{
	(void)nds;
	return sizeof(nds_state_hdr) + sizeof(nds_state_payload);
}

bool bb_nds_state_save(const bb_nds *nds, void *buf, size_t cap, size_t *out_len)
{
	size_t need = bb_nds_state_size(nds);
	if (!nds || !buf || cap < need) return false;
	nds_state_hdr hdr;
	uint8_t *payload = (uint8_t *)buf + sizeof(nds_state_hdr);
	nds_state_save_payload(nds, payload);
	memcpy(hdr.magic, BB_NDS_STATE_MAGIC, 8u);
	hdr.version = BB_NDS_STATE_VERSION;
	hdr.payload_bytes = (uint32_t)sizeof(nds_state_payload);
	hdr.checksum = state_fnv32(payload, sizeof(nds_state_payload));
	hdr.reserved = 0;
	memcpy(buf, &hdr, sizeof(hdr));
	if (out_len) *out_len = need;
	return true;
}

int bb_nds_state_load(bb_nds *nds, const void *buf, size_t len, bool keep_battery)
{
	if (!nds || !buf || len < sizeof(nds_state_hdr)) return 1; /* BB_STATE_DAMAGED */
	nds_state_hdr hdr;
	memcpy(&hdr, buf, sizeof(hdr));
	if (memcmp(hdr.magic, BB_NDS_STATE_MAGIC, 8u) != 0) return 3; /* BB_STATE_OTHER */
	if (hdr.version != BB_NDS_STATE_VERSION || hdr.payload_bytes != sizeof(nds_state_payload))
		return 1;
	if (len < sizeof(nds_state_hdr) + sizeof(nds_state_payload)) return 1;
	const uint8_t *payload = (const uint8_t *)buf + sizeof(nds_state_hdr);
	if (state_fnv32(payload, sizeof(nds_state_payload)) != hdr.checksum) return 1;
	if (!nds_state_load_payload(nds, payload, keep_battery)) return 1;
	return 0; /* BB_STATE_OK */
}

bool bb_nds_battery_data(bb_nds *nds, void **data, size_t *size)
{
	if (!nds || !data || !size) return false;
	if (nds->backup.type == BB_NDS_BACKUP_NONE || nds->backup.size == 0u || !nds->backup.size_committed) {
		*data = NULL;
		*size = 0u;
		return false;
	}
	*data = backup_buf(&nds->backup);
	*size = nds->backup.size;
	return true;
}

uint32_t bb_nds_battery_generation(const bb_nds *nds)
{
	return nds ? nds->backup.generation : 0u;
}

void bb_nds_cheat_write(bb_nds *nds, uint32_t addr, uint32_t val, unsigned size)
{
	if (!nds) return;
	if (size == 1u) nds_arm9_write8(nds, addr, (uint8_t)val);
	else if (size == 2u) nds_arm9_write16(nds, addr, (uint16_t)val);
	else nds_arm9_write32(nds, addr, val);
}

/* Pack BOTH DS screens (256x192 top + 256x192 bottom) into one 128x192 RGB565 postcard
 * thumbnail (2x2 box-filter per screen, stacked top-over-bottom, fits BB_THUMB_MAX_W/H). */
static void downsample_2x2_rgb565(const uint16_t *src, uint16_t *dst)
{
	for (unsigned y = 0; y < BB_NDS_SCREEN_H / 2u; y++) {
		const uint16_t *r0 = src + (y * 2u) * BB_NDS_SCREEN_W;
		const uint16_t *r1 = r0 + BB_NDS_SCREEN_W;
		uint16_t *out = dst + y * (BB_NDS_SCREEN_W / 2u);
		for (unsigned x = 0; x < BB_NDS_SCREEN_W / 2u; x++) {
			uint16_t p0 = r0[x * 2u], p1 = r0[x * 2u + 1u];
			uint16_t p2 = r1[x * 2u], p3 = r1[x * 2u + 1u];
			unsigned r = ((p0 >> 11) + (p1 >> 11) + (p2 >> 11) + (p3 >> 11)) >> 2;
			unsigned g = (((p0 >> 5) & 63u) + ((p1 >> 5) & 63u)
			            + ((p2 >> 5) & 63u) + ((p3 >> 5) & 63u)) >> 2;
			unsigned b = ((p0 & 31u) + (p1 & 31u) + (p2 & 31u) + (p3 & 31u)) >> 2;
			out[x] = (uint16_t)((r << 11) | (g << 5) | b);
		}
	}
}

bool bb_nds_make_dual_thumbnail(const uint16_t *top_fb, const uint16_t *bot_fb,
                                uint16_t *out_rgb565, unsigned *out_w, unsigned *out_h)
{
	if (!top_fb || !bot_fb || !out_rgb565 || !out_w || !out_h) return false;
	const unsigned w = BB_NDS_SCREEN_W / 2u; /* 128 */
	const unsigned half_h = BB_NDS_SCREEN_H / 2u; /* 96 */
	downsample_2x2_rgb565(top_fb, out_rgb565);
	downsample_2x2_rgb565(bot_fb, out_rgb565 + w * half_h);
	*out_w = w;
	*out_h = half_h * 2u; /* 192 (<= BB_THUMB_MAX_H=240) */
	return true;
}
