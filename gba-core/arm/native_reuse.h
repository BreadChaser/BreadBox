/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Non-executable copies of IWRAM translations, captured before linking.
 * Included by cpu_threaded.c to use its existing tag and exit machinery. */
/* Size-optimized so it fits an existing alignment hole (core-first.ld):
 * with it, no trunk code or data address moves. Host builds use the same
 * optimization, so host tests run the code the device runs. */
#ifdef _3DS
#define REUSE_TEXT __attribute__((section(".gba_reuse.text"), optimize("Os")))
#define REUSE_STATE __attribute__((section(".gba_reuse.bss")))
#else
#define REUSE_TEXT __attribute__((optimize("Os")))
#define REUSE_STATE
#endif

enum {
  REUSE_BUDGET = 640 * 1024,
  REUSE_MIN_BUDGET = 384 * 1024,
  REUSE_BUDGET_STEP = 128 * 1024,
  REUSE_BUCKETS = 512,
  REUSE_ALIGNMENT = 4,
  REUSE_WINDOW = 60,
  REUSE_ENABLE = 32 * REUSE_WINDOW,
  REUSE_DISABLE = 8 * REUSE_WINDOW,
  REUSE_LOW_WINDOWS = 5,
  REUSE_COOLDOWN = 600 / REUSE_WINDOW,
};

struct reuse_exit {
  u32 target;
  u32 offset;
};

struct reuse_entry {
  u32 next_bucket, next_oldest;
  u32 pc_mode, native_offset;
  u32 native_size;
  u16 source_size, exit_count;
  u8 terminal_cycle;
  /* Exits, aligned native bytes, guest bytes, then cycle markers. */
  struct reuse_exit exits[];
};

struct reuse_pool {
  u32 buckets[REUSE_BUCKETS];
  u32 oldest, newest, end;
};

static REUSE_STATE u32 reuse_ram_flushes, reuse_prev_flushes, reuse_capacity_flushes, reuse_prev_capacity;
static REUSE_STATE u32 reuse_last_frame, reuse_budget;
static REUSE_STATE unsigned reuse_frames, reuse_low_windows, reuse_cooldown;

#ifdef BB_VERIFY_NATIVE_REUSE
unsigned gba_reuse_verify_hits[2];
unsigned gba_reuse_verify_active_flushes;
bool gba_reuse_verify_corrupt_next;
size_t gba_reuse_verify_refuse_above;
bool gba_reuse_verify_active(void)
{
  return reuse_pool != NULL;
}
u32 gba_reuse_verify_budget(void)
{
  return reuse_pool ? reuse_budget : 0;
}
#endif

#if RETAIN_RAM_JIT
static void *retain_or_template_alloc(u32 size) __attribute__((malloc, noipa));
#endif

static REUSE_TEXT void *reuse_pool_alloc(u32 size)
{
#ifdef BB_VERIFY_NATIVE_REUSE
  if (gba_reuse_verify_refuse_above && size > gba_reuse_verify_refuse_above)
    return NULL;
#endif
#if RETAIN_RAM_JIT
  return retain_or_template_alloc(size);
#else
  return malloc(size);
#endif
}

static REUSE_TEXT void reuse_clear(void)
{
  free(reuse_pool);
  reuse_pool = NULL;
  reuse_divert = false;
  reuse_frames = reuse_low_windows = reuse_cooldown = 0;
  reuse_prev_flushes = reuse_ram_flushes;
  reuse_prev_capacity = reuse_capacity_flushes;
  reuse_last_frame = frame_counter;
}

