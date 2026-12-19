#pragma once
#include "bb_forwarder.h"

typedef struct {
	uint8_t code_hash[32];
	uint8_t content_id[4]; // TMD byte order
} bb_forwarder_content;

typedef struct {
	uint8_t identity[32];
	bb_forwarder_content content;
} bb_forwarder_owner;

typedef struct {
	bb_forwarder_owner owners[BB_FORWARDER_TITLE_SLOTS];
} bb_forwarder_ledger;

typedef enum {
	BB_FW_OK, BB_FW_UNAVAILABLE, BB_FW_FULL, BB_FW_NO_SLOT, BB_FW_CONFLICT,
	BB_FW_BAD_PACKAGE, BB_FW_INSTALL_FAILED, BB_FW_CANCELED, BB_FW_STORAGE,
	BB_FW_UNREADABLE, // the game's own file could not be read (its row or identity)
	BB_FW_NO_MEMORY,  // an allocation failed (template buffer, transaction tables, cover)
} bb_forwarder_result;

// Where a failed Add to Home Menu stopped: one number per check, logged by the
// app with the result (the notice text alone cannot tell them apart).
typedef enum {
	BB_FW_AT_NONE, BB_FW_AT_ITEM, BB_FW_AT_IDENTITY, BB_FW_AT_ART, BB_FW_AT_TEMPLATE, BB_FW_AT_MEMORY,
	BB_FW_AT_ARG, BB_FW_AT_LIST, BB_FW_AT_SLOT, BB_FW_AT_CONFLICT, BB_FW_AT_FULL, BB_FW_AT_VERSION,
	BB_FW_AT_PACK_TITLE, BB_FW_AT_PACK_TEMPLATE, BB_FW_AT_PACK_BANNER, BB_FW_AT_PACK_HASH, BB_FW_AT_ROOM,
	BB_FW_AT_BEGIN, BB_FW_AT_WRITE, BB_FW_AT_FINISH, BB_FW_AT_VERIFY, BB_FW_AT_CANCELED,
	BB_FW_AT_APP,     // the app refused before the overlay (Homebrew Launcher, a game open, closing)
	BB_FW_AT_OVERLAY, // the forwarder overlay could not load or is quarantined (the kept line has its status)
	BB_FW_AT_SERVICE, // the AM service or the SD writer admission refused
} bb_forwarder_at;
extern unsigned bb_forwarder_failed_at; // set by the step that failed; reset by bb_forwarder_install

// READ: one content, our product code, a readable .code carrying a valid
// argument. MIXED: the same marker with more than one content listed (an
// update cut off inside AM); it is ours but its content is not one known value.
typedef enum {
	BB_FW_TITLE_MISSING, BB_FW_TITLE_FOREIGN, BB_FW_TITLE_READ, BB_FW_TITLE_UNKNOWN, BB_FW_TITLE_MIXED,
} bb_forwarder_presence;

typedef struct {
	void *ctx;
	bool (*read_ledger)(void *, bb_forwarder_ledger *); // missing means empty; false: unusable
	bool (*save_ledger)(void *, const bb_forwarder_ledger *);
	bool (*inventory)(void *, bool occupied[BB_FORWARDER_TITLE_SLOTS], unsigned *visible);
	// identity (optional) receives the shortcut's own game identity from its .code.
	bb_forwarder_presence (*inspect)(void *, uint64_t id, bb_forwarder_content *, uint16_t *version,
		uint8_t identity[32]);
	bool (*begin)(void *);
	bool (*write)(void *, size_t offset, const uint8_t *, size_t, size_t *written);
	bool (*finish)(void *); // consumes the open transaction on every return
	void (*cancel)(void *);
	bool (*canceled)(void *); // optional: checked between AM chunk writes before finish()
	void (*cancelable)(void *, bool on); // optional: true once the chunk writes start, false before the last write (after the last canceled() poll): a Cancel button shows only between
	bool (*room)(void *, size_t cia_bytes); // optional: the SD card can take this install
} bb_forwarder_ops;

// The ledger is a cache of what is installed. The console's own titles are the
// truth: every shortcut carries its game identity in its .code. Nothing is
// overwritten unless it is in BreadBox's range, carries the marker and holds
// the same game; nothing is ever deleted. The editor waits for its probe before allowing installation.
bb_forwarder_result bb_forwarder_install(const bb_forwarder_ops *, uint8_t *cia,
	size_t size, const bb_forwarder_spec *);
// Rebuild the ledger from the installed titles (Add to Home Menu opens). A
// ledger that cannot be saved is not an error: false on cancellation or when the console's
// title list cannot be read.
typedef struct {
	bb_forwarder_ledger ledger;
	bool unknown[BB_FORWARDER_TITLE_SLOTS];
} bb_forwarder_inventory;
bool bb_forwarder_refresh(const bb_forwarder_ops *, bb_forwarder_inventory *, const bool *cancel);
// Read-only: the title at id is our shortcut for this game. No SD writes.
bool bb_forwarder_owned(const bb_forwarder_ops *, uint64_t id,
	const uint8_t identity[32]);
// A stale claim in an unreadable slot is never evidence of ownership.
bool bb_forwarder_status_from_inventory(const bb_forwarder_inventory *, const uint8_t identity[32], bool *installed);

// Extracted from this packer's output after bb_forwarder_pack succeeds.
void bb_forwarder_packed_content(const uint8_t *cia, bb_forwarder_content *out);
bool bb_forwarder_digest(const void *data, size_t size, uint8_t hash[32]);
