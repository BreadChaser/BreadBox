/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included by cpu_threaded.c after the ARM emitter and RAM tag definitions. */
#ifdef _3DS
#define RANGE_TEXT __attribute__((section(".gba_range.text"), optimize("Os"), noipa))
#define RANGE_HOOK __attribute__((section(".gba_range.hooks"), optimize("Os"), noipa))
/* Paths taken only when a transfer may touch translated code, or by cheats:
 * the GBA flush hole has room (build/3ds/core-first.ld). */
#define RANGE_COLD RANGE_HOOK
#define RANGE_STATE __attribute__((section(".gba_range.bss")))
#else
#define RANGE_TEXT __attribute__((optimize("Os"), noipa))
#define RANGE_HOOK RANGE_TEXT
#define RANGE_COLD RANGE_TEXT
#define RANGE_STATE
#endif

/* Host addresses are offsets in the current RAM cache generation. The mode
 * is in pc bit 0. Keep old native bytes until the normal capacity flush:
 * incoming branches can still reach their redirected entry instructions. */
enum {
  RANGE_LIMIT = 2048,
  RANGE_THUNK_SIZE = 16,
  RANGE_OFFSET_BITS = 20,
  RANGE_OFFSET_MASK = (1 << RANGE_OFFSET_BITS) - 1,
};
_Static_assert(RAM_TRANSLATION_CACHE_LARGE_SIZE == 1 << RANGE_OFFSET_BITS,
               "RAM native offsets must fit in the range record");
struct ram_block_range {
  u32 pc_mode;
  u32 native_offset_and_guest_halfwords;
};

static inline u32 range_size(const struct ram_block_range *block)
{
  return (block->native_offset_and_guest_halfwords >> RANGE_OFFSET_BITS) * 2;
}

static inline u32 range_offset(const struct ram_block_range *block)
{
  return block->native_offset_and_guest_halfwords & RANGE_OFFSET_MASK;
}
static RANGE_STATE struct ram_block_range *ram_ranges;
static RANGE_STATE u32 ram_range_count;
/* Up to two disjoint physical spans of blocks retired with their tags kept
 * per region (EWRAM, IWRAM), so low-IWRAM code and high-IWRAM stack overlays
 * do not collapse into one wide re-tag walk. Empty while lo > hi. */

/* The final STM transfer commits the earlier words together before the
 * dynarec resumes. The largest ARM register list contains sixteen words. */
struct ram_store_diff {
  u32 address, changed;
};
/* Keep the auxiliary state alongside the block table. The 3DS loan puts
 * both past the RAM cache; other hosts allocate them together. */
enum { RANGE_STM_QUEUE = 16 };
struct range_aux {
  u32 retained_lo[2][2], retained_hi[2][2];
  u32 dma_bank, dma_lo, dma_hi;
  bool dma_full, has_thumb;
  struct ram_store_diff stm_words[RANGE_STM_QUEUE];
};
_Static_assert(RANGE_LIMIT * sizeof(struct ram_block_range) + sizeof(struct range_aux)
               <= GBA_RAM_RANGE_STORAGE_BYTES, "range state must fit the JIT loan");
static RANGE_STATE struct range_aux *range_aux;
static RANGE_STATE bool range_retained_tags;
#define retained_lo (range_aux->retained_lo)
#define retained_hi (range_aux->retained_hi)
#define gba_dma_smc_bank (range_aux->dma_bank)
#define gba_dma_smc_lo (range_aux->dma_lo)
#define gba_dma_smc_hi (range_aux->dma_hi)
#define gba_dma_smc_full (range_aux->dma_full)
#define stm_words (range_aux->stm_words)
RANGE_STATE u32 gba_smc_stm_count;
/* arm_stub.S STM_QUEUE_OVERFLOW (17) marks a queue that must reset the cache. */
_Static_assert(RANGE_STM_QUEUE < 17, "STM queue overflow marker");

#ifdef GPSP_INSTRUCTION_PROFILE
RANGE_STATE unsigned gba_smc_range_drops;
#endif
#ifdef BB_VERIFY_NATIVE_REUSE
bool gba_smc_range_force_flush;
#endif