static REUSE_TEXT void reuse_observe_frame(void)
{
  reuse_frames += frame_counter - reuse_last_frame;
  reuse_last_frame = frame_counter;
  if (reuse_frames < REUSE_WINDOW)
    return;
  reuse_frames = 0;
  u32 flushes = reuse_ram_flushes - reuse_prev_flushes;
  u32 capacity = reuse_capacity_flushes - reuse_prev_capacity;
  reuse_prev_flushes = reuse_ram_flushes;
  reuse_prev_capacity = reuse_capacity_flushes;
  u32 writes = flushes > capacity ? flushes - capacity : 0;

  if (reuse_pool) {
    reuse_low_windows = writes < REUSE_DISABLE ? reuse_low_windows + 1 : 0;
    if (reuse_low_windows == REUSE_LOW_WINDOWS) {
      reuse_clear();
      reuse_cooldown = REUSE_COOLDOWN;
    }
    return;
  }
  if (reuse_cooldown) {
    reuse_cooldown--;
    return;
  }
  if (writes >= REUSE_ENABLE && !translation_gate_targets &&
      cheat_master_hook == ~0U) {
    /* Late in a session the heap may lack one 640 KiB block. Smaller pools
     * keep most repeats: on Noon's host replay 512 KiB kept 80% of the
     * reuse hits and 384 KiB 57% (256 KiB only 20%). */
    for (u32 size = REUSE_BUDGET; !reuse_pool && size >= REUSE_MIN_BUDGET;
         size -= REUSE_BUDGET_STEP) {
      reuse_pool = reuse_pool_alloc(size);
      reuse_budget = size;
    }
    if (reuse_pool) {
      memset(reuse_pool, 0, sizeof(*reuse_pool));
      reuse_divert = true;
    } else
      reuse_cooldown = REUSE_COOLDOWN;
  }
}

REUSE_TEXT u32 gba_reuse_run(u32 cycles)
{
  reuse_observe_frame();
  return execute_arm_translate(cycles);
}

static REUSE_TEXT u32 reuse_bucket(u32 pc_mode, u32 offset)
{
  u32 mixed = (pc_mode >> 1) ^ (offset >> 2) ^ (pc_mode & 1);
  return (mixed * 2654435761U) >> 23;
}

static REUSE_TEXT struct reuse_entry *reuse_at(u32 offset)
{
  return (struct reuse_entry *)((u8 *)(reuse_pool + 1) + offset);
}

static REUSE_TEXT void reuse_evict(void)
{
  const struct reuse_entry *entry = reuse_at(reuse_pool->oldest);
  u32 bucket = reuse_bucket(entry->pc_mode, entry->native_offset);
  u32 *link = &reuse_pool->buckets[bucket];
  while (*link != reuse_pool->oldest)
    link = &reuse_at(*link)->next_bucket;
  *link = entry->next_bucket;
  reuse_pool->oldest = entry->next_oldest;
  if (!reuse_pool->oldest)
    reuse_pool->newest = reuse_pool->end = 0;
}

static REUSE_TEXT struct reuse_entry *reuse_allocate(u32 size, u32 pc_mode, u32 native_offset)
{
  const u32 limit = reuse_budget - sizeof(*reuse_pool);
  size = (size + REUSE_ALIGNMENT - 1) & ~(REUSE_ALIGNMENT - 1);
  if (size > limit - REUSE_ALIGNMENT)
    return NULL;

  u32 offset;
  for (;;) {
    offset = reuse_pool->end ? reuse_pool->end : REUSE_ALIGNMENT;
    u32 start = reuse_pool->oldest;
    if (start < offset && size > limit - offset)
      offset = REUSE_ALIGNMENT;
    if (!start || (offset < start ? size <= start - offset : offset > start))
      break;
    reuse_evict();
  }

  struct reuse_entry *entry = reuse_at(offset);
  u32 bucket = reuse_bucket(pc_mode, native_offset);
  entry->next_bucket = reuse_pool->buckets[bucket];
  entry->next_oldest = 0;
  entry->pc_mode = pc_mode;
  entry->native_offset = native_offset;
  reuse_pool->buckets[bucket] = offset;
  if (reuse_pool->newest)
    reuse_at(reuse_pool->newest)->next_oldest = offset;
  else
    reuse_pool->oldest = offset;
  reuse_pool->newest = offset;
  reuse_pool->end = offset + size;
  return entry;
}

/* Canonical IWRAM only. Its fetch costs are fixed and its tags and bytes
 * have contiguous spans. */
#define REUSE_ELIGIBLE(pc) ((pc) >= 0x03000000 && (pc) < 0x03007ff0 && \
                           !translation_gate_targets && cheat_master_hook == ~0U)

static REUSE_TEXT bool reuse_eligible(u32 pc)
{
  return REUSE_ELIGIBLE(pc);
}

