/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private Application Mode cache. Persist only a relocatable x64 prefix.
 * Check current code and local edge eligibility before using a cached prefix.
 * The shared System Mode native section and its protocol are independent. */
unsigned x1_isa(void)
{
    return !!have_bmi1 | (!!have_bmi2 << 1) | (!!have_avx1 << 2) |
           (!!have_avx2 << 3) | (!!have_lzcnt << 4) | (!!have_movbe << 5) |
           (!!have_popcnt << 6) | (!!iuwp_have_ssse3 << 7) | (!!iuwp_have_fma << 8);
}

static bool x1_private_body(TCGContext *s)
{
    return s->lookup.warm && !s->native_in && !s->native_out &&
           !s->native_peer_stats && !s->uc->iuwp_dispatch_stats;
}

static unsigned x1_shape(TCGContext *s, TranslationBlock *tb)
{
    unsigned n = tb->icount;
    if (!n || n != s->native_count || n > ARRAY_SIZE(s->native_words) ||
        tb->size != n * 4 || !s->iuwp_entry_poll || !s->uc->iuwp_budget ||
        !s->uc->iuwp_local_stop || tb->lookup_span || tb->x1_watch || tb->iuwp_indirect ||
        !s->tb_jmp_insn_offset || tcg_regset_test_reg(s->reserved_regs, TCG_REG_RBX) ||
        (tb->cflags & (CF_NOCACHE | CF_LAST_IO | CF_USE_ICOUNT | CF_PARALLEL | CF_INVALID)) ||
        HOOK_EXISTS(s->uc, UC_HOOK_CODE) || HOOK_EXISTS(s->uc, UC_HOOK_BLOCK) ||
        HOOK_EXISTS(s->uc, UC_HOOK_TCG_OPCODE) || HOOK_EXISTS(s->uc, UC_HOOK_MEM_FETCH))
        return 0;
    unsigned bits = x1_exit_bits(s->native_words[n - 1]);
    if (!bits) return 0;
    for (unsigned i = 0; i + 1 < n; ++i) {
        uint32_t w = s->native_words[i];
        if ((w & 0x1f000000u) != 0x10000000u && /* ADR, ADRP */
            (w & 0x1f800000u) != 0x11000000u && /* ADD/SUB immediate, with or without flags */
            (w & 0x1f800000u) != 0x12000000u && /* logical immediate */
            (w & 0x1f800000u) != 0x12800000u && /* wide moves */
            (w & 0x1f800000u) != 0x13000000u && /* integer bitfield */
            (w & 0x1f200000u) != 0x0b000000u && /* ADD/SUB shifted, including CMP */
            (w & 0x1f000000u) != 0x0a000000u && /* logical shifted */
            w != 0xd503201fu) return 0;          /* NOP */
    }
    /* The local frontend must still allow both direct edges. Reject
     * helpers, special exits and extra control flow even on a word hit. */
    unsigned branches = 0, gotos = 0, exits = 0;
    TCGOp *op;
    QTAILQ_FOREACH(op, &s->ops, link) {
        switch (op->opc) {
        case INDEX_op_goto_tb:
            if (op->args[0] != gotos || exits != gotos) return 0;
            ++gotos;
            break;
        case INDEX_op_exit_tb:
            /* gen_tb_end appends an unreachable stop before the normal
             * reachability pass. Only the pre-optimization reader sees it. */
            if (op->args[0] == (uintptr_t)tb + TB_EXIT_REQUESTED &&
                !QTAILQ_NEXT(op, link) && exits == gotos) break;
            if (op->args[0] != (uintptr_t)tb + exits || ++exits != gotos) return 0;
            break;
        case INDEX_op_brcond_i32:
        case INDEX_op_brcond_i64:
            if (gotos || ++branches > 1) return 0;
            break;
        case INDEX_op_call:
        case INDEX_op_br:
        case INDEX_op_goto_ptr:
        case INDEX_op_iuwp_indirect:
        case INDEX_op_iuwp_check_exit:
            return 0;
        default:
            break;
        }
    }
    return exits == gotos && gotos == 1 + branches && branches == (bits != 26) ? bits : 0;
}

