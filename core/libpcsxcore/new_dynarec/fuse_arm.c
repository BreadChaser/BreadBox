/* Shorter ARM sequences for common guest patterns. Included by new_dynarec.c.
 * Everything here only changes how an instruction is emitted: register
 * allocation, cycle accounting and exits are those of the plain sequences. */

#ifdef PSX3D_SIM // simulator only: switch single patterns off to bisect
static int fuse_mask = -1;
static int fuse_on(int bit)
{
  if (fuse_mask < 0) {
    const char *s = getenv("NDRC_FUSE");
    fuse_mask = s ? strtol(s, NULL, 0) : 0x7fffffff;
  }
  return (fuse_mask >> bit) & 1;
}
#endif

static NDRC_HELPER void set_emit_cond(u_int cond)
{
  u_int *p;
  if (emit_cond_now)
    for (p = emit_cond_from; p < (u_int *)out; p++) {
      assert(*p >> 28 == COND_AL);
      *p ^= (COND_AL ^ (emit_cond_now - 1)) << 28;
    }
  emit_cond_now = cond == COND_AL ? 0 : cond + 1;
  emit_cond_from = (u_int *)out;
}

/* Trapping ADD/SUB/ADDI with the destination also an operand: write it at
 * once and let the overflow stub (almost never taken) compute the old value
 * back. */
enum overflow_undo { UNDO_NONE, UNDO_IMM, UNDO_SUB, UNDO_ADD, UNDO_RSB };

static NDRC_HELPER void overflow_undo(const struct regstat *i_regs, int i, enum overflow_undo undo)
{
  int t = get_reg_w(i_regs->regmap, dops[i].rt1);
  int s1 = get_reg(i_regs->regmap, dops[i].rs1);
  int s2 = get_reg(i_regs->regmap, dops[i].rs2);
  switch (undo) {
    case UNDO_NONE: break;
    case UNDO_IMM: emit_addimm(t, -cinfo[i].imm, t); break;
    case UNDO_SUB: emit_sub(t, t == s1 ? s2 : s1, t); break;
    case UNDO_ADD: emit_add(t, s2, t); break;
    case UNDO_RSB: emit_sub(s1, t, t); break;
  }
}

/* An instruction whose result decides the next branch can wait for it: SLT and
 * its variants, if nobody else wants the result, become the branch's compare;
 * simple arithmetic then sets the flags itself. Sets slt_fused on both. */
static int slt_special_loop(struct compile_state *st, int k);
static int internal_branch(struct compile_state *st, int addr);
static void store_regs_bt(struct compile_state *st, signed char i_regmap[], uint64_t i_dirty, int addr);
static void load_regs_bt(struct compile_state *st, signed char i_regmap[], uint64_t i_dirty, int addr);

static NDRC_HELPER_CODE int slt_operand_kept(int hr, int i, int k)
{
  int j, r = regs[i].regmap[hr];
  for (j = i; j <= k; j++)
    if (regs[j].regmap[hr] != r || (j > i && regs[j].regmap_entry[hr] != r)
        || ((regs[j].isconst | regs[j].wasconst) >> hr) & 1)
      return 0;
  return branch_regs[k].regmap[hr] == r;
}