static inline block_data_type *reuse_scratch(void)
{
  /* Keep GCC from increasing the alignment of the preexisting scratch
   * table when it optimizes the new reads and writes. */
  block_data_type *table = block_data;
  __asm__("" : "+r"(table));
  return table;
}

static REUSE_TEXT const struct reuse_entry *reuse_lookup(u32 pc, bool thumb)
{
  const block_data_type *scratch = reuse_scratch();
  u32 offset = ram_translation_ptr - ram_translation_cache;
  u32 mode = pc | thumb;
  u32 bucket = reuse_bucket(mode, offset);
  const u8 *source = memory_map_read[pc >> 15] + (pc & 0x7fff);
  u8 *limit = &ram_translation_cache[
    RAM_CACHE_CAPACITY - TRANSLATION_CACHE_LIMIT_THRESHOLD -
    (0x10000 - ram_block_tag) / 2 * sizeof(ramtag_type)];
  if (ram_translation_ptr >= limit)
    return NULL;

  for (u32 next = reuse_pool->buckets[bucket]; next;) {
    const struct reuse_entry *entry = reuse_at(next);
    const u8 *saved = (const u8 *)(entry->exits + entry->exit_count);
    if (entry->pc_mode == mode && entry->native_offset == offset &&
        entry->native_size <= (u32)(limit - ram_translation_ptr) &&
        entry->terminal_cycle == scratch[entry->source_size / (thumb ? 2 : 4) - 1].update_cycles &&
        !memcmp(source, saved + entry->native_size, entry->source_size)) {
      return entry;
    }
    next = entry->next_bucket;
  }
  return NULL;
}

static REUSE_TEXT void reuse_remember(u32 pc, u32 end, bool thumb, const u8 *address,
                           u32 first_exit, u8 terminal_cycle)
{
  if ((end - 1) >> 15 != pc >> 15 || end <= pc)
    return;
  u32 source_size = end - pc;
  u32 instructions = source_size / (thumb ? 2 : 4);
  u32 native_size = ram_translation_ptr - address;
  u32 count = deferred_exit_count - first_exit;
  u32 size = sizeof(struct reuse_entry) + count * sizeof(struct reuse_exit) +
             source_size + native_size + instructions;
  struct reuse_entry *entry = reuse_allocate(size, pc | thumb, address - ram_translation_cache);
  if (!entry)
    return;

  entry->source_size = source_size;
  entry->native_size = native_size;
  entry->exit_count = count;
  entry->terminal_cycle = terminal_cycle;
  for (u32 i = 0; i < count; i++) {
    const deferred_exit_type *exit = &deferred_exits[first_exit + i];
    entry->exits[i] = (struct reuse_exit){exit->branch_target, exit->branch_source - address};
  }

  u8 *saved = (u8 *)(entry->exits + count);
  memcpy(saved, address, native_size);
  memcpy(saved + native_size, memory_map_read[pc >> 15] + (pc & 0x7fff), source_size);
  u8 *cycles = saved + source_size + native_size;
  const block_data_type *scratch = reuse_scratch();
  for (u32 i = 0; i < instructions; i++)
    cycles[i] = scratch[i].update_cycles;
}

#if STABLE_RAM_JIT
/* Templates and their native spans are word-aligned. Compare four words
 * together so unchanged code takes one loop branch per 16 bytes. */
static inline __attribute__((always_inline)) bool reuse_equal_words(const u8 *destination,
                                                                   const u8 *source, u32 bytes)
{
  const u32 *a = (const u32 *)destination, *b = (const u32 *)source;
  while (bytes >= 16) {
    if ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]))
      return false;
    a += 4;
    b += 4;
    bytes -= 16;
  }
  for (u32 i = 0; i < bytes / 4; ++i)
    if (a[i] != b[i])
      return false;
  return true;
}

