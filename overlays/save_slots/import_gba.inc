/* The owner's Earlier saves visit verified the cartridge. Scan its mapped
 * bytes only on request. Never create an extraction or touch the ROM cache. */
#include "../../app/save_convert/gba_kind.h"
#include "../../systems/gba/gba_cart.h"

typedef struct {
	const bb_save_slots_imports *io;
	bbfs_file *file;
	void *zip;
	size_t pos, total;
	bool cancelled;
	unsigned char header[BB_GBA_KIND_MIN_SCRATCH];
} import_cart;

static bool cart_read(import_cart *cart, void *dest, size_t size)
{
	if (cart->zip) return cart->io->zip_read(cart->zip, dest, size) == (int)size;
	size_t got;
	return cart->io->read(cart->file, dest, size, &got) == BBFS_OK && got == size;
}

static bool import_rom_read(void *arg, size_t offset, void *dest, size_t n)
{
	import_cart *cart = arg;
	if (offset != cart->pos || cart->cancelled) return false;
	if (cart->io->reading && !cart->io->reading(offset, cart->total)) {
		cart->cancelled = true;
		return false;
	}
	if (!offset) {
		if (n < sizeof cart->header) return false;
		memcpy(dest, cart->header, sizeof cart->header);
		dest = (unsigned char *)dest + sizeof cart->header;
		n -= sizeof cart->header;
		cart->pos += sizeof cart->header;
	}
	if (n && !cart_read(cart, dest, n)) return false;
	cart->pos += n;
	return true;
}

static bb_gba_kind import_kind(const transaction *tx, void *scratch, bool *cancelled)
{
	const bb_save_slots_imports *io = tx->io;
	const char *rom = tx->req->picker->rom, *ext = strrchr(rom, '.');
	bb_gba_kind unknown = {0}, kind = unknown;
	import_cart cart = {.io = io};
	uint64_t size;
	bool dir;
	if (ext && !strcasecmp(ext, ".zip")) {
		if (!io->zip_open || !(cart.zip = io->zip_open(rom, &size))) return unknown;
	} else if (io->stat(rom, &dir, &size) != BBFS_OK || dir ||
	           io->open_read(rom, &cart.file) != BBFS_OK) return unknown;
	cart.total = size;
	if (size >= sizeof cart.header && cart_read(&cart, cart.header, sizeof cart.header) &&
	    !gba_cart_needs_banks(size, cart.header))
		kind = bb_gba_kind_import(cart.header + 0xac, gba_cart_mapped_bytes(size),
			import_rom_read, &cart, scratch, BB_SC_GBA_BYTES);
	if (cart.zip) {
		/* Check CRC even when a primary signature ended the scan early. */
		while (kind.kind && cart.pos < size) {
			size_t n = size - cart.pos > BB_SC_GBA_BYTES ? BB_SC_GBA_BYTES : size - cart.pos;
			if (!import_rom_read(&cart, cart.pos, scratch, n)) kind = unknown;
		}
		if (kind.kind && io->zip_read(cart.zip, scratch, 1) != 0) kind = unknown;
		if (io->zip_end(cart.zip)) kind = unknown;
		if (io->zip_close(cart.zip)) kind = unknown;
	} else if (io->close(cart.file) != BBFS_OK) kind = unknown;
	*cancelled = cart.cancelled;
	return kind;
}

static const char *import_gba(const transaction *tx, import_data *in, void *out)
{
	bool cancelled = false;
	bb_gba_kind kind = import_kind(tx, out, &cancelled);
	if (cancelled) return NULL;
	if (!kind.kind) return "BreadBox cannot tell what kind of save this game uses.";
	bb_sc_options opt = {.target = BB_SC_GBA, .ram_bytes = kind.ram_bytes[0], .gba_has_rtc = kind.has_rtc};
	bool eeprom = kind.kind == BB_GBA_KIND_EEPROM;
	/* The DMA transfer at play time selects EEPROM capacity. Retain all
	 * supplied bytes up to 8 KiB. The rest of the battery stays erased. */
	if (eeprom && in->source_size != kind.ram_bytes[0]) opt.ram_bytes = kind.ram_bytes[1];
	opt.discard_footer_clock = true;
	bb_sc_result r = bb_save_convert_detect(&opt, in->source, in->source_size);
	if (eeprom && !r.candidates && opt.ram_bytes != kind.ram_bytes[0]) {
		/* A VC record can declare the smaller capacity in its header. */
		opt.ram_bytes = kind.ram_bytes[0];
		r = bb_save_convert_detect(&opt, in->source, in->source_size);
	}
	bb_sc_format format = r.format;
	if (r.status == BB_SC_AMBIGUOUS) {
		uint32_t pair = r.candidates;
		if (pair == (BB_SC_CANDIDATE(BB_SC_GBA_VC) | BB_SC_CANDIDATE(BB_SC_GBA_VC_SECOND))) {
			size_t record = 512 + opt.ram_bytes;
			if (in->source_size < 2 * record ||
			    memcmp(in->source, (const unsigned char *)in->source + record, record))
				return "This file has two different saves. Use a file with just one save.";
			format = BB_SC_GBA_VC;
		} else {
			bool padded = pair == (BB_SC_CANDIDATE(BB_SC_GBA_PADDED) | BB_SC_CANDIDATE(BB_SC_GBA_PADDED_SWAPPED));
			if (!eeprom || (!padded && pair != (BB_SC_CANDIDATE(BB_SC_GBA_RAW) | BB_SC_CANDIDATE(BB_SC_GBA_EEPROM_SWAPPED))))
				return "BreadBox couldn't tell which save to use.";
			format = padded ? BB_SC_GBA_PADDED : BB_SC_GBA_RAW;
			const unsigned char *p = in->source;
			size_t i = 0;
			while (i < opt.ram_bytes && p[i] == p[i ^ 7]) i++;
			if (i < opt.ram_bytes) {
				const char *rows[] = {"mGBA, VBA-M or gpSP", "3DS VC or open_agb_firm", "Back"};
				int pick = tx->req->picker->pick("Where did you save?",
					"3DS VC means Virtual Console. For RetroArch, use the emulator name.\n\n", rows, 3, 2);
				if (pick != 0 && pick != 1) return NULL;
				if (pick) format = padded ? BB_SC_GBA_PADDED_SWAPPED : BB_SC_GBA_EEPROM_SWAPPED;
			}
		}
	} else if (r.status != BB_SC_OK) return import_reason(r.status, in->source_size);
	unsigned char clock[BB_SC_GBA_RTC_BYTES];
	r = bb_save_convert(&opt, in->source, in->source_size, format, out, BB_SC_GBA_BYTES, clock, sizeof clock);
	if (r.status != BB_SC_OK) return import_reason(r.status, in->source_size);
	in->battery = out;
	in->battery_size = r.battery_bytes;
	return NULL;
}
