/* SPDX-License-Identifier: GPL-2.0-or-later
 * One iteration of a guarded metadata key walk. Decode the argument
 * stride, accumulator and shifts from instructions. The input pointers,
 * limit and result always belong to the guest. Never cache their values. */
static bool x1_metadata_loop(DisasContext *s, unsigned cond, uint64_t addr)
{
    if (!s->uc->x1_metadata || cond != 3 || s->base.num_insns < 2 ||
        !x1_admit(s)) return false;
    uint64_t next = s->base.pc_next;
    const uint8_t *p = x1_next_bytes(s, next, 7);
    if (!p || (ldl_le_p(p - 8) & 0xffe0fc1fu) != 0x6b00001fu) return false;
    uint32_t load = ldl_le_p(p), rot = ldl_le_p(p + 4), mix = ldl_le_p(p + 8);
    uint32_t cmp = ldl_le_p(p + 20), back = ldl_le_p(p + 24);
    unsigned base = (load >> 5) & 31, index = (load >> 16) & 31, item = load & 31;
    unsigned acc = rot & 31, limit = (cmp >> 16) & 31;
    unsigned right = (rot >> 10) & 63, shift = (mix >> 10) & 63;
    if ((load & 0xffe0fc00u) != 0xf8607800u ||
        rot != (0x93c00000u | (acc << 16) | (right << 10) | (acc << 5) | acc) ||
        mix != (0xca400000u | (item << 16) | (shift << 10) | (acc << 5) | acc) ||
        ldl_le_p(p + 12) != (0xca000000u | (item << 16) | (acc << 5) | acc) ||
        ldl_le_p(p + 16) != (0x91000400u | (index << 5) | index) ||
        cmp != (0xeb00001fu | (limit << 16) | (index << 5)) ||
        (back & 0xff00001fu) != 0x54000001u ||
        next + 24 + sextract32(back, 5, 19) * 4 != s->pc_curr - 4) return false;
    unsigned regs[] = { base, index, item, acc, limit };
    uint32_t seen = 1u << 31;
    for (unsigned i = 0; i < ARRAY_SIZE(regs); ++i) {
        if (seen & (1u << regs[i])) return false;
        seen |= 1u << regs[i];
    }

    TCGContext *t = s->uc->tcg_ctx;
    X1Context *ctx = &t->lookup;
    X1Block *leaf = &ctx->registers;
    X1Key k = x1_key(s);
    k.tlb = TLB_MASK_TABLE_OFS(get_mem_index(s));
    X1Emitter code = { .bytes = leaf->bytes, .profile = s->uc->x1_profile };
    X1Emitter *b = &code;
    x1_gpr(b, 0x8b, X1_LEFT, base);
    x1_gpr(b, 0x8b, X1_RIGHT, index);
    X1_OP(0x4f, 0x8d, 0x04, 0xc8);                 /* lea r8,[r8+r9*8] */
    x1_translate_field(b, &k, false);
    b->label[L_RESOLVED] = b->size;
    x1_charge(b, &k, 1, 7, L_SLOW);
    X1_OP(0x4d, 0x8b, 0x00);
    x1_gpr(b, 0x89, X1_LEFT, item);
    x1_gpr(b, 0x8b, X1_RIGHT, acc);
    X1_OP(0x49, 0xc1, 0xc9, right,                 /* ror r9,right */
          0x4d, 0x89, 0xc2, 0x49, 0xc1, 0xea, shift,
          0x4d, 0x31, 0xd1, 0x4d, 0x31, 0xc1);
    x1_gpr(b, 0x89, X1_RIGHT, acc);
    x1_gpr(b, 0x8b, X1_LEFT, index);
    X1_OP(0x49, 0xff, 0xc0);
    x1_gpr(b, 0x89, X1_LEFT, index);
    x1_gpr(b, 0x8b, X1_RIGHT, limit);
    x1_trace_metric(b, X1_M_metadata, 1);
    X1_OP(0x4d, 0x29, 0xc8);
    x1_sub_flags(b, &k);
    x1_jump(b, 0x85, L_HIT);
    x1_exit_id(b, X1_MISS);
    x1_jump(b, 0, L_DONE);
    b->label[L_HIT] = b->size;
    x1_exit_id(b, X1_HIT);
    x1_jump(b, 0, L_DONE);
    b->label[L_SLOW] = b->size;
    x1_trace_metric(b, X1_M_tier_poll, 1);
    x1_jump(b, 0, L_CMP);
    b->label[L_MEMORY] = b->size;
    /* The direct slot may just have been displaced by code or a second
     * array. Check only live, plain, aligned reads in this MMU's victim
     * TLB. Do not change replacement order or retain host addresses. */
    QEMU_BUILD_BUG_ON(sizeof(CPUTLBEntry) > INT8_MAX);
    X1_OP(0x4c, 0x8d, 0x89);                       /* lea r9,[rcx+vtable] */
    x1_u32(b, offsetof(ArchCPU, neg.tlb.d) - offsetof(ArchCPU, env) +
              get_mem_index(s) * sizeof(CPUTLBDesc) + offsetof(CPUTLBDesc, vtable));
    X1_OP(0x41, 0xbb); x1_u32(b, CPU_VTLB_SIZE);
    b->label[L_SCAN] = b->size;
    X1_OP(0x4d, 0x3b, 0x51, offsetof(CPUTLBEntry, addr_read));
    x1_jump(b, 0x84, L_VICTIM);
    X1_OP(0x49, 0x83, 0xc1, sizeof(CPUTLBEntry), 0x41, 0xff, 0xcb);
    x1_jump(b, 0x85, L_SCAN);
    x1_trace_metric(b, X1_M_metadata_retry, 1);
    x1_jump(b, 0, L_CMP);
    b->label[L_VICTIM] = b->size;
    X1_OP(0x4d, 0x03, 0x41, offsetof(CPUTLBEntry, addend));
    x1_trace_metric(b, X1_M_metadata_victim, 1);
    x1_jump(b, 0, L_RESOLVED);
    b->label[L_CMP] = b->size;
    x1_exit_id(b, X1_RETRY);
    b->label[L_DONE] = b->size;
    leaf->length = x1_finish(b);
    if (!leaf->length) return false;
    ctx->current = leaf;
    s->base.tb->lookup_span = next + 28 - s->base.tb->pc;

    TCGLabel *outer = gen_new_label(t), *retry = gen_new_label(t);
    TCGLabel *loop = gen_new_label(t);
    arm_gen_test_cc(t, cond, outer);
    TCGv_i32 id = x1_issue(t, ctx);
    tcg_gen_brcondi_i32(t, TCG_COND_EQ, id, X1_RETRY, retry);
    tcg_gen_brcondi_i32(t, TCG_COND_EQ, id, X1_HIT, loop);
    tcg_temp_free_i32(t, id);
    gen_goto_tb(s, 0, next + 28);
    gen_set_label(t, loop);
    gen_goto_tb(s, 1, s->pc_curr - 4);
    gen_set_label(t, retry);
    x1_leave(t, next);
    gen_set_label(t, outer);
    x1_leave(t, addr);
    return true;
}