static inline __attribute__((always_inline)) void range_reset_retained(void)
{
  range_retained_tags = false;
  retained_lo[0][0] = retained_lo[0][1] = ~0U;
  retained_lo[1][0] = retained_lo[1][1] = ~0U;
  retained_hi[0][0] = retained_hi[0][1] = 0;
  retained_hi[1][0] = retained_hi[1][1] = 0;
}

static RANGE_TEXT void range_reset(void)
{
  ram_range_count = 0;
  range_retained_tags = false;
  gba_smc_stm_count = 0;
  if (range_aux) {
    range_reset_retained();
    gba_dma_smc_bank = 0;
    gba_dma_smc_full = false;
    range_aux->has_thumb = false;
  }
}

static inline bool range_ram_pc(u32 pc)
{
  return (pc >> 24) == 2 || (pc >> 24) == 3;
}

static inline u32 range_ram_size(u32 pc)
{
  return pc >> 24 == 3 ? 0x8000 : 0x40000;
}

static inline u16 *range_tags(u32 pc)
{
  return (u16 *)(pc >> 24 == 3 ? iwram : ewram + 0x40000);
}

static RANGE_TEXT void range_record(u32 pc, u32 end, bool thumb, const u8 *entry)
{
  if (!ram_ranges || ram_range_count >= RANGE_LIMIT)
    return;

  u32 bank_size = range_ram_size(pc);
  u32 size = end - pc;
  u32 offset = pc & (bank_size - 1);
  /* A physical wrap is uncommon and needs two intervals. Use the full
   * flush until the next generation when we cannot represent a block. */
  if (size > bank_size - offset || size / 2 >= 1 << (32 - RANGE_OFFSET_BITS) ||
      ram_range_count == RANGE_LIMIT - 1) {
    ram_range_count = RANGE_LIMIT;
    return;
  }

  /* The scan tags a Thumb halfword and each ARM word. An earlier Thumb
   * block can leave half an overlapping ARM word untagged. */
  if (thumb)
    range_aux->has_thumb = true;
  else if (range_aux->has_thumb) {
    u16 *tags = range_tags(pc);
    for (u32 i = offset / 2; i < (offset + size) / 2; i++)
      if (!tags[i])
        tags[i] = CODE_TAG_BLOCK16;
  }
  ram_ranges[ram_range_count++] = (struct ram_block_range) {
    pc | thumb, ((size / 2) << RANGE_OFFSET_BITS) |
                (u32)(entry - ram_translation_cache)
  };
}

static RANGE_TEXT u8 *range_thunk(u8 *dst, u32 pc, bool thumb)
{
  /* Preserve flags, cached registers and the guest cycle counter. r0 is the
   * next PC, just as on a normal indirect branch or translation gate. */
  u32 *words = (u32 *)dst;
  words[0] = 0xe59f0000; /* ldr r0, [pc] */
  words[1] = 0xe59ff000; /* ldr pc, [pc] */
  words[2] = pc;
  words[3] = (u32)(uintptr_t)(thumb ? arm_indirect_branch_thumb : arm_indirect_branch_arm);
  return dst + RANGE_THUNK_SIZE;
}

/* A thunk may only use room a translated block could also have used: the
 * next block still needs its header or tag, and its first instruction is
 * emitted before the translator compares against its limit. */
static inline bool range_thunk_fits(const u8 *ptr, const u8 *end, u32 next_header)
{
  return ptr + RANGE_THUNK_SIZE <= end - TRANSLATION_CACHE_LIMIT_THRESHOLD - next_header;
}

/* A ROM/BIOS exit must survive any RAM cache reset. Such a cross-cache
 * branch gets an immutable dispatch thunk in its own (ROM) cache. */
