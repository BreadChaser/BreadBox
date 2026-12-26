/* LWL, LWR, SWL and SWR for one expected position inside the word. Included
 * by new_dynarec.c.
 *
 * Compilers use them on fields whose offset they know, so the position hardly
 * ever changes from run to run. The hot path checks it and does the matching
 * plain access; the stub is the general sequence. */

// Position of the access in its word, as far as the pointer is known now.
static NDRC_HELPER_CODE int unaligned_guess(int i)
{
  int mr = dops[i].rs1;
  u_int base = ((smrv_strong | smrv_weak) >> mr) & 1 ? ndrc_smrv_regs[mr] : 0;
  return (base + cinfo[i].imm) & 3;
}

static NDRC_HELPER_CODE void emit_pkhbt(int bottom, int top, int shift, int rt)
{
  assem_debug("pkhbt %s,%s,%s,lsl #%d\n",regname[rt],regname[bottom],regname[top],shift);
  output_w32(0xe6800010 | rd_rn_rm(rt, bottom, top) | shift << 7);
}

static NDRC_HELPER_CODE void emit_orr_shifted(int rs, int shift, int rt)
{
  if (shift > 0)
    emit_orrshl_imm(rs, shift, rt);
  else
    emit_orrshr_imm(rs, -shift, rt);
}

// The bytes at [HOST_TEMPREG + ofs] into rt; at is the position in the word.
static NDRC_HELPER_CODE void emit_unaligned_load(int is_left, int at, int ofs, int rt)
{
  int tmp = HOST_TEMPREG;
  if (at == (is_left ? 3 : 0))
    emit_readword_indexed(is_left ? ofs - 3 : ofs, tmp, rt);
  else if (is_left && at == 1) {
    emit_movzwl_indexed(ofs - 1, tmp, tmp);
    emit_pkhbt(rt, tmp, 16, rt);
  }
  else if (!is_left && at == 2) {
    emit_movzwl_indexed(ofs, tmp, tmp);
    emit_pkhbt(tmp, rt, 0, rt);
  }
  else {
    if (at == (is_left ? 0 : 3))
      emit_movzbl_indexed(ofs, tmp, tmp);
    else
      emit_readword_indexed(ofs - at, tmp, tmp);
    if (is_left) {
      emit_andimm(rt, at ? 0xff : 0x00ffffff, rt);
      emit_orr_shifted(tmp, at ? 8 : 24, rt);
    }
    else {
      emit_andimm(rt, at == 3 ? 0xffffff00 : 0xff000000, rt);
      if (at == 3)
        emit_or(tmp, rt, rt);
      else
        emit_orr_shifted(tmp, -8, rt);
    }
  }
}

// The value to store shifted right, in tmp, or rotated in place without one;
// so_far is how far it is rotated already.
static NDRC_HELPER_CODE int emit_unaligned_value(int rt, int tmp, int shift, int so_far)
{
  if (tmp >= 0)
    emit_shrimm(rt, shift, tmp);
  else
    emit_rorimm(rt, (shift - so_far) & 31, rt);
  return shift;
}

static NDRC_HELPER_CODE void emit_unaligned_store(int is_left, int at, int ofs, int rt, int tmp)
{
  int base = HOST_TEMPREG, val = tmp >= 0 ? tmp : rt, turned = 0;
  if (is_left)
    switch (at) {
    case 3: emit_writeword_indexed(rt, ofs - 3, base); break;
    case 2:
      turned = emit_unaligned_value(rt, tmp, 8, 0);
      emit_writehword_indexed(val, ofs - 2, base);
      turned = emit_unaligned_value(rt, tmp, 24, turned);
      emit_writebyte_indexed(val, ofs, base);
      break;
    case 1:
      turned = emit_unaligned_value(rt, tmp, 16, 0);
      emit_writehword_indexed(val, ofs - 1, base);
      break;
    case 0:
      turned = emit_unaligned_value(rt, tmp, 24, 0);
      emit_writebyte_indexed(val, ofs, base);
      break;
    }
  else
    switch (at) {
    case 0: emit_writeword_indexed(rt, ofs, base); break;
    case 1:
      emit_writebyte_indexed(rt, ofs, base);
      turned = emit_unaligned_value(rt, tmp, 8, 0);
      emit_writehword_indexed(val, ofs + 1, base);
      break;
    case 2: emit_writehword_indexed(rt, ofs, base); break;
    case 3: emit_writebyte_indexed(rt, ofs, base); break;
    }
  if (tmp < 0 && turned)
    emit_rorimm(rt, 32 - turned, rt);
}

// Leaves the condition that addr is not in that memory for a jump.
static NDRC_HELPER_CODE void *emit_unaligned_memory(int addr, int spad)
{
  void *jaddr;
  if (spad) {
    emit_xorimm(addr, 0x1f800000, HOST_TEMPREG);
    emit_cmpimm(HOST_TEMPREG, 0x1000);
    jaddr = out;
    emit_jc(DJT_1);
    emit_spad_translate(HOST_TEMPREG);
  }
  else {
    emit_cmpimm(addr, RAM_SIZE);
    jaddr = out;
    emit_jno(DJT_1);
    emit_xlat(addr, 0);
  }
  return jaddr;
}

