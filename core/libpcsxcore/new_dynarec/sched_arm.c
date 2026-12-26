/* Reorders the finished hot code of a block inside its straight pieces so that
 * fewer instructions wait for a load (ARM11: 3 cycles, 4 as an address or a
 * shifted operand). Included by new_dynarec.c.
 *
 * Every word that is a label, a jump, or tied to its place (pc, block
 * transfers, addresses inside dynarec_local) stays where it is, so nothing
 * recorded about the block changes: a piece is only permuted. */

#define SCHED_MAX 24
#define SCHED_WINDOW 6

struct sched_op {
  u_int word;
  u_short reads, early, writes; // registers; early: needed one cycle sooner
  u_char latency, issue;
  u_char flags_in, flags_out;
  u_char is_load, is_store;
  short slot; // word in dynarec_local, SLOT_GUEST or SLOT_MAP
};
enum { SLOT_GUEST = -1, SLOT_MAP = -2 };

// Returns 0 for a word that has to stay in place.
static NDRC_HELPER_CODE int sched_decode(struct sched_op *op, u_int w)
{
  u_int rn = (w >> 16) & 15, rd = (w >> 12) & 15, rs = (w >> 8) & 15, rm = w & 15;
  u_int kind = (w >> 25) & 7, cond = w >> 28;
  op->word = w;
  op->reads = op->early = op->writes = 0;
  op->latency = op->issue = 1;
  op->flags_in = cond != 14;
  op->flags_out = op->is_load = op->is_store = 0;
  op->slot = SLOT_GUEST;
  if (cond == 15)
    return 0;
  switch (kind) {
  case 0:
    if ((w & 0x90) == 0x90) {
      if (!(w & 0x60)) { // multiplies
        if (w & (1u << 24)) return 0;
        op->early = 1u << rm | 1u << rs;
        op->writes = 1u << rn;
        op->latency = 4;
        op->issue = 2;
        if (w & (1u << 23)) {
          op->writes |= 1u << rd;
          op->latency = 5;
          op->issue = 3;
        }
        if (w & (1u << 21)) op->reads = 1u << rd | (w & (1u << 23) ? 1u << rn : 0);
        op->flags_in |= op->flags_out = (w >> 20) & 1;
        break;
      }
      // halfword and signed transfers
      if (!(w & (1u << 24)) || (w & (1u << 21)) || (!(w & (1u << 20)) && (w & 0x60) != 0x20))
        return 0;
      op->early = 1u << rn | (w & (1u << 22) ? 0 : 1u << rm);
      goto transfer;
    }
    // fallthrough
  case 1: {
    u_int code = (w >> 21) & 15, sets = (w >> 20) & 1;
    if ((code & 12) == 8 && !sets)
      return 0; // status register access
    if (kind == 0) {
      if (w & 0xff0) op->early = 1u << rm; else op->reads = 1u << rm;
      if (w & 0x10) { op->early |= 1u << rs; op->issue = 2; }
      if ((w & 0xff0) == 0x060) op->flags_in = 1; // rrx
    }
    if (code != 13 && code != 15) op->reads |= 1u << rn;
    if ((code & 12) != 8) op->writes = 1u << rd;
    if (code >= 5 && code <= 7) op->flags_in = 1;
    // a logical operation leaves some flags alone, so treat all as both
    if (sets) op->flags_in = op->flags_out = 1;
    if (op->reads & 1u << FP) return 0; // an address inside dynarec_local
    break;
  }
  case 3:
    if (w & 0x10) { // extends, saturation, parallel arithmetic
      op->early = 1u << rm | 1u << rs;
      op->reads = 1u << rn | 1u << rd;
      op->writes = 1u << rn | 1u << rd;
      if ((w & 0x0f8003f0) == 0x06800070 || (w & 0x0fff0ff0) == 0x06bf0fb0) {
        op->early = 1u << rm;
        op->reads = rn == 15 ? 0 : 1u << rn;
        op->writes = 1u << rd;
        if (rm == 15 || rd == 15) return 0;
        goto done;
      }
      return 0;
    }
    if ((w & 0xfe0) == 0x620) op->slot = SLOT_MAP;
    if (w & 0xff0 && (w & 0xff0) != 0x100) op->issue = 2;
    op->early = 1u << rm;
    // fallthrough
  case 2:
    if (!(w & (1u << 24)) || (w & (1u << 21)))
      return 0;
    op->early |= 1u << rn;
    if (rn == FP) {
      if (kind != 2 || !(w & (1u << 23))) return 0;
      op->slot = (w & 0xfff) >> 2;
      op->early = 0; // always there
    }
  transfer:
    if (w & (1u << 20)) {
      op->is_load = 1;
      op->writes = 1u << rd;
      op->latency = 3;
    }
    else {
      op->is_store = 1;
      op->reads |= 1u << rd;
    }
    break;
  default:
    return 0;
  }
  if (cond != 14)
    op->reads |= op->writes; // may leave the old value
done:
  return !((op->reads | op->early | op->writes) & 0x8000);
}