static RANGE_TEXT bool range_patch_exit(u8 *source, u32 pc, u32 thumb)
{
  u8 *target;
  if (pc == 8)
    target = bios_swi_entrypoint;
  else
    target = thumb ? block_lookup_translate_thumb(pc) : block_lookup_translate_arm(pc);
  if (!target)
    return false;

  if (range_ram_pc(pc) &&
      (uintptr_t)source - (uintptr_t)ram_translation_cache >= RAM_NATIVE_CAPACITY) {
    if (!range_thunk_fits(rom_translation_ptr, rom_translation_cache + ROM_TRANSLATION_CACHE_SIZE,
                          sizeof(hashhdr_type)))
      return false; /* the outer failed lookup discards and retries both caches */
    target = rom_translation_ptr;
    rom_translation_ptr = range_thunk(target, pc, thumb);
  }
  generate_branch_patch_unconditional(source, target);
  return true;
}

static RANGE_COLD void range_init(void)
{
  extern u32 st_handler_functions[4][17];
  void smc_io_store_u32_safe(void);
  if (!ram_ranges) {
#ifdef _3DS
    /* bb_gba_jit reserves the tail for the lifetime of this session. */
    ram_ranges = (struct ram_block_range *)(ram_translation_cache + RAM_CACHE_CAPACITY);
#else
    ram_ranges = malloc(RANGE_LIMIT * sizeof(*ram_ranges) + sizeof(struct range_aux));
#endif
    range_aux = ram_ranges ? (struct range_aux *)(ram_ranges + RANGE_LIMIT) : NULL;
  }
  range_reset();
  reg[REG_USERDEF + armfn_store_stm_finish] = (u32)arm_store_stm_finish;
  reg[REG_USERDEF + armfn_store_stm_push_lr] = (u32)arm_store_stm_push_lr;
  /* Earlier STM words to I/O (row 3, region 4; entry 0 is region -1).
   * init_emitter copies this table after init_dynarec_caches. */
  st_handler_functions[3][1 + 4] = (u32)smc_io_store_u32_safe;
}

static RANGE_HOOK void range_release_deferred_exits(void *exits)
{
#ifndef _3DS
  free(ram_ranges);
#endif
  ram_ranges = NULL;
  range_aux = NULL;
  range_reset();
  release_deferred_exits(exits);
}

#if STABLE_RAM_JIT
static __attribute__((section(".sys.gba.text.range_retirement_thunk"), optimize("Os"), noipa))
u8 *range_retirement_thunk(u8 *dst, u32 pc, bool thumb)
{
  ram_jit_written = true;
  return range_thunk(dst, pc, thumb);
}
#else
#define range_retirement_thunk range_thunk
#endif

static RANGE_TEXT void range_retire(const struct ram_block_range *block)
{
  u32 pc = block->pc_mode & ~1U;
  bool thumb = block->pc_mode & 1;
  u32 physical = pc & (range_ram_size(pc) - 1);
  u8 *entry = ram_translation_cache + range_offset(block);
  u16 tag = range_tags(pc)[physical / 2];

  if (VALID_TAG(tag)) {
    ramtag_type *header = get_ram_tag(tag);
    u32 *offset = thumb ? &header->offset_thumb : &header->offset_arm;
    if (*offset == range_offset(block))
      *offset = 0;
  }
  if (!thumb && pc >> 24 == 3 &&
      arm_iwram_dispatch[physical / 4] == (u32)(uintptr_t)entry)
    arm_iwram_dispatch[physical / 4] = 0;

  /* Unlink all incoming RAM edges at their common destination. A live edge
   * is still a single direct branch. A retired entry only dispatches by PC,
   * so any number of writes/retranslations can follow without a stale link. */
  *(u32 *)entry = 0xea000000 | arm_relative_offset(entry, ram_translation_ptr);
  ram_translation_ptr = range_retirement_thunk(ram_translation_ptr, pc, thumb);
#ifndef _3DS
  /* The 3DS syncs the whole cache at the resume lookup because the thunk
   * just grew the cache. Other ARM hosts must also sync this older word. */
  __clear_cache(entry, entry + sizeof(u32));
#endif
}

