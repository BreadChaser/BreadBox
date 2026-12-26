/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Persistent ARM code for a write storm, separate from the normal RAM cache.
 * Its entries borrow only the unused end of an already large executable loan.
 * The ordinary cursor, tag allocation and deferred exit chain still determine
 * the logical cache generation and its capacity failures. */
#define RETAIN_TEXT __attribute__((section(".sys.gba.text.retain_ram"), optimize("Os"), noipa))

enum {
  RETAIN_BUCKETS = 128,
  RETAIN_METADATA = 72 * 1024,
  RETAIN_RECLAIM = RETAIN_RAM_BYTES * 3 / 4,
  RETAIN_KEEP_NATIVE = 272 * 1024,
  RETAIN_KEEP_METADATA = 64 * 1024,
};
_Static_assert(RETAIN_RAM_START >= RAM_TRANSLATION_CACHE_SMALL_SIZE + GBA_RAM_RANGE_STORAGE_BYTES,
               "retained code must fit beyond the small cache and its range table");

struct retained_pool {
  u32 buckets[RETAIN_BUCKETS];
  u32 metadata_used, native_used;
  bool reclaim;
};

_Static_assert(sizeof(struct retained_pool) <= sizeof(struct reuse_pool),
               "the ordinary admission's zeroing must initialize retained metadata");

extern bool bb_gba_jit_can_grow(void) __attribute__((weak));
static bool retained_mode __attribute__((section(".gba_ram_trial.bss")));
#define retained_pool ((struct retained_pool *)reuse_pool)

static inline bool retain_active(void)
{
  return reuse_pool && retained_mode;
}

#ifdef BB_GBA_TRIAL_RETAIN_DIAGNOSTIC
unsigned gba_retain_hits, gba_retain_lookups, gba_retain_remembers, gba_retain_reclaims;
unsigned gba_retain_peak_native, gba_retain_peak_metadata;
unsigned gba_retain_refused_swi;
#define RETAIN_COUNT(field) (gba_retain_##field++)
#else
#define RETAIN_COUNT(field) ((void)0)
#endif

/* Retain the ordinary gate, cooldown and owner pointer. The template
 * path zeroes the common allocation header before setting reuse_divert. */
static RETAIN_TEXT void *retain_or_template_alloc(u32 size)
{
  void *pool = NULL;
  if (RAM_CACHE_CAPACITY == RAM_TRANSLATION_CACHE_SMALL_SIZE &&
      bb_gba_jit_can_grow && bb_gba_jit_can_grow())
    pool = malloc(RETAIN_METADATA);
  retained_mode = pool != NULL;
  if (!pool)
    return malloc(size);
  ram_native_capacity = RAM_TRANSLATION_CACHE_LARGE_SIZE;
  return pool;
}

static inline unsigned retain_bucket(u32 mode)
{
  return ((mode ^ (mode >> 1)) * 2654435761U) >> 25;
}

static inline struct reuse_entry *retain_at(u32 offset)
{
  return (struct reuse_entry *)((u8 *)retained_pool + offset);
}

static RETAIN_TEXT void retain_after_reset(void)
{
  if (retain_active() && (retained_pool->reclaim || retained_pool->native_used >= RETAIN_RECLAIM)) {
    /* All dispatch entries and incoming RAM links are invalidated by this
     * logical reset. Keep the oldest native prefix in place and reclaim
     * the tail so recently added variants cannot displace the whole pool. */
    u32 next = sizeof(*retained_pool), native = 0;
    memset(retained_pool->buckets, 0, sizeof(retained_pool->buckets));
    while (next < retained_pool->metadata_used) {
      struct reuse_entry *entry = retain_at(next);
      u32 end = entry->native_offset - RETAIN_RAM_START + entry->native_size;
      if (end > RETAIN_KEEP_NATIVE || entry->next_oldest > RETAIN_KEEP_METADATA)
        break;
      u32 bucket = retain_bucket(entry->pc_mode);
      entry->next_bucket = retained_pool->buckets[bucket];
      retained_pool->buckets[bucket] = next;
      next = entry->next_oldest;
      native = end;
    }
    retained_pool->metadata_used = next;
    retained_pool->native_used = native;
    retained_pool->reclaim = false;
    RETAIN_COUNT(reclaims);
  }
}

static inline const u8 *retain_source(u32 pc)
{
  return memory_map_read[pc >> 15] + (pc & 0x7fff);
}

static inline bool retain_source_matches(const u8 *source, const u8 *saved, u32 size, bool thumb)
{
  return thumb ? !memcmp(source, saved, size) : reuse_equal_words(source, saved, size);
}