// What a run of instructions touches; another one may move above it if they
// have nothing in common.
struct sched_set {
  u_int reads, writes, slots_read, slots_written; // slots: hashed
  u_char flags_in, flags_out, guest_read, guest_written;
};

static NDRC_HELPER_CODE void sched_add(struct sched_set *s, const struct sched_op *op)
{
  s->reads |= op->reads | op->early;
  s->writes |= op->writes;
  s->flags_in |= op->flags_in;
  s->flags_out |= op->flags_out;
  if (op->slot >= 0) {
    u_int slot = 1u << (op->slot & 31);
    if (op->is_load) s->slots_read |= slot;
    if (op->is_store) s->slots_written |= slot;
  }
  else if (op->slot == SLOT_GUEST) {
    s->guest_read |= op->is_load;
    s->guest_written |= op->is_store;
  }
}

static NDRC_HELPER_CODE int sched_can_pass(const struct sched_set *s, const struct sched_op *op)
{
  if ((op->writes & (s->reads | s->writes)) || ((op->reads | op->early) & s->writes)
      || (op->flags_out && (s->flags_in | s->flags_out)) || (op->flags_in && s->flags_out))
    return 0;
  if (op->slot >= 0) {
    u_int slot = 1u << (op->slot & 31);
    return !(s->slots_written & slot) && !(op->is_store && (s->slots_read & slot));
  }
  if (op->slot == SLOT_GUEST)
    return !((op->is_load || op->is_store) && s->guest_written) && !(op->is_store && s->guest_read);
  return 1;
}

static NDRC_HELPER_CODE int sched_wait(const struct sched_op *op, const int ready[16], int t)
{
  u_int m = op->reads | op->early;
  int wait = 0;
  for (; m; m &= m - 1) {
    int r = 31 - __builtin_clz(m & -m), w = ready[r] - t + ((op->early >> r) & 1);
    if (ready[r] > 0 && w > wait)
      wait = w;
  }
  return wait;
}

// One walk: where an instruction would wait, a later independent one that
// can start now goes first.
static NDRC_HELPER_CODE void sched_piece(u_int *code, struct sched_op *op, int n)
{
  int ready[16] = { 0, }, t = 1, i, k, moved = 0;
  if (fuse_on(FUSE_HOIST))
    for (i = 1; i < n; i++) {
      // a load whose value is wanted within two instructions moves up as far
      // as those two allow
      u_int m = op[i].writes;
      int up = 0;
      if (!op[i].is_load)
        continue;
      for (k = i + 1; k < n && k <= i + 2; k++)
        if ((op[k].reads | op[k].early) & m) {
          up = 3 - (k - i) + ((op[k].early & m) != 0);
          break;
        }
      for (k = i; up > 0 && k > 0; k--, up--) {
        struct sched_set over = { 0, };
        struct sched_op load = op[k];
        sched_add(&over, &op[k-1]);
        if (op[k-1].is_load || !sched_can_pass(&over, &load))
          break;
        op[k] = op[k-1];
        op[k-1] = load;
        moved = 1;
      }
    }
  for (i = 0; i < n; i++) {
    int wait = sched_wait(&op[i], ready, t);
    if (wait) {
      struct sched_set over = { 0, };
      int best = 0;
      for (k = i + 1; k < n && k <= i + SCHED_WINDOW; k++) {
        sched_add(&over, &op[k-1]);
        if (sched_can_pass(&over, &op[k]) && !sched_wait(&op[k], ready, t)
            && (!best || (op[k].is_load && !op[best].is_load)))
          best = k;
      }
      if (best) {
        struct sched_op first = op[best];
        memmove(&op[i+1], &op[i], (best - i) * sizeof(op[0]));
        op[i] = first;
        moved = 1;
        wait = 0;
      }
    }
    t += wait;
    for (u_int m = op[i].writes; m; m &= m - 1)
      ready[31 - __builtin_clz(m & -m)] = t + op[i].issue - 1 + op[i].latency;
    t += op[i].issue;
  }
  if (moved)
    for (i = 0; i < n; i++)
      code[i] = op[i].word;
}

