/* Address checks shared by groups of accesses. Included by new_dynarec.c. */

/* Keeping a translated base. HOST_TEMPREG holds base + (host - guest) after a
 * group member was accessed through it; the next member with the same base
 * uses it again until something writes either register or another path joins. */
static NDRC_HELPER_CODE int xlat_lost(u_int word)
{
  u_int regs = (1u << (xlat_held - 1)) | (1u << HOST_TEMPREG), set = 0;
  u_int hi = 1u << ((word >> 16) & 15), rd = 1u << ((word >> 12) & 15);
  switch ((word >> 25) & 7) {
    case 0:
      if ((word & 0x90) == 0x90) { // multiplies, halfword transfers
        set = (word & 0x60) == 0 ? hi | rd : ((word >> 20) & 1 ? rd : 0) | ((word >> 21) & 1 ? hi : 0);
        if ((word & 0x100060) == 0x40)
          set |= 3 * rd; // LDRD
        break;
      }
      // fallthrough
    case 1:
      set = ((word >> 23) & 3) == 2 && (word & (1u << 20)) ? 0 : rd; // not the compares
      break;
    case 2:
      set = ((word >> 20) & 1 ? rd : 0) | ((word >> 21) & 1 ? hi : 0);
      break;
    case 3:
      set = (word & 0x10) ? hi | rd : ((word >> 20) & 1 ? rd : 0) | ((word >> 21) & 1 ? hi : 0);
      break;
    case 4:
      set = ((word >> 20) & 1 ? word & 0xffff : 0) | ((word >> 21) & 1 ? hi : 0);
      break;
    case 5:
      set = (word >> 24) & 1 || (word >> 28) == 14 ? ~0u : 0; // calls, jumps
      break;
    default:
      set = ~0u;
  }
  return (set & regs) != 0;
}

// Is it still there? Looks through the code emitted since the last question.
static NDRC_HELPER int xlat_is(int base, int spad)
{
  while (xlat_held && xlat_seen < (u_int *)out)
    if (xlat_lost(*xlat_seen++))
      xlat_forget();
  return xlat_held == base + 1 && xlat_spad == spad;
}

static NDRC_HELPER_CODE uintptr_t xlat_offset(int spad)
{
  return spad ? (uintptr_t)psxRegs.ptrs.psxH - 0x1f800000 : ram_offset;
}

static NDRC_HELPER_CODE void xlat_keep(int base, int spad)
{
  if (dynr2_cold || !fuse_on(FUSE_XLAT))
    return;
  xlat_held = base + 1;
  xlat_spad = spad;
  xlat_seen = (u_int *)out;
}

// Will this group get its shared check? Asked by the address pass and again
// when the check is emitted.
static NDRC_HELPER int group_usable(int i, int spad)
{
  int j, members = 0;
  if (dynr2_last[i] < 0 || dynr2_nsnap >= DYNR2_MAXCOLD
      || dynr2_nlc + dynr2_cover[i] - i + 2 > ARRAY_SIZE(dynr2_lc))
    return 0;
  if (spad)
    return 1;
  for (j = i + 1; j <= dynr2_last[i]; j++)
    members += dynr2_head[j] == i;
  return 2 * members > (dynr2_hi[i] ? 2 : 0) + (dynr2_lo[i] ? 1 : 0);
}

static NDRC_HELPER void emit_xlat(int base, int spad)
{
  if (xlat_is(base, spad))
    return;
  // A folded base can lie outside the proven effective-address window, so
  // this is linear: XOR(base, 0x1f800000) is not base - 0x1f800000 across
  // that boundary. emit_addimm also handles multiword constants.
  emit_addimm(base, xlat_offset(spad), HOST_TEMPREG);
  xlat_keep(base, spad);
}

static NDRC_HELPER int xlat_wanted(int i, int addr)
{
  return cinfo[i].fold_offset == FOLD_RAM || (xlat_is(addr, 0)
    && !(dops[i].is_store && dops[i].rs1 != 29));
}

// Fold a displacement into [translated base, #imm]. Keep the guest base
// intact; the cold copy regenerates the full address. Signed byte and
// halfword ARM accesses have a smaller immediate field.
static NDRC_HELPER_CODE int group_unaligned(int i) // may be a member, not the head
{
  return (dops[i].itype == LOADLR || dops[i].itype == STORELR) && !dops[i].is_ds
    && fuse_on(FUSE_UNALIGNED) && block_plain < 1;
}