static RETAIN_TEXT const struct reuse_entry *retain_lookup(u32 pc, bool thumb)
{
  u32 mode = pc | thumb;
  unsigned width = thumb ? 2 : 4;
  const u8 *source = retain_source(pc);
  const block_data_type *scratch = reuse_scratch();
  const u8 *limit = &ram_translation_cache[
    RAM_CACHE_CAPACITY - TRANSLATION_CACHE_LIMIT_THRESHOLD -
    (0x10000 - ram_block_tag) / 2 * sizeof(ramtag_type)];
  if (ram_translation_ptr >= limit)
    return NULL;

  RETAIN_COUNT(lookups);
  for (u32 offset = retained_pool->buckets[retain_bucket(mode)]; offset;) {
    const struct reuse_entry *entry = retain_at(offset);
    const u8 *saved = (const u8 *)(entry->exits + entry->exit_count);
    if (entry->pc_mode == mode && entry->native_size <= (u32)(limit - ram_translation_ptr) &&
        entry->terminal_cycle == scratch[entry->source_size / width - 1].update_cycles &&
        retain_source_matches(source, saved, entry->source_size, thumb))
      return entry;
    offset = entry->next_bucket;
  }
  return NULL;
}

static inline void retain_set_dispatch(u32 pc, bool thumb, u32 offset)
{
  ramtag_type *tag = get_ram_tag(address16(iwram, pc & 0x7fff));
  if (thumb)
    tag->offset_thumb = offset + block_prologue_size;
  else
    tag->offset_arm = offset + block_prologue_size;
}

/* Match the template publisher's tags, cycle markers and deferred exits.
 * Its original inline body stays in the pinned slot. */
static inline __attribute__((always_inline)) bool reuse_restore_state(u32 pc, bool thumb,
    const struct reuse_entry *entry, const u8 *cycles, u8 *address)
{
  u32 start = pc & 0x7fff;
  unsigned width = thumb ? 2 : 4;
  u32 instructions = entry->source_size / width;
  /* A branch terminator can leave its cycle marker unchanged. Preserve
   * these scratch markers because the next block can read them. */
  block_data_type *scratch = reuse_scratch();
  if (thumb) {
    for (u32 i = 0; i < instructions; i++) {
      u32 at = start + i * 2;
      if (!address16(iwram, at))
        address16(iwram, at) = CODE_TAG_BLOCK16;
      scratch[i].update_cycles = cycles[i];
    }
  } else {
    for (u32 i = 0; i < instructions; i++) {
      u32 at = start + i * 4;
      if (!address32(iwram, at))
        address32(iwram, at) = CODE_TAG_BLOCK32;
      scratch[i].update_cycles = cycles[i];
    }
  }
  iwram_code_min = MIN(start, iwram_code_min);
  iwram_code_max = MAX(start + entry->source_size - width, iwram_code_max);
  for (unsigned i = 0; i < entry->exit_count; i++) {
    if (!defer_external_exit(address + entry->exits[i].offset, entry->exits[i].target, thumb))
      return false;
  }
  return true;
}

static RETAIN_TEXT bool retain_hit(u32 pc, bool thumb, const struct reuse_entry *entry)
{
  const u8 *saved = (const u8 *)(entry->exits + entry->exit_count);
  if (!reuse_restore_state(pc, thumb, entry, saved + entry->source_size,
                           ram_translation_cache + entry->native_offset))
    return false;
  /* Advance the ordinary allocator as a fresh emitter would. Its reserved
   * span has no entry into it, so it requires no publication. */
  if (stable_ram_end == ram_translation_ptr)
    stable_ram_end += entry->native_size;
  ram_translation_ptr += entry->native_size;
  retain_set_dispatch(pc, thumb, entry->native_offset);
  RETAIN_COUNT(hits);
  return true;
}

static RETAIN_TEXT bool retain_relocatable(const u8 *source, u32 size, bool thumb)
{
  /* SWI can emit a PC-relative native call to the division helpers. Internal
   * native branches move with their block and external exits are deferred.
   * The other native helpers use the table relative to the register base. */
  if (thumb) {
    for (u32 i = 1; i < size; i += 2)
      if (source[i] == 0xdf)
        return false;
  } else {
    for (u32 i = 3; i < size; i += 4)
      if ((source[i] & 0x0f) == 0x0f)
        return false;
  }
  return true;
}