static NDRC_HELPER void slt_plan(struct compile_state *st)
{
  int i, j, k;
  for (i = 0; i < st->slen; i++)
    dops[i].slt_fused = 0;
  if (!fuse_on(FUSE_SLT))
    return;
  for (i = 0; i + 2 < st->slen; i++) {
    int is_reg = dops[i].itype == ALU && (dops[i].opcode2 == 0x2a || dops[i].opcode2 == 0x2b);
    int is_imm = dops[i].itype == IMM16 && (dops[i].opcode == 0x0a || dops[i].opcode == 0x0b);
    int rt = dops[i].rt1, a, b = -1, t, is_slt = is_reg || is_imm;
    if (!is_slt && fuse_on(FUSE_FLAGS)) {
      is_reg = dops[i].itype == ALU && !dops[i].may_except && dops[i].opcode2 != 0x27;
      is_imm = (dops[i].itype == IMM16 && dops[i].opcode != 0x0f && !dops[i].may_except)
        || (dops[i].itype == SHIFTIMM && cinfo[i].imm);
    }
    if (!(is_reg || is_imm) || !rt || dops[i].is_ds || !dops[i].rs1 || (is_reg && !dops[i].rs2))
      continue;
    k = dops[i+1].is_jump ? i + 1 : i + 2;
    if (k + 2 >= st->slen || !dops[k].ooo || dops[k].is_ds
        || !(dops[k].itype == CJUMP ? (dops[k].opcode == 4 || dops[k].opcode == 5)
             && ((dops[k].rs1 == rt && !dops[k].rs2) || (dops[k].rs2 == rt && !dops[k].rs1))
           : dops[k].itype == SJUMP && !is_slt && dops[k].rs1 == rt && !dops[k].rt1))
      continue;
    // the result must be dead on both ways out, the delay slot included
    if (!is_slt)
      ;
    else if (!((st->branch_unneeded_reg[k] >> rt) & 1) || !internal_branch(st, cinfo[k].ba)
        || !((st->unneeded_reg[(cinfo[k].ba - st->start) >> 2] & st->unneeded_reg[k+2]) >> rt & 1))
      continue;
    t = get_reg(regs[i].regmap, rt);
    a = get_reg(regs[i].regmap, dops[i].rs1);
    if (is_reg)
      b = get_reg(regs[i].regmap, dops[i].rs2);
    if (t < 0 || a < 0 || (is_reg && b < 0))
      continue;
    if (!slt_operand_kept(a, i, k) || (b >= 0 && !slt_operand_kept(b, i, k)) || !slt_operand_kept(t, i, k))
      continue;
    for (j = i + 1; j <= k + 1; j++) {
      if (dops[j].bt || dops[j].may_except || dops[j].is_exception)
        break;
      if (j > k)
        ;
      else if (!((regs[j].wasdirty >> t) & 1) || !((regs[j].dirty >> t) & 1))
        break; // the stale value would be written back
      if (j == k)
        continue;
      switch (dops[j].itype) {
        case NOP: case ALU: case IMM16: case SHIFT: case SHIFTIMM: case LOAD:
        case STORE: case C2LS: case COP2: break;
        default: goto no;
      }
      // a store to a known address may leave the block (store_assemble)
      if (dops[j].is_store) {
        int s = get_reg(regs[j > k ? k : j].regmap, dops[j].rs1);
        if (dops[j].rs1 == 0 || s < 0 || (((regs[j > k ? k : j].wasconst | regs[j].wasconst) >> s) & 1))
          break;
      }
      if (dops[j].rs1 == rt || dops[j].rs2 == rt || dops[j].rt1 == rt || dops[j].rt2 == rt
          || dops[j].rt1 == dops[i].rs1 || dops[j].rt2 == dops[i].rs1
          || (is_reg && (dops[j].rt1 == dops[i].rs2 || dops[j].rt2 == dops[i].rs2)))
        break;
    }
    if (j <= k + 1 || !((branch_regs[k].dirty >> t) & 1) || !((regs[i].dirty >> t) & 1))
      continue;
    if (dops[k].itype == CJUMP && slt_special_loop(st, k))
      continue;
    dops[i].slt_fused = dops[k].slt_fused = 1;
  no:;
  }
}

static NDRC_HELPER_CODE int slt_fused_index(int k)
{
  return dops[k-1].slt_fused ? k - 1 : k - 2;
}

static NDRC_HELPER_CODE int slt_is_compare(int i)
{
  return dops[i].itype == IMM16 ? dops[i].opcode == 0x0a || dops[i].opcode == 0x0b
    : dops[i].itype == ALU && (dops[i].opcode2 == 0x2a || dops[i].opcode2 == 0x2b);
}

static NDRC_HELPER_CODE void slt_fused_emit(int i)
{
  dops[i].slt_fused = 0;
  switch (dops[i].itype) {
    case IMM16: imm16_assemble(i, &regs[i], 0); break;
    case SHIFTIMM: shiftimm_assemble(i, &regs[i]); break;
    default: alu_assemble(i, &regs[i], 0); break;
  }
  dops[i].slt_fused = 1;
}

// Postponed arithmetic: do it now and leave Z and N of the result.
static NDRC_HELPER int emit_fused_flags(int k)
{
  u_char *start = out;
  if (!dops[k].slt_fused || slt_is_compare(slt_fused_index(k)))
    return 0;
  int i = slt_fused_index(k);
  slt_fused_emit(i);
  u_int word = *(u_int *)start;
  if (out - start == 4 && !(word & 0x0c100000) && (word & 0x02000000 || (word & 0x90) != 0x90))
    *(u_int *)start |= 1u << 20;
  else {
    int t = get_reg(regs[i].regmap, dops[i].rt1);
    emit_test(t, t);
  }
  return 1;
}