// Can it take the short sequence of unaligned_arm.c? Asked before its address
// is folded and again when it is emitted: the general sequence needs the
// whole address.
static NDRC_HELPER int unaligned_fits(int i, const struct regstat *i_regs)
{
  int is_load = dops[i].itype == LOADLR;
  int base = get_reg(i_regs->regmap, dops[i].rs1);
  int rt = is_load ? get_reg_w(i_regs->regmap, dops[i].rt1) : get_reg(i_regs->regmap, dops[i].rs2);
  u_int armval;
  return !dynr2_cold && fuse_on(FUSE_UNALIGNED) && block_plain < 1 && psxRegs.ptrs.psxH != (void *)0x1f800000
    && genimm(ram_offset, &armval) && base >= 0 && !((i_regs->wasconst >> base) & 1)
    && rt >= 0 && (is_load || !store_fold_off);
}

static NDRC_HELPER int dynr2_fold_offset(int i, const struct regstat *i_regs)
{
  int h = dynr2_head[i], rs = get_reg(i_regs->regmap, dops[i].rs1);
  int op = dops[i].opcode, limit = 4095, ofs = cinfo[i].imm;
  int is_load = dops[i].itype == LOAD;
  if (psxRegs.ptrs.psxH == (void *)0x1f800000
      || dynr2_cold || dops[i].may_except || !(dynr2_plain_mem(i) || group_unaligned(i))
      || (!is_load && !fuse_on(FUSE_GROUP))
      || rs < 0 || ((i_regs->wasconst >> rs) & 1))
    return 0;
  if (op == 0x20 || op == 0x21 || op == 0x25 || op == 0x29) // LB LH LHU SH
    limit = 255;
  if (group_unaligned(i)) {
    if (!unaligned_fits(i, i_regs))
      return 0;
    limit = 252; // and the bytes next to it
  }
  if (ofs < -limit || limit < ofs)
    return 0;
  if (dops[i].is_store && store_fold_off)
    return 0;
  u_int armval;
  // the code-map check needs the guest address, except for the stack
  int ram_ok = !(dops[i].is_store && dops[i].rs1 != 29) && genimm(ram_offset, &armval) && fuse_on(FUSE_XLAT);
  fold_kind = FOLD_SPAD;
  if (h >= 0 && dynr2_active[h] == 2)
    return ofs;
  if (h >= 0 && dynr2_active[h] == 1) {
    fold_kind = FOLD_RAM;
    return ram_ok ? ofs : 0;
  }
  // The head of a group can have its base checked instead of its address.
  if (h < 0 && dynr2_last[i] >= 0 && ofs > 0 && ofs + dynr2_lo[i] >= 0
      && ofs + dynr2_hi[i] <= DYNR2_SPAN && fuse_on(FUSE_HEAD)) {
    int type = guess_mem_type(cur_st, i);
    if (type == MTYPE_1F80 && group_usable(i, 1))
      return ofs;
    if (type == 0 && ram_ok && group_usable(i, 0)) {
      fold_kind = FOLD_RAM;
      return ofs;
    }
    return 0;
  }
  // Standalone accesses can prove a conservative base+offset interval.
  // Do not replace a group head's effective-address guard.
  int mr = dops[i].rs1;
  if (is_load && dynr2_last[i] < 0 && 0 < ofs && ofs <= 255
      && ((smrv_strong | smrv_weak) & (1u << mr))
      && (ndrc_smrv_regs[mr] >> 12) == 0x1f800)
    return ofs;
  return 0;
}

/* Form candidate groups for a block; emission decides which are used. A group
 * follows the head's base through constant steps and copies: every member's
 * address is the head's plus a constant, so one range check covers all. */
struct group_bases { u_int known; int ofs[32]; };

static NDRC_HELPER_CODE void group_step(struct group_bases *g, int j)
{
  int rt = dops[j].rt1, rs = -1, add = 0;
  if (dops[j].itype == IMM16 && (dops[j].opcode == 8 || dops[j].opcode == 9)) {
    rs = dops[j].rs1;
    add = cinfo[j].imm;
  }
  else if (dops[j].itype == ALU && (dops[j].opcode2 == 0x20 || dops[j].opcode2 == 0x21 || dops[j].opcode2 == 0x25)
           && (!dops[j].rs1 || !dops[j].rs2))
    rs = dops[j].rs1 | dops[j].rs2;
  if (dops[j].rt2 < 32)
    g->known &= ~(1u << dops[j].rt2);
  if (rt >= 32)
    return;
  if (rt && rs > 0 && ((g->known >> rs) & 1) && fuse_on(FUSE_GROUP)) {
    g->ofs[rt] = g->ofs[rs] + add;
    g->known |= 1u << rt;
  }
  else
    g->known &= ~(1u << rt);
}