static __attribute__((section(".sys.gba.text.reuse_copy_native"), optimize("Os"), noipa))
void reuse_copy_native(u8 *address, const u8 *saved, const struct reuse_entry *entry)
{
  u32 start = 0;
  for (unsigned i = 0; i < entry->exit_count; i++) {
    u32 branch = entry->exits[i].offset;
    if (branch < start || branch >= entry->native_size || branch % sizeof(u32) ||
        entry->native_size - branch < sizeof(u32)) {
      memcpy(address, saved, entry->native_size);
      ram_jit_written = true;
      return;
    }
    if (ram_jit_written || !reuse_equal_words(address + start, saved + start, branch - start)) {
      memcpy(address + start, saved + start, branch - start);
      ram_jit_written = true;
    }
    /* The deferred linker writes the target. Until then its condition and
     * opcode are the only bits that need to match the saved template. */
    if ((address32(address, branch) ^ address32(saved, branch)) & 0xff000000u) {
      address32(address, branch) = address32(saved, branch);
      ram_jit_written = true;
    }
    start = branch + sizeof(u32);
  }
  if (ram_jit_written || !reuse_equal_words(address + start, saved + start, entry->native_size - start)) {
    memcpy(address + start, saved + start, entry->native_size - start);
    ram_jit_written = true;
  }
  if (stable_ram_end == address)
    stable_ram_end += entry->native_size;
}
#endif

#if RETAIN_RAM_JIT
#define reuse_defer_exit defer_external_exit_inline
#else
#define reuse_defer_exit defer_external_exit
#endif

static REUSE_TEXT bool reuse_publish(u32 pc, bool thumb, const struct reuse_entry *entry)
{
  u8 *address = ram_translation_ptr;
  const u8 *saved = (const u8 *)(entry->exits + entry->exit_count);
#if STABLE_RAM_JIT
  reuse_copy_native(address, saved, entry);
#ifdef _3DS
  /* Keep the remaining functions at their reviewed cache offsets. */
  __asm__ volatile("nop");
#endif
#else
  memcpy(address, saved, entry->native_size);
#endif
  u32 start = pc & 0x7fff;
  unsigned width = thumb ? 2 : 4;
  u32 instructions = entry->source_size / width;
  /* A branch terminator can leave its cycle marker unchanged. Preserve
   * these scratch markers because the next block can read them. */
  const u8 *cycles = saved + entry->source_size + entry->native_size;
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
    if (!reuse_defer_exit(address + entry->exits[i].offset, entry->exits[i].target, thumb))
      return false;
  }
  ram_translation_ptr += entry->native_size;
  return true;
}

/* A miss scans again only while reuse is active, keeping the ordinary
 * emitter unchanged. Use exactly its block-ending rules without writing tags. */
#define reuse_scan(type, name, text)                                                      \
static text u32 name(u32 pc)                                           \
{                                                                             \
  u32 opcode = 0, last_opcode, condition, branch_target;                        \
  u32 block_end_pc = pc, block_exit_position = 0;                              \
  u32 pc_region = pc >> 15, new_pc_region;                                     \
  u8 *pc_address_block = memory_map_read[pc_region];                           \
  s32 block_data_position = 0, i;                                             \
  block_data_type block_data[MAX_BLOCK_SIZE] __attribute__((unused));                                  \
  block_exit_type block_exits[MAX_EXITS];                                      \
  scan_block(type, no);                                                       \
  return block_end_pc;                                                        \
}

reuse_scan(arm, reuse_scan_arm, REUSE_TEXT)
reuse_scan(thumb, reuse_scan_thumb, REUSE_TEXT)