// The compare alone; LT (CC when unsigned) means the result would be 1.
static NDRC_HELPER int slt_fused_compare(int k)
{
  int i = slt_fused_index(k);
  int a = get_reg(regs[i].regmap, dops[i].rs1);
  if (dops[i].itype == IMM16) {
    emit_cmpimm(a, cinfo[i].imm);
    return dops[i].opcode == 0x0b;
  }
  emit_cmp(a, get_reg(regs[i].regmap, dops[i].rs2));
  return dops[i].opcode2 == 0x2b;
}

// The cycle stub leaves with every register in memory, the result included.
static NDRC_HELPER void slt_fused_materialize(int k)
{
  slt_fused_emit(slt_fused_index(k));
}

/* Which GTE data registers are known to hold their sign or zero extended
 * value in memory at this point, so that reading them needs no conversion. */
#define GTE_NORM_MASK 0xf0faau // 1 3 5 7 8-11 16-19

static NDRC_HELPER void gte_norm_written(u_int copr)
{
  gte_norm &= ~(1u << copr);
  if (copr == 28)
    gte_norm &= ~0xe00u;
}

static NDRC_HELPER void gte_norm_after_op(const void *handler)
{
  // RTPS and RTPT fall back to C on overflow, and the C handlers write only
  // the low halves: nothing is known after them. (The rotation MVMVA route
  // always stores whole words, see c2op_assemble.)
  if (handler != gteNCLIP_arm && handler != gteNCLIP_nf_armv6)
    gte_norm = 0;
}

static NDRC_HELPER int gte_ignores_opcode(const void *handler)
{
  return handler == gteRTPS_sf1lm0_arm || handler == gteRTPS_sf1lm0_nf_arm
    || handler == gteRTPT_sf1lm0_arm || handler == gteRTPT_sf1lm0_nf_arm
    || handler == gteNCLIP_arm || handler == gteNCLIP_nf_armv6;
}

/* DIV/DIVU through the shared unrolled divider (linkage_arm.S):
 * r0 = dividend, r1 = divisor -> r0 = remainder, r1 = quotient; r2, r3 and lr
 * are lost. */
void ndrc_div(void);
void ndrc_divu(void);

static NDRC_HELPER void emit_divide(int i, const struct regstat *i_regs)
{
  int d1 = get_reg(i_regs->regmap, dops[i].rs1);
  int d2 = get_reg(i_regs->regmap, dops[i].rs2);
  int lo = get_reg(i_regs->regmap, LOREG);
  int hi = get_reg(i_regs->regmap, HIREG);
  u_int saved = get_host_reglist(i_regs->regmap) & 0xf & ~((1u << lo) | (1u << hi));
  assert(d1 >= 0 && d2 >= 0 && lo >= 0 && hi >= 0);
  if (saved)
    save_regs_all(saved);
  pass_args(d1, d2);
  emit_far_call(dops[i].opcode2 == 0x1a ? ndrc_div : ndrc_divu);
  if (lo == 0) {
    emit_mov(0, HOST_TEMPREG);
    emit_mov(1, 0);
    emit_mov(HOST_TEMPREG, hi);
  }
  else {
    if (lo != 1)
      emit_mov(1, lo);
    if (hi != 0)
      emit_mov(0, hi);
  }
  if (saved)
    restore_regs_all(saved);
}

/* A forward branch over one or two simple instructions: run them (and the
 * register moves of either way) under the branch's condition. The cycle check
 * stays at the branch, so interrupts still land there. */
#define COND_EXEC_MAX 2
static int cond_exec_end NDRC_LATE_BSS; // branch target of the code being emitted, or 0

static NDRC_HELPER_CODE int cond_exec_simple(int i)
{
  if (dops[i].bt || dops[i].may_except || dops[i].is_exception || dops[i].is_jump || dops[i].is_ds)
    return 0;
  switch (dops[i].itype) {
    case NOP: case SHIFTIMM: case SHIFT:
      return 1;
    case ALU: // not SLT, it sets the flags
      return dops[i].opcode2 != 0x2a && dops[i].opcode2 != 0x2b;
    case IMM16:
      return dops[i].opcode != 0x0a && dops[i].opcode != 0x0b;
  }
  return 0;
}