static RANGE_TEXT void range_retag(u32 address, u32 lo, u32 hi)
{
  u16 *tags = range_tags(address);
  for (u32 i = lo / 2; i < hi / 2; i++) {
    u16 tag = tags[i];
    if (VALID_TAG(tag)) {
      const ramtag_type *header = get_ram_tag(tag);
      if (header->offset_arm || header->offset_thumb)
        continue;
    }
    tags[i] = 0;
  }

  u32 mask = range_ram_size(address) - 1;
  for (u32 i = 0; i < ram_range_count; i++) {
    const struct ram_block_range *block = &ram_ranges[i];
    if (block->pc_mode >> 24 != address >> 24)
      continue;
    u32 start = (block->pc_mode & ~1U) & mask;
    u32 end = MIN(start + range_size(block), hi);
    for (u32 pos = MAX(start, lo) / 2; pos < end / 2; pos++)
      if (!tags[pos])
        tags[pos] = CODE_TAG_BLOCK16;
  }
}

/* address is aligned and canonical. Each nonzero byte of changed is the
 * XOR of the old and new contents at that byte. A zero gap is left intact. */
static RANGE_TEXT bool range_drop(u32 address, u32 changed, bool keep_tags)
{
  if (!ram_ranges || ram_range_count == RANGE_LIMIT) {
    flush_translation_cache_ram();
    return false;
  }

  u32 mask = range_ram_size(address) - 1;
  u32 offset = address & mask;
  u32 lo = mask + 1, hi = 0;
  for (u32 i = 0; i < ram_range_count;) {
    const struct ram_block_range *block = &ram_ranges[i];
    if (block->pc_mode >> 24 != address >> 24) {
      i++;
      continue;
    }
    u32 start = (block->pc_mode & ~1U) & mask;
    u32 end = start + range_size(block);
    /* Block boundaries are at least halfword-aligned. Check both halves
     * independently so a 32-bit write can preserve an unchanged half. */
    if (!((changed & 0xffff && offset < end && offset + 2 > start) ||
          (changed >> 16 && offset + 2 < end && offset + 4 > start))) {
      i++;
      continue;
    }
    u32 tag_bytes = (0x10000 - ram_block_tag) / 2 * sizeof(ramtag_type);
    if (!range_thunk_fits(ram_translation_ptr, ram_translation_cache + RAM_CACHE_CAPACITY - tag_bytes,
                          sizeof(ramtag_type))) {
      flush_translation_cache_ram();
      return false;
    }
    range_retire(block);
    lo = MIN(lo, start);
    hi = MAX(hi, end);
    ram_ranges[i] = ram_ranges[--ram_range_count];
  }

  if (hi > lo) {
    if (keep_tags) {
      u32 r = address >> 24 == 3;
      range_retained_tags = true;
      u32 s = 0;
      if (retained_lo[r][0] <= retained_hi[r][0] &&
          (hi < retained_lo[r][0] || lo > retained_hi[r][0]))
        s = 1;
      retained_lo[r][s] = MIN(retained_lo[r][s], lo);
      retained_hi[r][s] = MAX(retained_hi[r][s], hi);
    }
    else
      range_retag(address, lo, hi);
  }
  return hi > lo;
}

static RANGE_TEXT void smc_stm_record(u32 address, u32 changed)
{
  if (gba_smc_stm_count < sizeof(stm_words) / sizeof(stm_words[0]))
    stm_words[gba_smc_stm_count] = (struct ram_store_diff){address, changed};
  gba_smc_stm_count++;
}

/* The final word of an STM or PUSH found translated code possibly within
 * the transfer. Its earlier words, from reg[REG_SAVE] up to address, are
 * already stored: queue each tagged one with all of its tagged halves as
 * changed. Returns the queue count (nonzero means commit). */
RANGE_COLD u32 smc_stm_scan(u32 address)
{
  u32 start = reg[REG_SAVE];
  if (!range_aux || address - start > 60) {
    gba_smc_stm_count = sizeof(stm_words) / sizeof(stm_words[0]) + 1;
    return gba_smc_stm_count;
  }
  for (u32 word = start; word != address; word += 4) {
    if (!range_ram_pc(word))
      continue;
    u32 offset = word & (range_ram_size(word) - 1);
    u32 tags = address32(range_tags(word), offset);
    if (tags)
      smc_stm_record((word & 0xff000000) | offset,
                     (tags & 0xffff ? 0xffff : 0) | (tags >> 16 ? 0xffff0000 : 0));
  }
  return gba_smc_stm_count;
}