static void x1_record_body(TCGContext *s, TranslationBlock *tb, size_t start)
{
    if (s->native_end <= start || s->native_relative) return;
    unsigned bits = x1_shape(s, tb);
    if (!bits) return;
    size_t end = s->native_end;
    X1Body b = { .pc = tb->pc, .cs_base = tb->cs_base, .flags = tb->flags,
                 .cflags = tb->cflags, .count = tb->icount,
                 .input = tb->iuwp_input, .output = tb->iuwp_output[0] };
    if (bits != 26) {
        /* The only relocation in the prefix must be the final folded
         * Jcc. Never copy its displacement or either local jump site. */
        size_t rel = s->iuwp_cond_offset;
        if (!rel || rel + 4 != end || rel < start + 2 ||
            s->tb_jmp_insn_offset[1] != rel || tb->iuwp_output[1] ||
            s->code_buf[rel-2] != 0x0f || (s->code_buf[rel-1] & 0xf0) != 0x80)
            return;
        b.jcc = s->code_buf[rel-1];
        end = rel - 2;
    }
    if (end <= start || end - start > UINT8_MAX) return;
    b.length = end - start;
    uint8_t ends[ARRAY_SIZE(s->native_words)];
    for (unsigned i = 0; i < b.count; ++i) {
        if (s->gen_insn_data[i][0] != tb->pc + 4 * i) return;
        for (unsigned j = 1; j < TARGET_INSN_START_WORDS; ++j)
            if (s->gen_insn_data[i][j]) return;
        size_t off = i + 1 == b.count ? end : s->gen_insn_end_off[i];
        if (off < start || off > end || (i && off - start < ends[i-1])) return;
        ends[i] = off - start;
    }
    x1_body_add(s->lookup.pack, &b, s->native_words, ends, s->code_buf + start);
}

/* On the first reset path in this engine, emit the invariant x64
 * instructions into the normal code buffer. Preserve the instruction
 * layout only. PC, TB+edge and the return trampoline are patched locally
 * each time. Keep the generic backend for out-of-range return jumps. */
static bool x1_reset_exit(TCGContext *s, uintptr_t block, uint64_t pc)
{
    X1ResetStub *stub = &s->lookup.reset;
    tcg_insn_unit *start = s->code_ptr;
    if (!stub->size) {
        tcg_out_opc(s, OPC_MOVL_Iv | P_REXW, TCG_REG_EAX, 0, 0);
        stub->pc = s->code_ptr - start;
        tcg_out64(s, 0);
        tcg_out_st(s, TCG_TYPE_I64, TCG_REG_EAX, TCG_AREG0, offsetof(CPUARMState, pc));
        tcg_out_opc(s, OPC_LEA | P_REXW, TCG_REG_EAX, 0, 0);
        tcg_out8(s, 5); /* RAX, [RIP + disp32] */
        stub->block = s->code_ptr - start;
        tcg_out32(s, 0);
        tcg_out8(s, OPC_JMP_long);
        stub->jump = s->code_ptr - start;
        tcg_out32(s, 0);
        size_t n = s->code_ptr - start;
        s->code_ptr = start;
        if (n > sizeof stub->code) return false;
        stub->size = n;
        memcpy(stub->code, start, n);
    }
    intptr_t ptr = block - (uintptr_t)(start + stub->block + 4);
    intptr_t ret = (uintptr_t)s->tb_ret_addr - (uintptr_t)(start + stub->size);
    if (ptr != (int32_t)ptr || ret != (int32_t)ret) return false;
    memcpy(start, stub->code, stub->size);
    memcpy(start + stub->pc, &pc, sizeof pc);
    tcg_patch32(start + stub->block, ptr);
    tcg_patch32(start + stub->jump, ret);
    s->code_ptr += stub->size;
    ++s->lookup.stub_hits;
    return true;
}

static void x1_emit_exit(TCGContext *s, TranslationBlock *tb, unsigned edge, uint64_t pc)
{
    const int constants[3] = {0};
    TCGArg args[3] = {edge};
    if (edge) {
        /* Edge one owns the folded, atomically patchable Jcc. */
        tcg_insn_unit *disp = s->code_buf + s->tb_jmp_insn_offset[1];
        tcg_patch32(disp, s->code_ptr - disp - 4);
        set_jmp_reset_offset(s, 1);
        ++iuwp_cond_sites;
    } else if (s->lookup.templates) {
        iuwp_emit_jump_slot(s, 0);
        set_jmp_reset_offset(s, 0);
    } else {
        tcg_out_op(s, INDEX_op_goto_tb, args, constants);
    }
    if (s->lookup.templates && x1_reset_exit(s, (uintptr_t)tb + edge, pc)) return;
    tcg_out_movi(s, TCG_TYPE_I64, TCG_REG_EAX, pc);
    tcg_out_st(s, TCG_TYPE_I64, TCG_REG_EAX, TCG_AREG0, offsetof(CPUARMState, pc));
    args[0] = (uintptr_t)tb + edge;
    tcg_out_op(s, INDEX_op_exit_tb, args, constants);
}