static NDRC_HELPER void dynr2_plan(const struct compile_state *st)
{
  int i, j;
  for (i = 0; i < st->slen; i++) {
    dynr2_head[i] = -1;
    dynr2_last[i] = dynr2_cover[i] = -1;
    dynr2_active[i] = dops[i].group_end = 0;
  }
  dynr2_nsnap = dynr2_nlc = 0;
  if (block_plain >= 2)
    return;
  for (i = 0; i < st->slen; i++) {
    int lo, hi, n = 0, last = -1;
    struct group_bases g;
    if (!dynr2_plain_mem(i) || dynr2_head[i] >= 0 || dops[i].rs1 == 0
        || (dops[i].itype == C2LS && !fuse_on(FUSE_GROUP)))
      continue;
    g.known = 1u << dops[i].rs1;
    g.ofs[dops[i].rs1] = 0;
    if (dops[i].itype != C2LS)
      group_step(&g, i);
    lo = hi = cinfo[i].imm;
    for (j = i + 1; g.known && j < st->slen && j <= i + DYNR2_RUN; j++) {
      int b = dops[j].rs1;
      if (dops[j].bt || dops[j].is_jump || dops[j].is_ds || dops[j].is_exception
          || dops[j].itype == COP0 || dops[j].itype == RFE
          || dops[j].itype == SYSCALL || dops[j].itype == HLECALL
          || dops[j].itype == INTCALL)
        break;
      if ((dynr2_plain_mem(j) || group_unaligned(j)) && ((g.known >> b) & 1) && dynr2_head[j] < 0
          && (dops[j].itype != C2LS || fuse_on(FUSE_GROUP))
          && !(dops[j].itype == LOAD && dops[j].rt1 == b)) {
        int ofs = g.ofs[b] + cinfo[j].imm;
        int nlo = ofs < lo ? ofs : lo, nhi = ofs > hi ? ofs : hi;
        if (nhi - nlo <= DYNR2_SPAN) {
          lo = nlo; hi = nhi;
          dynr2_head[j] = i;
          last = j; n++;
        }
      }
      if (dops[j].itype != C2LS) // LWC2's rt is a GTE register
        group_step(&g, j);
    }
    if (n) {
      dynr2_last[i] = last;
      dynr2_lo[i] = lo - cinfo[i].imm;
      dynr2_hi[i] = hi - cinfo[i].imm;
    }
  }
  // A cold copy must also cover every group starting inside it.
  for (i = st->slen - 1; i >= 0; i--) {
    int c = dynr2_last[i];
    if (c < 0)
      continue;
    for (j = i + 1; j <= c; j++)
      if (dynr2_cover[j] > c)
        c = dynr2_cover[j];
    dynr2_cover[i] = c;
  }
}

/* A slow stub knows which memory its hot path expected. Most accesses that
 * miss are in the other one: try that before walking the handler tables. */
static NDRC_HELPER int stub_probe(void)
{
  if (psxRegs.ptrs.psxH == (void *)0x1f800000 || !fuse_on(FUSE_PROBE))
    return 0;
  return last_fastpath_type == 0 ? PROBE_SPAD : last_fastpath_type == MTYPE_1F80 ? PROBE_RAM : 0;
}

static void emit_probe_spad(int rs) // leaves CC if in the scratchpad window
{
  emit_xorimm(rs, 0x1f800000, HOST_TEMPREG);
  emit_cmpimm(HOST_TEMPREG, 0x1000);
  set_emit_cond(COND_CC);
  emit_spad_translate(HOST_TEMPREG);
}

static NDRC_HELPER void emit_probe_read(int i, const struct regstat *i_regs, enum stub_type type,
  int rs, int probe, void *retaddr)
{
  int is_temp = dops[i].itype == C2LS || dops[i].itype == LOADLR;
  int rt = get_reg(i_regs->regmap, is_temp ? FTEMP : dops[i].rt1);
  if (rt < 0 || (!is_temp && !dops[i].rt1))
    return;
  if (probe & PROBE_SPAD)
    emit_probe_spad(rs);
  else {
    u_int armval;
    if (!genimm(ram_offset, &armval))
      return;
    emit_cmpimm(rs, RAM_SIZE);
    set_emit_cond(COND_VS);
    emit_addimm(rs, ram_offset, HOST_TEMPREG);
  }
  switch (type) {
    case LOADB_STUB:  emit_movsbl_indexed(0, HOST_TEMPREG, rt); break;
    case LOADBU_STUB: emit_movzbl_indexed(0, HOST_TEMPREG, rt); break;
    case LOADH_STUB:  emit_movswl_indexed(0, HOST_TEMPREG, rt); break;
    case LOADHU_STUB: emit_movzwl_indexed(0, HOST_TEMPREG, rt); break;
    default:          emit_readword_indexed(0, HOST_TEMPREG, rt); break;
  }
  emit_jmp(retaddr);
  set_emit_cond(COND_AL);
}