static NDRC_HELPER void cond_exec_plan(struct compile_state *st)
{
  int i, j;
  cond_exec_end = 0;
  for (i = 0; i < st->slen; i++) {
    int t = (int)(cinfo[i].ba - st->start) >> 2;
    dops[i].cond_exec = 0;
    if (!fuse_on(FUSE_COND) || (dops[i].itype != CJUMP && dops[i].itype != SJUMP)
        || !dops[i].ooo || dops[i].is_ds || dops[i].rt1 || (!dops[i].rs1 && !dops[i].rs2)
        || (dops[i].itype == SJUMP && !dops[i].rs1)
        || !internal_branch(st, cinfo[i].ba) || t <= i + 2 || t > i + 2 + COND_EXEC_MAX
        || dops[t].is_ds || dops[i+1].rt2 == LDTMP || dops[t-1].rt2 == LDTMP)
      continue;
    for (j = i + 2; j < t; j++)
      if (!cond_exec_simple(j))
        break;
    dops[i].cond_exec = j == t;
  }
}

// Called with the inverted branch just emitted: take its condition instead.
static NDRC_HELPER void cond_exec_begin(struct compile_state *st, int i, int cc, int adj)
{
  u_int not_taken;
  out -= 4;
  not_taken = *(u_int *)out >> 28;
  set_emit_cond(not_taken ^ 1);
  if (adj)
    emit_addimm(cc, -adj, cc);
  store_regs_bt(st, branch_regs[i].regmap, branch_regs[i].dirty, cinfo[i].ba);
  load_regs_bt(st, branch_regs[i].regmap, branch_regs[i].dirty, cinfo[i].ba);
  set_emit_cond(not_taken);
  cinfo[i].exec_cond = not_taken;
  cond_exec_end = (cinfo[i].ba - st->start) >> 2;
}

static NDRC_HELPER void cond_exec_finish(void)
{
  set_emit_cond(COND_AL);
  cond_exec_end = 0;
}

// Flags that satisfy a condition, for an entry into the middle of such code.
static NDRC_HELPER void emit_flags_for(u_int cond)
{
  // NZCV of every condition; low half: the even ones (EQ CS MI VS HI GE GT AL)
  static const u_char table[8] = { 0x04, 0x02, 0x08, 0x01, 0x02, 0x80, 0x40, 0x00 };
  u_int flags = table[(cond >> 1) & 7] >> ((cond & 1) * 4) & 15;
  assem_debug("msr cpsr_f,#0x%x0000000\n", flags);
  output_w32(0xe328f200 | flags); // #flags ror 4
}

/* A taken branch that first has to store or load registers or adjust the
 * cycle count: do that and the jump under the branch's condition instead of
 * jumping around it. */
#ifndef COND_FIXUPS_MAX
#define COND_FIXUPS_MAX 2
#endif

static NDRC_HELPER int cond_fixups_wanted(struct compile_state *st, int i)
{
  return fuse_on(FUSE_CC) && dops[i].ooo && !dops[i].cond_exec && !dops[i].rt1
    && (dops[i].itype == CJUMP ? dops[i].rs1 || dops[i].rs2 : dops[i].rs1 != 0)
    && !(vsync_hack && (vsync_hack >> 16) == i)
    && !(internal_branch(st, cinfo[i].ba) && dops[(cinfo[i].ba - st->start) >> 2].is_ds);
}

// Called with the inverted branch just emitted; returns 0 with it still there
// if there is too much to do conditionally.
static NDRC_HELPER int emit_cond_fixups(struct compile_state *st, int i, int cc, int adj)
{
  u_char *branch = out - 4;
  u_int word = *(u_int *)branch;
  out = branch;
  set_emit_cond(word >> 28 ^ 1);
  if (adj)
    emit_addimm(cc, -adj, cc);
  store_regs_bt(st, branch_regs[i].regmap, branch_regs[i].dirty, cinfo[i].ba);
  load_regs_bt(st, branch_regs[i].regmap, branch_regs[i].dirty, cinfo[i].ba);
  if (out - branch > COND_FIXUPS_MAX * 4) {
    emit_cond_now = 0;
    *(u_int *)branch = word;
    out = branch + 4;
    return 0;
  }
  add_to_linker(st, out, cinfo[i].ba, internal_branch(st, cinfo[i].ba));
  emit_jmp(0);
  set_emit_cond(COND_AL);
  return 1;
}
