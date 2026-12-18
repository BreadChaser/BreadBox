// Machine state the core's own save state leaves out or changes when it is
// loaded (state_ext.c). Without it a loaded postcard, rewind point or clip
// does not continue exactly as the game would have: the memory card looks
// newly inserted, root counters lose their phase, the interpreter loses its
// cycle fraction. statefile.c calls these hooks when they are installed (the
// app installs them; host tests of the stream alone run without them).
#ifndef STATE_EXT_H
#define STATE_EXT_H
#include <stdbool.h>
#include <stddef.h>

typedef struct {
	// Give the synchronous transfer its own temporary observations.
	bool (*transfer)(bool (*run)(void *, size_t), void *data, size_t len);
	// a state was just written up to dst: add the extension in room bytes,
	// return its length (0: none)
	size_t (*write)(char *dst, size_t room);
	// the core read len bytes from the state (at src) into dst
	void (*read)(const void *dst, const void *src, size_t len);
	// the core is about to write len bytes from src, including refused writes
	void (*writing)(const void *src, size_t len);
	// restore live state when the save stream closes
	void (*saved)(void);
	// the core has loaded the state data[0, len): put back what it left out
	void (*loaded)(const void *data, size_t len);
} state_ext_hooks_t;
extern const state_ext_hooks_t *state_ext_hooks;

// The extension, last in a state's data (the trailer's data_len includes it):
// a record, then its length and magic. Older builds never read it; states
// without it (made by older builds) load as they always did.
#define STATE_EXT_MAGIC 0x31787842u   // "Bxx1"
typedef struct {
	unsigned version;          // 1
	unsigned char mcd_flag[2]; // sio.c McdFlag: the card's "new card" flag
	unsigned char mcd_on[2];   // the card was in its slot
	unsigned card_hash[2];     // state_ext_card_hash() of each card then
	unsigned sub_cycle;        // interpreter: fraction of a CPU cycle
	unsigned reserved[3];
} state_ext_t;
typedef struct {
	unsigned size;             // sizeof(state_ext_t) of the writer
	unsigned magic;            // STATE_EXT_MAGIC
} state_ext_footer_t;

// the record at the end of data[0, len), NULL if there is none
const state_ext_t *state_ext_find(const void *data, size_t len, state_ext_t *copy);
unsigned state_ext_card_hash(const void *card, size_t len);
// state_stream_install() calls it when state_ext.c is linked
void state_ext_install(void) __attribute__((weak));
// state_ext_gpu.c: put back the saved GP1(02) word and the GPU interrupt bit
void state_ext_gpu_restore(unsigned gp1_02, unsigned status);
#endif
