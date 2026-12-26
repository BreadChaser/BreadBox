/* A single ready delta and a model core. The real direct step must be
 * independent of the in-flight card job, including on the 3DS path. */
enum { MAX_STEPS = 1, CAPTURE_PREFIX = 3 };
static bool active = true, have_cur = true;
static unsigned count = 1, first, total, frame_ctr, words = 1, restored_word;
static unsigned char cur[7], scratch[4];
static void *steps[1];
static unsigned step_bytes[1];
static bool wait_worker(void) { return true; }
static void drop_oldest(void) { count--; }
static void apply(void *state, void *delta, unsigned bytes)
{
	(void)delta;
	(void)bytes;
	unsigned value = 42;
	memcpy((char *)state + CAPTURE_PREFIX, &value, sizeof(value));
}
bool retro_unserialize(const void *data, size_t bytes)
{
	if (bytes != sizeof(restored_word)) return false;
	memcpy(&restored_word, data, bytes);
	return true;
}
#define __3DS__
#undef BB_FRONTEND_COLD
#undef PS1_REWIND_CONTROL
#define BB_FRONTEND_COLD
#define PS1_REWIND_CONTROL
#define cards_join_play() bb_save_settle()
#define state_last_result 0
#include "card_step.inc"
#undef state_last_result
#undef cards_join_play
#undef PS1_REWIND_CONTROL
#undef BB_FRONTEND_COLD
#undef __3DS__