static NDRC_HELPER_CODE void emit_unaligned_access(struct compile_state *st, int i,
  const struct regstat *i_regs, int at, int spad, int ofs, int addr)
{
  int op = dops[i].opcode, is_left = op == 0x22 || op == 0x2a;
  int base = get_reg(i_regs->regmap, dops[i].rs1), tmp = get_reg_temp(i_regs->regmap), rt;
  u_int reglist = get_host_reglist(i_regs->regmap) | 1u << addr;
  if (dops[i].itype == LOADLR) {
    emit_unaligned_load(is_left, at, ofs, get_reg_w(i_regs->regmap, dops[i].rt1));
    return;
  }
  rt = get_reg(i_regs->regmap, dops[i].rs2);
  if (tmp == rt || tmp == base || (tmp == addr && !spad)) // the code check needs addr
    tmp = -1;
  emit_unaligned_store(is_left, at, ofs, rt, tmp);
  if (spad)
    return;
  if (i_regs->regmap[HOST_CCREG] == CCREG)
    reglist &= ~(1u << HOST_CCREG);
  do_store_smc_check(st, i, i_regs, reglist, addr, 0);
}

// Returns 0 if the general sequence has to be used.
static NDRC_HELPER int emit_unaligned(struct compile_state *st, int i,
  const struct regstat *i_regs, int ccadj_)
{
  int head = dynr2_head[i], member = head >= 0 && dynr2_active[head];
  int folded = cinfo[i].fold_offset != 0, addr = cinfo[i].addr;
  int base = get_reg(i_regs->regmap, dops[i].rs1);
  int at = unaligned_guess(i), base_at = (at - cinfo[i].imm) & 3, spad;
  void *wrong_place, *wrong_memory = NULL;

  if (!unaligned_fits(i, i_regs))
    return 0;
  if (member)
    spad = dynr2_active[head] == 2;
  else {
    int type = guess_mem_type(st, i);
    // a register that holds a small number now is no pointer to go by
    if (type != 0 && type != MTYPE_1F80
        && !(type == MTYPE_0000 && ndrc_smrv_regs[dops[i].rs1] < 0x10000))
      return 0;
    spad = type == MTYPE_1F80;
  }

  if (base_at == 0)
    emit_testimm(base, 3);
  else {
    host_tempreg_acquire();
    emit_andimm(base, 3, HOST_TEMPREG);
    emit_cmpimm(HOST_TEMPREG, base_at);
    host_tempreg_release();
  }
  wrong_place = out;
  emit_jne(DJT_1);
  if (member)
    emit_xlat(addr, spad);
  else
    wrong_memory = emit_unaligned_memory(addr, spad);
  emit_unaligned_access(st, i, i_regs, at, spad, folded ? cinfo[i].imm : 0, addr);
  add_stub(UNALIGNED_STUB, wrong_place, out, i,
    (folded ? 0x100 | base | cinfo[i].addr_unfold << 4 : (u_int)addr) | spad << 9 | at << 10,
    (uintptr_t)i_regs, ccadj_, (uintptr_t)wrong_memory);
  return 1;
}

// Another memory: the same access there. Another position, or neither RAM nor
// scratchpad: everything as if nothing was guessed.
static NDRC_HELPER void do_unaligned_stub(struct compile_state *st, int n)
{
  int i = stubs[n].a, was_cold = dynr2_cold;
  const struct regstat *i_regs = (void *)stubs[n].c;
  u_int info = stubs[n].b;
  literal_pool(256);
  assem_debug("do_unaligned_stub %x\n", st->start + i*4);
  dynr2_cold = 1; // no group, no guess
  cinfo[i].fold_offset = 0;
  if (stubs[n].e) { // not folded, the position was right
    void *neither;
    set_jump_target((void *)stubs[n].e, out);
    neither = emit_unaligned_memory(info & 15, !((info >> 9) & 1));
    emit_unaligned_access(st, i, i_regs, (info >> 10) & 3, !((info >> 9) & 1), 0, info & 15);
    emit_jmp(stubs[n].retaddr);
    set_jump_target(neither, out);
  }
  set_jump_target(stubs[n].addr, out);
  cinfo[i].addr = info & 15;
  if (info & 0x100) {
    cinfo[i].addr = (info >> 4) & 15;
    emit_addimm(info & 15, cinfo[i].imm, cinfo[i].addr);
  }
  if (dops[i].itype == LOADLR)
    loadlr_assemble(st, i, i_regs, stubs[n].d);
  else
    storelr_assemble(st, i, i_regs, stubs[n].d);
  dynr2_cold = was_cold;
  emit_jmp(stubs[n].retaddr);
  literal_pool(0);
}