static NDRC_HELPER void emit_probe_spad_write(int i, const struct regstat *i_regs, enum stub_type type,
  int rs, int smc_loaded, void *retaddr)
{
  int rt = get_reg(i_regs->regmap, dops[i].itype == C2LS ? FTEMP : dops[i].rs2);
  assert(rt >= 0);
  emit_probe_spad(rs);
  switch (type) {
    case STOREB_STUB: emit_writebyte_indexed(rt, 0, HOST_TEMPREG); break;
    case STOREH_STUB: emit_writehword_indexed(rt, 0, HOST_TEMPREG); break;
    default:          emit_writeword_indexed(rt, 0, HOST_TEMPREG); break;
  }
  if (smc_loaded)
    emit_movimm(1, HOST_TEMPREG); // never code there
  emit_jmp(retaddr);
  set_emit_cond(COND_AL);
}

/* The hot path found the code map's byte was not "plain RAM without code":
 * do the store if it is RAM after all and drop the code it hits. Falls
 * through for every other address. */
static NDRC_HELPER void emit_ram_store_stub(int i, const struct regstat *i_regs, enum stub_type type,
  int rs, void *retaddr)
{
  int rt = get_reg(i_regs->regmap, dops[i].itype == C2LS ? FTEMP : dops[i].rs2);
  int ro = get_reg(i_regs->regmap, ROREG);
  void *not_ram;
  emit_cmpimm(rs, RAM_SIZE);
  not_ram = out;
  emit_jno(DJT_1);
  switch (type) {
    case STOREB_STUB: emit_strb_dualindexed(ro, rs, rt); break;
    case STOREH_STUB: emit_strh_dualindexed(ro, rs, rt); break;
    default:          emit_str_dualindexed(ro, rs, rt); break;
  }
  emit_far_call(invalidate_addr_reg[rs]);
  emit_jmp(retaddr);
  set_jump_target(not_ram, out);
}

/* The rest of a slow stub: any address, through the shared table walk. */
void ndrc_slow_read8(void);
void ndrc_slow_read16(void);
void ndrc_slow_read32(void);
void ndrc_slow_write8(void);
void ndrc_slow_write16(void);
void ndrc_slow_write32(void);

static NDRC_HELPER_CODE int emit_slow_cycles(const signed char *regmap, int ccadj)
{
  int cc = get_reg(regmap, CCREG);
  if (cc < 0)
    emit_loadreg(CCREG, 2);
  emit_addimm(cc < 0 ? 2 : cc, ccadj, 2);
  return cc;
}

static NDRC_HELPER void emit_slow_read(int i, const struct regstat *i_regs, enum stub_type type,
  int rs, int ccadj, u_int reglist)
{
  int is_temp = dops[i].itype == C2LS || dops[i].itype == LOADLR;
  int rt = get_reg(i_regs->regmap, is_temp ? FTEMP : dops[i].rt1);
  int wanted = is_temp || (rt >= 0 && dops[i].rt1);
  reglist |= 1u << rs;
  if (wanted)
    reglist &= ~(1u << rt);
  save_regs(reglist);
  if (rs != 0)
    emit_mov(rs, 0);
  emit_slow_cycles(i_regs->regmap, ccadj);
  emit_far_call(type == LOADW_STUB ? ndrc_slow_read32
    : type == LOADB_STUB || type == LOADBU_STUB ? ndrc_slow_read8 : ndrc_slow_read16);
  if (wanted)
    mov_loadtype_adj(type, 0, rt);
  restore_regs(reglist);
}

static NDRC_HELPER void emit_slow_write(int i, const struct regstat *i_regs, enum stub_type type,
  int rs, int ccadj, u_int reglist)
{
  int rt = get_reg(i_regs->regmap, dops[i].itype == C2LS ? FTEMP : dops[i].rs2), cc;
  save_regs(reglist);
  pass_args(rs, rt);
  cc = emit_slow_cycles(i_regs->regmap, ccadj);
  emit_far_call(type == STOREW_STUB ? ndrc_slow_write32 : type == STOREH_STUB ? ndrc_slow_write16 : ndrc_slow_write8);
  // the handler may have changed the cycle count
  emit_addimm(2, -ccadj, cc < 0 ? 2 : cc);
  if (cc < 0)
    emit_storereg(CCREG, 2);
  restore_regs(reglist);
}