#ifdef BB_VERIFY_NATIVE_REUSE
static REUSE_TEXT bool reuse_verify(u32 pc, bool thumb, const struct reuse_entry *entry)
{
  u8 tags[0x8000], emitted_tags[0x8000];
  u8 original_cycles[MAX_BLOCK_SIZE], emitted_cycles[MAX_BLOCK_SIZE];
  u8 *address = ram_translation_ptr;
  u32 before_count = deferred_exit_count;
  u32 old_min = iwram_code_min, old_max = iwram_code_max;
  memcpy(tags, iwram, sizeof(tags));
  for (u32 i = 0; i < MAX_BLOCK_SIZE; i++)
    original_cycles[i] = block_data[i].update_cycles;
  bool built = thumb ? translate_block_thumb(pc, true) : translate_block_arm(pc, true);
  u8 *saved = (u8 *)(entry->exits + entry->exit_count);
  if (gba_reuse_verify_corrupt_next) {
    gba_reuse_verify_corrupt_next = false;
    saved[0] ^= 1;
  }
  if (!built || ram_translation_ptr != address + entry->native_size ||
      memcmp(address, saved, entry->native_size) ||
      deferred_exit_count - before_count != entry->exit_count) {
    fprintf(stderr, "reuse emission PC %08x Thumb %u dst %u: built=%u native=%u/%u exits=%u/%u\n",
            pc, thumb, entry->native_offset, built,
            (u32)(ram_translation_ptr-address), entry->native_size,
            deferred_exit_count - before_count, entry->exit_count);
    u32 limit = MIN((u32)(ram_translation_ptr - address), entry->native_size);
    const u8 *expected = saved;
    for (u32 i = 0; i + 4 <= limit; i += 4) {
      if (memcmp(address+i, expected+i, 4)) {
        fprintf(stderr, "first native word delta at %u: %08x vs %08x\n", i,
                address32(address,i), address32(expected,i));
        break;
      }
    }
    abort();
  }
  for (u32 i = 0; i < entry->exit_count; i++) {
    const deferred_exit_type *exit = &deferred_exits[before_count + i];
    if (exit->branch_source != address + entry->exits[i].offset ||
        exit->branch_target != entry->exits[i].target || exit->thumb != thumb)
      abort();
  }
  u32 min = iwram_code_min, max = iwram_code_max;
  memcpy(emitted_tags, iwram, sizeof(emitted_tags));
  memcpy(iwram, tags, sizeof(tags));
  for (u32 i = 0; i < MAX_BLOCK_SIZE; i++) {
    emitted_cycles[i] = block_data[i].update_cycles;
    block_data[i].update_cycles = original_cycles[i];
  }
  iwram_code_min = old_min;
  iwram_code_max = old_max;
  ram_translation_ptr = address;
  deferred_exit_count = before_count;
  bool replayed = reuse_publish(pc, thumb, entry);
  if (!replayed || min != iwram_code_min || max != iwram_code_max)
    abort();
  if (memcmp(emitted_tags, iwram, sizeof(emitted_tags)))
    abort();
  for (u32 i = 0; i < MAX_BLOCK_SIZE; i++)
    if (block_data[i].update_cycles != emitted_cycles[i])
      abort();
  gba_reuse_verify_hits[thumb]++;
  return true;
}
#define reuse_hit reuse_verify
#else
#define reuse_hit reuse_publish
#endif

#define reuse_builder(type, is_thumb)                                        \
static REUSE_TEXT bool reuse_build_body_##type(u32 pc)                        \
{                                                                             \
  if (!reuse_eligible(pc))                                                     \
    return translate_block_##type(pc, true);                                   \
  const struct reuse_entry *entry = reuse_lookup(pc, is_thumb);                \
  if (entry)                                                                   \
    return reuse_hit(pc, is_thumb, entry);                                     \
  u8 *address = ram_translation_ptr;                                           \
  u32 first_exit = deferred_exit_count;                                        \
  u32 end = reuse_scan_##type(pc);                                             \
  u32 instructions = (end - pc) / type##_instruction_width;                    \
  u8 terminal_cycle = reuse_scratch()[instructions - 1].update_cycles;             \
  if (!translate_block_##type(pc, true))                                       \
    return false;                                                              \
  reuse_remember(pc, end, is_thumb, address, first_exit, terminal_cycle);       \
  return true;                                                                 \
}

reuse_builder(arm, false)
reuse_builder(thumb, true)

/* Entered from the translators while reuse is active; their nested calls
 * from here must translate normally. */
#if defined(_3DS) && RETAIN_RAM_JIT
/* Preserve the qualified template entry order even when the retained
 * dispatcher adds references to these two fallbacks. */
#define REUSE_ENTRY_TEXT(type) __attribute__((section(".gba_reuse.entry." #type), optimize("Os")))
#else
#define REUSE_ENTRY_TEXT(type) REUSE_TEXT
#endif
#define reuse_entry_point(type)                                              \
static REUSE_ENTRY_TEXT(type) bool __attribute__((noipa)) reuse_build_##type(u32 pc)      \
{                                                                             \
  reuse_divert = false;                                                       \
  bool built = reuse_build_body_##type(pc);                                   \
  reuse_divert = reuse_pool != NULL;                                          \
  return built;                                                               \
}

reuse_entry_point(arm)
reuse_entry_point(thumb)

#if RETAIN_RAM_JIT
#include "native_retain.h"
#endif
