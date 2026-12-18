// One rule for a press made while a forward transition plays (a box coming out, going back in): the repeat of the
// key that started it is kept once and applied when the transition ends, so a quick A, A means take out, then
// play. It only completes an action on the SAME object the first press started and it lives UI_FOLLOW_LIFE_S: a
// press is never carried to a screen the player has not seen. Any other key, a move, another object or
// the end of its life discards it; B still reverses the transition at once. Never a hurry, a restart or a cancel.
#pragma once
#include <stdbool.h>
#include <3ds.h>

#define UI_FOLLOW_LIFE_S 1.5f   // from the first press: the box takes 1.05 s out (0.7 s back), the rest is slack

typedef struct { u32 key, object; float since; bool kept; } ui_follow;   // key 0: no transition is being followed

// A forward transition started by `key` on `object` at time `now` (s): whatever was kept before is stale.
void ui_follow_begin(ui_follow *f, u32 key, u32 object, float now);
// The next stage of the same transition starts (the lift after the cover wait): its life counts from `now`.
void ui_follow_stage(ui_follow *f, float now);
// This poll's keys while the transition plays. A repeat of the starting key is removed from the keys and kept
// (once); another key, a move, another object or the end of its life calls the kept press off. Returns the keys
// the screen may act on. Without a transition being followed the keys pass unchanged.
u32 ui_follow_filter(ui_follow *f, u32 keys, bool moved, u32 object, float now);
// Every poll: once the transition has ended (playing is false) the followed transition is over. True once if a press
// was kept and is still meant, to be handled as a fresh press. This poll's keys and move call it off the same way
// as while it played: B on the very frame the box is out reverses it, it does not play it first.
bool ui_follow_due(ui_follow *f, bool playing, u32 keys, bool moved, u32 object, float now);
// The press is no longer meant (the screen was left).
void ui_follow_cancel(ui_follow *f);