static int x1_replay_body(TCGContext *s, TranslationBlock *tb)
{
    X1Context *ctx = &s->lookup;
    ++ctx->translations;
    const X1Body *b = ctx->ready;
    unsigned bits;
    if (b) {
        bits = x1_exit_bits(b->words[b->count - 1]);
    } else {
        b = ctx->early ? ctx->deferred : x1_body_find(ctx->pack, tb->pc);
        if (!b || b->cs_base != tb->cs_base || b->flags != tb->flags ||
            b->cflags != tb->cflags || b->count != tb->icount ||
            b->count != s->native_count || tb->size != 4 * b->count ||
            memcmp(b->words, s->native_words, tb->size)) return 0;
        bits = x1_shape(s, tb);
        if (!bits || !!b->jcc != (bits != 26)) return 0;
    }
    s->code_buf = s->code_ptr = tb->tc.ptr;
    s->pool_labels = NULL;
    s->iuwp_cond_offset = 0;
    s->iuwp_cond_label = NULL;
    tb->iuwp_output[0] = b->output;
    if (b->input) {
        tb->iuwp_input = b->input;
        tcg_out_ld(s, TCG_TYPE_I64, TCG_REG_RBX, TCG_AREG0,
                   offsetof(CPUARMState, xregs) + (b->input - 1) * 8);
        tb->iuwp_skip = tcg_current_code_size(s);
    }
    /* Use the ordinary X1 poll and resume convention, including P8. */
    iuwp_emit_charge(s, tb);
    tcg_out_opc(s, OPC_JCC_long + JCC_JNE, 0, 0, 0);
    tcg_out32(s, 0);
    tb->iuwp_resume = tcg_current_code_size(s);
    if (b->jcc) {
        unsigned pad = -(uintptr_t)(s->code_ptr + b->length + 2) & 3;
        if (pad) tcg_out_nopn(s, pad);
    }
    unsigned start = tcg_current_code_size(s);
    const uint8_t *ends = (const uint8_t *)(b->words + b->count);
    memcpy(s->code_ptr, ends + b->count, b->length);
    s->code_ptr += b->length;
    uint64_t next = tb->pc + tb->size;
    int64_t delta = sextract32(b->words[b->count - 1], b->jcc ? 5 : 0, bits);
    uint64_t target = next - 4 + delta * 4;
    if (b->jcc) {
        tcg_out8(s, 0x0f);
        tcg_out8(s, b->jcc);
        s->tb_jmp_insn_offset[1] = tcg_current_code_size(s);
        tcg_out32(s, 0);
        x1_emit_exit(s, tb, 0, next);
        x1_emit_exit(s, tb, 1, target);
    } else {
        x1_emit_exit(s, tb, 0, target);
    }
    if ((void *)s->code_ptr > s->code_gen_highwater) return -1;
    for (unsigned i = 0; i < b->count; ++i) {
        memset(s->gen_insn_data[i], 0, sizeof(s->gen_insn_data[i]));
        s->gen_insn_data[i][0] = tb->pc + 4 * i;
        s->gen_insn_end_off[i] = start + ends[i];
    }
    s->gen_insn_end_off[b->count - 1] = tcg_current_code_size(s);
    tcg_insn_unit *resume = s->code_buf + tb->iuwp_resume;
    tcg_patch32(resume - 4, s->code_ptr - resume);
    tcg_out_movi(s, TCG_TYPE_PTR, tcg_target_call_iarg_regs[1], (uintptr_t)tb);
    tcg_out_jmp(s, s->iuwp_poll_entry);
    if ((void *)s->code_ptr > s->code_gen_highwater) return -1;
    int result = tcg_out_pool_finalize(s);
    if (result < 0) return result;
    flush_icache_range((uintptr_t)s->code_buf, (uintptr_t)s->code_ptr);
    ++ctx->replayed;
    ctx->conditional += b->jcc != 0;
    if (ctx->ready) {
        ++ctx->early_hits;
        ctx->early_words += b->count;
    }
    return tcg_current_code_size(s);
}