static RANGE_TEXT void range_apply(u32 address, u32 changed, bool keep_tags)
{
  u32 count = gba_smc_stm_count;
  gba_smc_stm_count = 0;
  if (count > sizeof(stm_words) / sizeof(stm_words[0])) {
    flush_translation_cache_ram();
    return;
  }

  bool dropped = changed && range_drop(address, changed, keep_tags);
  for (u32 i = 0; i < count; i++)
    dropped |= range_drop(stm_words[i].address, stm_words[i].changed, keep_tags);
#ifdef GPSP_INSTRUCTION_PROFILE
  if (dropped)
    gba_smc_range_drops++;
#else
  (void)dropped;
#endif
}

/* Only after earlier STM words retired code: rare, so out of the hot hole. */
static RANGE_COLD void range_drain_retained(void)
{
  if (!ram_ranges || ram_range_count == RANGE_LIMIT) {
    flush_translation_cache_ram();          /* no complete records to re-tag from */
    return;
  }
  for (u32 r = 0; r < 2; r++)
    for (u32 s = 0; s < 2; s++)
      if (retained_lo[r][s] < retained_hi[r][s])
        range_retag((2 + r) << 24, retained_lo[r][s], retained_hi[r][s]);
  range_reset_retained();
}

RANGE_TEXT void smc_invalidate_range(u32 address, u32 changed)
{
#ifdef BB_VERIFY_NATIVE_REUSE
  if (gba_smc_range_force_flush) {
    flush_translation_cache_ram();
    return;
  }
#endif
  /* Earlier STM transfers can retire code before the existing store exit.
   * Keep their tag visibility for storm detection until that exit, then
   * clear the old markers over the retired span and go on precisely. */
  if (range_retained_tags)
    range_drain_retained();
  range_apply(address, changed, false);
}

/* Whether an aligned word store hits translated code; *changed gets the
 * XOR of its old and new contents there. */
static RANGE_TEXT bool range_word_diff(u32 address, u32 value, u32 *changed)
{
  *changed = 0;
  if (!range_ram_pc(address))
    return false;
  u32 offset = address & (range_ram_size(address) - 1);
  const u8 *data = address >> 24 == 3 ? iwram + 0x8000 : ewram;
  if (!address32(range_tags(address), offset))
    return false;
  *changed = address32(data, offset) ^ value;
  return true;
}

/* When the last transfer is untagged, the old store helper continued in the
 * caller. Preserve that boundary unless the earlier transfers retired the
 * caller itself. Its offset is unique within this cache generation. */
static RANGE_TEXT bool range_finish_stm(const u8 *caller)
{
  u32 offset = (uintptr_t)caller - (uintptr_t)ram_translation_cache;
  if (offset >= RAM_NATIVE_CAPACITY) {
    range_apply(0, 0, true);
    return false;
  }
  if (!ram_ranges || ram_range_count == RANGE_LIMIT) {
    bool wrote_code = gba_smc_stm_count != 0;
    range_apply(0, 0, true);
    return wrote_code;
  }

  u32 start = 0;
  for (u32 i = 0; i < ram_range_count && i < RANGE_LIMIT; i++) {
    u32 entry = range_offset(&ram_ranges[i]);
    if (entry <= offset && entry > start)
      start = entry;
  }
  range_apply(0, 0, true);
  for (u32 i = 0; i < ram_range_count && i < RANGE_LIMIT; i++)
    if (range_offset(&ram_ranges[i]) == start)
      return false;
  return true;
}

/* The LR word of a Thumb PUSH whose earlier words are queued: trunk stored
 * it unchecked, so it joins the queue and no storm decision is taken. */
RANGE_COLD bool smc_stm_push_lr(u32 address, u32 value, const u8 *caller)
{
  u32 changed;
  u32 pc = *(const u32 *)caller;
  if (range_word_diff(address, value, &changed) && changed)
    smc_stm_record((address & 0xff000000) | (address & (range_ram_size(address) - 1)), changed);
  if (write_memory32(address, value) & CPU_ALERT_SMC) {
    flush_translation_cache_ram();            /* a DMA started by the LR word wrote code */
    reg[REG_PC] = pc;
    return true;
  }
  if (!gba_smc_stm_count)
    return false;                             /* nothing translated was written */
  if (range_finish_stm(caller)) {
    reg[REG_PC] = pc;
    return true;
  }
  translate_icache_sync();
  return false;
}

