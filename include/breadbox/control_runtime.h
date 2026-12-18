#pragma once
#include "bb_controls.h"
#include "control_actions.h"

/* One bit per HID source. Native pad and Turbo tables stay with their runners. */
typedef struct {
 uint32_t pause, save, load, blocked, pair;
 control_hold hold;
} control_commands;

extern bool control_early_needed;
void control_prepare(const bb_controls *);
unsigned control_resolve(control_commands *,const bb_controls *,uint32_t held,
                         uint32_t down,uint32_t *game,uint32_t now);
uint32_t control_early_sample(const bb_controls *,uint32_t held,uint32_t down);