static NDRC_HELPER void sched_block(const struct compile_state *st, u_int *code, u_int *end, int hot_pools)
{
  int n = end - code, i, piece;
  // the space behind the block is reserved for it and still free
  u_char *label = out;
  struct sched_op op[SCHED_MAX];
  if (!fuse_on(FUSE_SCHED) || hot_pools > ARRAY_SIZE(st->pools)
      || out + n - (u_char *)code > MAX_OUTPUT_BLOCK_SIZE - 1024)
    return;
  memset(label, 0, n);
  #define MARK(p, v) do { u_int k_ = (u_int *)(p) - code; if (k_ < (u_int)n) label[k_] |= (v); } while (0)
  for (i = 0; i < st->slen; i++) {
    if (st->instr_addr[i] && (i == 0 || dops[i].bt))
      MARK(st->instr_addr[i], 1);
    if (dops[i].group_end)
      MARK(dynr2_resume[i], 1);
  }
  for (i = 0; i < st->linkcount; i++)
    if (st->link_addr[i].internal)
      MARK(st->instr_addr[(st->link_addr[i].target - st->start) >> 2], 1);
  for (i = 0; i < stubcount; i++) {
    MARK(stubs[i].addr, 1);
    MARK(stubs[i].retaddr, 1);
  }
  // The hot code's own branches (a literal that looks like one only adds a
  // needless label). Stubs come back only where was marked above.
  #define TARGET(p) ((p) + 2 + ((int)(*(p) << 8) >> 8))
  for (i = 0; i < n; i++)
    if ((code[i] & 0x0e000000) == 0x0a000000)
      MARK(TARGET(&code[i]), 1);
#ifndef NDEBUG
  for (u_int *p = end; p < (u_int *)out && st->pool_count <= ARRAY_SIZE(st->pools); p++)
    if ((*p & 0x0e000000) == 0x0a000000) {
      u_int k = TARGET(p) - code;
      for (i = 0; i < st->pool_count && !(st->pools[i].start <= p && p < st->pools[i].end); i++)
        ;
      assert(k >= (u_int)n || label[k] || i < st->pool_count);
    }
#endif
  for (i = 0; i < hot_pools; i++)
    for (u_int *p = st->pools[i].start; p < st->pools[i].end; p++)
      MARK(p, 2);
  #undef MARK
  // Pieces between labels and jumps; only one with a load can have waits.
  for (i = 0; i < n; i = piece) {
    int loads = 0, end_of_piece, k;
    for (piece = i; piece < n; piece++) {
      u_int w = code[piece];
      if ((piece > i && label[piece]) || (label[piece] & 2) || (w & 0x0e000000) == 0x0a000000)
        break;
      loads += (w & 0x0c100000) == 0x04100000 || ((w & 0x0e100090) == 0x00100090 && (w & 0x60));
    }
    end_of_piece = piece;
    if (piece == i || (piece < n && !label[piece]))
      piece++; // the jump or literal itself
    if (!loads || end_of_piece - i < 3)
      continue;
    for (k = i; i < end_of_piece; i++) {
      int fixed = !sched_decode(&op[i - k], code[i]);
      if (!fixed && i - k < SCHED_MAX - 1)
        continue;
      if (i - k > 2)
        sched_piece(&code[k], op, i - k + !fixed);
      k = i + 1;
    }
    if (i - k > 2)
      sched_piece(&code[k], op, i - k);
  }
}