static RETAIN_TEXT void retain_remember(u32 pc, u32 end, bool thumb, const u8 *address,
                                      u32 first_exit, u8 terminal_cycle)
{
  if (end <= pc || (end - 1) >> 15 != pc >> 15)
    return;
  u32 size = end - pc;
  const u8 *source = retain_source(pc);
  if (!retain_relocatable(source, size, thumb)) {
    RETAIN_COUNT(refused_swi);
    return;
  }
  u32 bytes = ram_translation_ptr - address;
  u32 exits = deferred_exit_count - first_exit;
  u32 instructions = size / (thumb ? 2 : 4);
  u32 record = (sizeof(struct reuse_entry) + exits * sizeof(struct reuse_exit) + size + instructions + 3) & ~3U;
  if (bytes > RETAIN_RECLAIM - retained_pool->native_used ||
      record > RETAIN_METADATA - retained_pool->metadata_used) {
    retained_pool->reclaim = true;
    return;
  }

  u32 entry_offset = retained_pool->metadata_used;
  struct reuse_entry *entry = retain_at(entry_offset);
  u32 native_offset = RETAIN_RAM_START + retained_pool->native_used;
  u8 *native = ram_translation_cache + native_offset;
  memcpy(native, address, bytes);
  ram_jit_written = true;
  u32 bucket = retain_bucket(pc | thumb);
  entry->next_bucket = retained_pool->buckets[bucket];
  /* Retained entries use the template's age link as the next packed record. */
  entry->next_oldest = entry_offset + record;
  entry->pc_mode = pc | thumb;
  entry->native_offset = native_offset;
  entry->native_size = bytes;
  entry->source_size = size;
  entry->exit_count = exits;
  entry->terminal_cycle = terminal_cycle;
  for (u32 i = 0; i < exits; ++i) {
    deferred_exit_type *exit = &deferred_exits[first_exit + i];
    u32 offset = exit->branch_source - address;
    entry->exits[i] = (struct reuse_exit){exit->branch_target, offset};
    exit->branch_source = native + offset;
  }
  u8 *saved = (u8 *)(entry->exits + exits);
  memcpy(saved, source, size);
  const block_data_type *scratch = reuse_scratch();
  for (u32 i = 0; i < instructions; ++i)
    saved[size + i] = scratch[i].update_cycles;
  retained_pool->buckets[bucket] = entry_offset;
  retained_pool->metadata_used += record;
  retained_pool->native_used += bytes;
  retain_set_dispatch(pc, thumb, native_offset);
  RETAIN_COUNT(remembers);
#ifdef BB_GBA_TRIAL_RETAIN_DIAGNOSTIC
  gba_retain_peak_native = MAX(gba_retain_peak_native, retained_pool->native_used);
  gba_retain_peak_metadata = MAX(gba_retain_peak_metadata, retained_pool->metadata_used);
#endif
}

reuse_scan(arm, retain_scan_arm, RETAIN_TEXT)
reuse_scan(thumb, retain_scan_thumb, RETAIN_TEXT)

static RETAIN_TEXT bool retain_build(u32 pc, bool thumb, bool (*emit)(u32, bool))
{
  if (!REUSE_ELIGIBLE(pc))
    return emit(pc, true);
  const struct reuse_entry *entry = retain_lookup(pc, thumb);
  if (entry)
    return retain_hit(pc, thumb, entry);

  u8 *address = ram_translation_ptr;
  u32 first_exit = deferred_exit_count;
  u32 end = thumb ? retain_scan_thumb(pc) : retain_scan_arm(pc);
  u32 instructions = (end - pc) / (thumb ? 2 : 4);
  u8 terminal = reuse_scratch()[instructions - 1].update_cycles;
  if (!emit(pc, true))
    return false;
  retain_remember(pc, end, thumb, address, first_exit, terminal);
  return true;
}


static RETAIN_TEXT bool retain_build_entry(u32 pc, bool thumb, bool (*emit)(u32, bool))
{
  if (!retain_active())
    return thumb ? reuse_build_thumb(pc) : reuse_build_arm(pc);

  if (!retained_pool->metadata_used)
    retained_pool->metadata_used = sizeof(*retained_pool);
  reuse_divert = false;
  bool built = retain_build(pc, thumb, emit);
  reuse_divert = reuse_pool != NULL;
  return built;
}

static RETAIN_TEXT bool retain_build_arm(u32 pc)
{
  return retain_build_entry(pc, false, translate_block_arm);
}

static RETAIN_TEXT bool retain_build_thumb(u32 pc)
{
  return retain_build_entry(pc, true, translate_block_thumb);
}