/* Low bits use the normal write epilogue's alerts. 0x100 resumes via lookup
 * without counting a code-write event. 0x200 takes the usual storm decision. */
RANGE_TEXT u32 smc_stm_last(u32 address, u32 value, const u8 *caller)
{
  u32 changed;
  bool tagged = range_word_diff(address, value, &changed);
  u32 old_pc = reg[REG_PC];
  reg[REG_PC] = *(const u32 *)caller;
  cpu_alert_type alert = write_memory32(address, value);
  if (alert)
    return alert | CPU_ALERT_SMC;
  if (changed) {
    smc_stm_record(address, changed);
    return 0x200;
  }
  extern u32 gba_smc_unchanged;
  if (tagged && !gba_smc_unchanged) {
    flush_translation_cache_ram();
    return 0x100;
  }

  bool resume = range_finish_stm(caller);
  if (tagged || resume)
    return 0x100;
  reg[REG_PC] = old_pc;
  translate_icache_sync();
  return 0;
}

static RANGE_COLD void smc_dma_record(u32 bank, u32 lo, u32 hi)
{
  if (gba_dma_smc_full)
    return;
  if (gba_dma_smc_bank && gba_dma_smc_bank != bank) {
    gba_dma_smc_full = true;
    return;
  }
  if (!gba_dma_smc_bank) {
    gba_dma_smc_bank = bank;
    gba_dma_smc_lo = lo;
    gba_dma_smc_hi = hi;
  } else {
    gba_dma_smc_lo = MIN(gba_dma_smc_lo, lo);
    gba_dma_smc_hi = MAX(gba_dma_smc_hi, hi);
  }
}

/* Retire only the translated RAM blocks overlapping DMA-written spans recorded
 * by smc_dma_transfer. Any wrap, region cross, queued STM, or table overflow
 * falls back to a full RAM cache flush. */
RANGE_COLD void smc_dma_flush(void)
{
  if (!range_aux) {
    flush_translation_cache_ram();
    return;
  }
  u32 bank = gba_dma_smc_bank;
  bool full = gba_dma_smc_full;
  gba_dma_smc_bank = 0;
  gba_dma_smc_full = false;
#ifdef BB_VERIFY_NATIVE_REUSE
  if (gba_smc_range_force_flush) {
    flush_translation_cache_ram();
    return;
  }
#endif
  if (full || !bank || gba_smc_stm_count || !ram_ranges || ram_range_count == RANGE_LIMIT) {
    flush_translation_cache_ram();
    return;
  }
  if (range_retained_tags)
    range_drain_retained();
  u32 lo = gba_dma_smc_lo, hi = gba_dma_smc_hi;
  u32 mask = bank == 3 ? 0x7fffU : 0x3ffffU;
  u32 rlo = mask + 1, rhi = 0;
  for (u32 i = 0; i < ram_range_count;) {
    const struct ram_block_range *block = &ram_ranges[i];
    if ((block->pc_mode >> 24) != bank) {
      i++;
      continue;
    }
    u32 start = (block->pc_mode & ~1U) & mask;
    u32 end = start + range_size(block);
    if (!(lo < end && hi > start)) {
      i++;
      continue;
    }
    u32 tag_bytes = (0x10000 - ram_block_tag) / 2 * sizeof(ramtag_type);
    if (!range_thunk_fits(ram_translation_ptr, ram_translation_cache + RAM_CACHE_CAPACITY - tag_bytes,
                          sizeof(ramtag_type))) {
      flush_translation_cache_ram();
      return;
    }
    range_retire(block);
    rlo = MIN(rlo, start);
    rhi = MAX(rhi, end);
    ram_ranges[i] = ram_ranges[--ram_range_count];
  }
  if (rhi > rlo)
    range_retag(bank << 24, rlo, rhi);
  translate_icache_sync();
}

/* Capture the DMA destination span before dma_transfer advances dest_address,
 * so a DMA writing tagged RAM can retire just the overlapped blocks instead of
 * discarding every RAM translation. */
