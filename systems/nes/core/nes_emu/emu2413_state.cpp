#include "emu2413_state.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

int OPLL_serialize_size()
{
	return sizeof(OPLL_STATE);
}

void OPLL_serialize(const OPLL * opll, OPLL_STATE* state)
{
	int i;

	state->pm_phase = opll->pm_phase;
	state->am_phase = opll->am_phase;

	for (i = 0; i < 12; i++)
	{
		OPLL_SLOT_STATE *slotState = &(state->slot[i]);
		const OPLL_SLOT *slot= &(opll->slot[i]);
		slotState->feedback = slot->feedback;
		slotState->output[0] = slot->output[0];
		slotState->output[1] = slot->output[1];
		slotState->phase = slot->phase;
		slotState->pgout = slot->pgout;
		slotState->eg_mode = slot->eg_mode;
		slotState->eg_phase = slot->eg_phase;
		slotState->eg_dphase = slot->eg_dphase;
		slotState->egout = slot->egout;
	}
}

#define BYTESWAP(xxxx) {uint32_t _temp = (uint32_t)(xxxx);\
((uint8_t*)&(xxxx))[0] = (uint8_t)((_temp) >> 24);\
((uint8_t*)&(xxxx))[1] = (uint8_t)((_temp) >> 16);\
((uint8_t*)&(xxxx))[2] = (uint8_t)((_temp) >> 8);\
((uint8_t*)&(xxxx))[3] = (uint8_t)((_temp) >> 0);\
}


void OPLL_deserialize(OPLL * opll, const OPLL_STATE* state)
{
	int i;

	// A damaged state must not push these past the tables they index
	opll->pm_phase = state->pm_phase & (PM_DP_WIDTH - 1);
	opll->am_phase = state->am_phase & (AM_DP_WIDTH - 1);

	for (i = 0; i < 12; i++)
	{
		const OPLL_SLOT_STATE *slotState = &(state->slot[i]);
		OPLL_SLOT *slot = &(opll->slot[i]);
		slot->feedback = slotState->feedback;
		slot->output[0] = slotState->output[0];
		slot->output[1] = slotState->output[1];
		slot->phase = slotState->phase & (DP_WIDTH - 1);
		slot->pgout = slotState->pgout & (PG_WIDTH - 1);
		slot->eg_mode = (unsigned) slotState->eg_mode <= 6 ? slotState->eg_mode : 6; // FINISH
		slot->eg_phase = slotState->eg_phase & ((1 << 22) - 1);
		slot->eg_dphase = slotState->eg_dphase;
		slot->egout = slotState->egout < DB_MUTE ? slotState->egout : DB_MUTE - 1;
	}
}

#ifdef __cplusplus
}
#endif
