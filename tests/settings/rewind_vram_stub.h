// Rewind worker tests supply serialized memory directly. There is no GPU.
#pragma once
#include "../../systems/ps1/rewind_vram.h"
rewind_vram *rewind_vram_alloc(void) { return NULL; }
void rewind_vram_free(rewind_vram *c) { (void)c; }
bool rewind_vram_pending(const rewind_vram *c) { (void)c; return false; }
bool rewind_vram_submit(rewind_vram *c) { (void)c; return true; }
void rewind_vram_begin(rewind_vram *c) { (void)c; }
void rewind_vram_end(void) {}
bool rewind_vram_finish(const rewind_vram *c, void *state) { (void)c; (void)state; return true; }