RANGE_COLD cpu_alert_type smc_dma_transfer(unsigned channel, int *cycles)
{
  const dma_transfer_type *d = &dma[channel];
#if !defined(MSB_FIRST)
  cpu_alert_type fast_alert;
  if (d->length >= 8 && bb_dma_bulk_transfer(channel, cycles, &fast_alert))
    return fast_alert;
#endif
  u32 w = d->length_type == DMA_16BIT ? 2U : 4U;
  u32 dst = 0x0FFFFFFFU & d->dest_address & ~(w - 1U);
  u32 len = d->length;
  u32 ddir = d->dest_direction;
  u32 sdir = d->source_direction;
  cpu_alert_type alert = dma_transfer(channel, cycles);
  extern int dynarec_enable;
  if ((alert & CPU_ALERT_SMC) && dynarec_enable && !vram_interpreter_active && range_aux) {
    u32 bank = dst >> 24;
    if ((bank == 2 || bank == 3) && len > 0 && sdir < 3) {
      u32 bsize = bank == 3 ? 0x8000U : 0x40000U;
      u32 off = dst & (bsize - 1U);
      u32 reg_off = dst & 0x00FFFFFFU;
      u64 bytes = (u64)len * w;
      if (ddir == 2) {
        smc_dma_record(bank, off, off + w);
      } else if ((ddir == 0 || ddir == 3) && bytes <= bsize - off &&
                 reg_off + bytes <= 0x01000000ULL) {
        smc_dma_record(bank, off, off + (u32)bytes);
      } else if (ddir == 1 && (u64)(len - 1U) * w <= off &&
                 (u64)(len - 1U) * w <= reg_off && off + w <= bsize) {
        smc_dma_record(bank, off - (len - 1U) * w, off + w);
      } else {
        gba_dma_smc_full = true;
      }
    } else {
      gba_dma_smc_full = true;
    }
  }
  return alert;
}

/* Timed DMA can run inside a native branch's scheduler call. A retired
 * RAM block cannot be resumed through that branch's old continuation. */
RANGE_TEXT u32 smc_scheduled_dma(unsigned channel, int *cycles)
{
  extern int dynarec_enable;
  cpu_alert_type alert = smc_dma_transfer(channel, cycles);
  if (!(alert & CPU_ALERT_SMC) || !dynarec_enable || vram_interpreter_active)
    return 0;
  smc_dma_flush();
  return 0x40000000;
}

/* A cheat that changes translated RAM code resets the RAM cache, as any
 * code write does outside a storm. A hook in a ROM block continues there.
 * The three entry points keep process_cheats' calls (and size) as before. */
static RANGE_COLD bool smc_cheat_code(u32 address, u32 *before)
{
  u32 word = address & ~3U;
  if (!range_ram_pc(address) || !address32(range_tags(word), word & (range_ram_size(word) - 1)))
    return false;
  *before = read_memory32(word);
  return true;
}

static RANGE_COLD void smc_cheat_check(u32 address, bool code, u32 before)
{
  if (code && read_memory32(address & ~3U) != before)
    flush_translation_cache_ram();
}

#define smc_cheat_writer(bits, type)                                         \
RANGE_COLD cpu_alert_type function_cc smc_cheat_write##bits(u32 address, type value) \
{                                                                            \
  u32 before = 0;                                                            \
  bool code = smc_cheat_code(address, &before);                              \
  cpu_alert_type alert = write_memory##bits(address, value);                 \
  smc_cheat_check(address, code, before);                                    \
  return alert;                                                              \
}
smc_cheat_writer(8, u8)
smc_cheat_writer(16, u16)
smc_cheat_writer(32, u32)

/* Cheats without a master hook run at the end of a frame, inside a native
 * branch's scheduler call: after a reset, resume by lookup (bit 30). */
RANGE_COLD u32 smc_process_cheats(void)
{
  extern int dynarec_enable;
  u32 flushes = flush_ram_count;
  process_cheats();
  if (flushes == flush_ram_count || !dynarec_enable || vram_interpreter_active)
    return 0;
  return 0x40000000;
}
