/* SPDX-License-Identifier: GPL-2.0-or-later
 * Profile eligible edges in the original TB. Re-decode the winning
 * successor after invalidation and lower it into the same TCG graph.
 * A heat entry is only a hint. It never supplies code or a destination. */
static void x1_note(DisasContext *s, unsigned metric, unsigned n)
{
    if (!s->uc->x1_profile || !n) return;
    TCGContext *t = s->uc->tcg_ctx;
    intptr_t off = (intptr_t)offsetof(ArchCPU, neg.x1_flow) -
                   (intptr_t)offsetof(ArchCPU, env) + 8 * metric;
    TCGv_i64 value = tcg_temp_new_i64(t);
    tcg_gen_ld_i64(t, value, t->cpu_env, off);
    tcg_gen_addi_i64(t, value, value, n);
    tcg_gen_st_i64(t, value, t->cpu_env, off);
    tcg_temp_free_i64(t, value);
}

static bool x1_admit(DisasContext *s)
{
    uc_engine *uc = s->uc;
    TCGContext *t = uc->tcg_ctx;
    return t->iuwp_entry_poll && uc->iuwp_identity_ram && iuwp_pair_q(s) &&
        TARGET_PAGE_BITS == 14 && !s->base.singlestep_enabled && !s->ss_active &&
        !s->btype && !s->sctlr_b && !t->native_in && !t->native_out &&
        (!uc->iuwp_dispatch_stats || uc->x1_profile) &&
        !(s->base.tb->cflags & (CF_NOCACHE | CF_LAST_IO | CF_USE_ICOUNT |
                                CF_PARALLEL | CF_COUNT_MASK)) &&
        !HOOK_EXISTS(uc, UC_HOOK_EDGE_GENERATED) && !HOOK_EXISTS(uc, UC_HOOK_CODE) &&
        !HOOK_EXISTS(uc, UC_HOOK_BLOCK) && !HOOK_EXISTS(uc, UC_HOOK_TCG_OPCODE) &&
        !HOOK_EXISTS(uc, UC_HOOK_MEM_FETCH);
}

/* Never probe another code page or fuse over a debugger-visible PC. */
static const uint8_t *x1_next_bytes(DisasContext *s, uint64_t pc, unsigned n)
{
    uc_engine *uc = s->uc;
    CPUARMState *env = uc->cpu->env_ptr;
    uint64_t end = pc + 4 * n;
    if (pc < s->base.pc_next || end <= pc || (pc & 3) ||
        ((s->base.tb->pc ^ (end - 1)) & TARGET_PAGE_MASK)) return NULL;
    for (unsigned i = 0; i < n; ++i)
        if (x1_visible(uc, pc + i * 4)) return NULL;
    return tlb_vaddr_to_host(env, pc, MMU_INST_FETCH, cpu_mmu_index(env, true));
}

static void x1_reserve(DisasContext *s, unsigned count, TCGLabel *retry)
{
    TCGContext *t = s->uc->tcg_ctx;
    intptr_t neg = (intptr_t)offsetof(ArchCPU, neg) - (intptr_t)offsetof(ArchCPU, env);
    intptr_t budget = neg + offsetof(CPUNegativeOffsetState, iuwp_budget);
    TCGv_i32 value = tcg_temp_local_new_i32(t), guard = tcg_temp_new_i32(t);
    tcg_gen_ld_i32(t, value, t->cpu_env, budget);
    tcg_gen_addi_i32(t, value, value, (1 << 16) | count);
    tcg_gen_ld16u_i32(t, guard, t->cpu_env,
                     neg + offsetof(CPUNegativeOffsetState, icount_decr.u16.high));
    tcg_gen_or_i32(t, guard, guard, value);
    tcg_gen_andi_i32(t, guard, guard, 0x80008000u);
    tcg_gen_brcondi_i32(t, TCG_COND_NE, guard, 0, retry);
    tcg_temp_free_i32(t, guard);
    tcg_gen_st_i32(t, value, t->cpu_env, budget);
    tcg_temp_free_i32(t, value);
}

static void x1_return(DisasContext *s)
{
    TCGContext *t = s->uc->tcg_ctx;
    gen_a64_set_pc(s, cpu_reg(s, 30));
    iuwp_gen_lookup_and_goto_ptr(t, X1_RETURN);
    s->base.is_jmp = DISAS_NORETURN;
}

static bool x1_arc_return(DisasContext *s, uint64_t pc)
{
    const uint8_t *p = x1_next_bytes(s, pc, 1);
    if (!p || ldl_le_p(p) != 0xd65f03c0u) return false;
    TranslationBlock *tb = s->base.tb;
    tb->lookup_span = MAX(tb->lookup_span, pc + 4 - tb->pc);
    TCGContext *t = s->uc->tcg_ctx;
    TCGLabel *retry = gen_new_label(t);
    x1_reserve(s, 1, retry);
    x1_note(s, X1_M_arc_return, 1);
    x1_return(s);
    gen_set_label(t, retry);
    x1_note(s, X1_M_tier_poll, 1);
    x1_leave(t, pc);
    return true;
}

typedef struct {
    uint32_t op[5], terminal;
    unsigned count;
    bool witness;
} X1Tail;

static bool x1_test(uint32_t w)
{
    return (w & 0x7c000000u) == 0x34000000u && (w & 31) != 31;
}

static uint64_t x1_test_mask(uint32_t word)
{
    if (word & (1u << 25))
        return UINT64_C(1) << (((word >> 26) & 32) | ((word >> 19) & 31));
    return word >> 31 ? UINT64_MAX : UINT32_MAX;
}

static bool x1_decode_tail(DisasContext *s, const uint8_t *current,
                           uint64_t dest, uint32_t head, X1Tail *tail)
{
    uc_engine *uc = s->uc;
    if (dest < s->base.pc_next || (dest & 3) ||
        ((dest ^ s->pc_curr) & TARGET_PAGE_MASK)) return false;
    const uint8_t *p = current + (dest - s->pc_curr);
    for (unsigned i = 0; i <= ARRAY_SIZE(tail->op); ++i) {
        uint64_t pc = dest + 4 * i;
        if ((pc ^ dest) & TARGET_PAGE_MASK) return false;
        uint32_t w = ldl_le_p(p + 4 * i);
        if (w == 0xd65f03c0u || x1_test(w)) {
            if (!i && !x1_test(w)) return false;
            tail->terminal = w;
            tail->count = i + 1;
            /* Low-bit descriptor guard, pointer result and a zero status.
             * The preceding acquire and any authentication stay in TCG. */
            tail->witness = i == 2 && (head & 0xfef80000u) == 0x36000000u &&
                (tail->op[0] & 0xffe0ffffu) == 0xaa0003e0u &&
                ((tail->op[0] >> 16) & 31) == (head & 31) &&
                tail->op[1] == 0xd2800001u && w == 0xd65f03c0u;
            /* Standalone RET has two patchable slots. Don't replace it
             * with a helper or retrain trivial direct jumps. Prioritize
             * provable branches and multi-op conditional tails. */
            if (tail->witness && uc->x1_metadata) return true;
            if (!uc->x1_hot || !x1_test(w)) return false;
            if (!i) return x1_test(head) && (head & 31) == (w & 31) &&
                           x1_test_mask(head) == x1_test_mask(w);
            return i >= 2 || ((tail->op[0] & 0x7f80001fu) ==
                              (0x52800000u | (w & 31)));
        }
        if (i == ARRAY_SIZE(tail->op) || (w & 31) == 31) return false;
        bool move = (w & 0x7fe0ffe0u) == 0x2a0003e0u && ((w >> 16) & 31) != 31;
        bool imm = (w & 0x7f800000u) == 0x52800000u &&
                   ((w >> 31) || !(w & (1u << 22)));
        bool add = (w & 0x3fc00000u) == 0x11000000u && ((w >> 5) & 31) != 31;
        if (!move && !imm && !add) return false;
        tail->op[i] = w;
    }
    return false;
}

static void x1_inline(DisasContext *s, unsigned edge, uint64_t dest, uint32_t head,
                      const X1Tail *tail, bool witness)
{
    TCGContext *t = s->uc->tcg_ctx;
    TranslationBlock *tb = s->base.tb;
    TCGLabel *retry = gen_new_label(t);
    tb->lookup_span = MAX(tb->lookup_span, dest + 4 * tail->count - tb->pc);
    x1_reserve(s, tail->count, retry);
    if (witness) {
        x1_note(s, X1_M_witness, 1);
        x1_note(s, X1_M_witness_tail, tail->count);
    } else {
        x1_note(s, edge ? X1_M_hot_taken : X1_M_hot_fall, 1);
        x1_note(s, X1_M_hot_tail, tail->count);
    }

    /* Constants stay virtual until their last definition. No accepted
     * operation can fault or observe a partial tail between polls. */
    uint32_t known = 0, written = 0;
    uint64_t values[31];
    for (unsigned i = 0; i + 1 < tail->count; ++i) {
        uint32_t w = tail->op[i];
        unsigned dst = w & 31;
        bool wide = w >> 31;
        if ((w & 0x7f800000u) == 0x52800000u) {
            values[dst] = (uint64_t)((w >> 5) & 0xffff) << (16 * ((w >> 21) & 3));
            known |= 1u << dst;
        } else {
            bool move = (w & 0x7fe0ffe0u) == 0x2a0003e0u;
            unsigned src = (w >> (move ? 16 : 5)) & 31;
            int step = move ? 0 : (int)((w >> 10) & 4095);
            if (w & (1u << 30)) step = -step;
            if (known & (1u << src)) {
                uint64_t result = values[src] + step;
                values[dst] = wide ? result : (uint32_t)result;
                known |= 1u << dst;
                x1_note(s, X1_M_hot_constant, 1);
            } else {
                TCGv_i64 out = cpu_reg(s, dst);
                tcg_gen_addi_i64(t, out, cpu_reg(s, src), step);
                if (!wide) tcg_gen_ext32u_i64(t, out, out);
                known &= ~(1u << dst);
            }
        }
        written |= 1u << dst;
    }
    for (uint32_t mask = known; mask; mask &= mask - 1) {
        unsigned r = __builtin_ctz(mask);
        tcg_gen_movi_i64(t, cpu_reg(s, r), values[r]);
    }

    uint64_t pc = dest + 4 * (tail->count - 1);
    uint32_t w = tail->terminal;
    if (w == 0xd65f03c0u) {
        x1_return(s);
    } else {
        unsigned r = w & 31;
        uint64_t mask = x1_test_mask(w);
        bool nonzero = (w >> 24) & 1;
        uint64_t taken = pc + sextract32(w, 5, (w & (1u << 25)) ? 14 : 19) * 4;
        bool repeated = x1_test(head) && (head & 31) == r &&
                        !(written & (1u << r)) && mask == x1_test_mask(head);
        if ((known & (1u << r)) || repeated) {
            bool value = repeated ? (edge == ((head >> 24) & 1)) : !!(values[r] & mask);
            x1_note(s, X1_M_hot_elide, 1);
            gen_goto_tb(s, edge, value == nonzero ? taken : pc + 4);
        } else {
            TCGLabel *other = gen_new_label(t);
            TCGv_i64 tmp = tcg_temp_new_i64(t);
            tcg_gen_andi_i64(t, tmp, cpu_reg(s, r), mask);
            tcg_gen_brcondi_i64(t, nonzero ? TCG_COND_NE : TCG_COND_EQ, tmp, 0, other);
            tcg_temp_free_i64(t, tmp);
            gen_goto_tb(s, edge, pc + 4);
            gen_set_label(t, other);
            x1_leave(t, taken);
        }
    }
    gen_set_label(t, retry);
    x1_note(s, X1_M_tier_poll, 1);
    x1_leave(t, dest);
}

static void x1_edge(DisasContext *s, const uint8_t *current, unsigned edge,
                    uint64_t dest, uint32_t head)
{
    uc_engine *uc = s->uc;
    X1Tail tail = {0};
    if (current && x1_decode_tail(s, current, dest, head, &tail)) {
        for (unsigned i = 0; i < tail.count; ++i) {
            if (x1_visible(uc, dest + 4 * i)) {
                gen_goto_tb(s, edge, dest);
                return;
            }
        }
        TranslationBlock *tb = s->base.tb;
        if (uc->x1_metadata && tail.witness) {
            x1_inline(s, edge, dest, head, &tail, true);
            return;
        }
        if (uc->x1_hot && use_goto_tb(s, edge, dest)) {
            X1Hot *slot = x1_hot_slot(&uc->tcg_ctx->lookup, tb->pc);
            if (slot->pc == tb->pc && slot->edge) {
                if (slot->edge == edge + 1) {
                    if (uc->x1_profile) cpu_neg(uc->cpu)->x1_flow[X1_M_hot_compile]++;
                    x1_inline(s, edge, dest, head, &tail, false);
                    return;
                }
            } else {
                tb->x1_watch |= 1u << edge;
                tb->x1_heat[edge] = 0u - X1_THRESHOLD;
            }
        }
    }
    gen_goto_tb(s, edge, dest);
}

/* Both successors share one admission and non-faulting code translation.
 * Only a low-bit guard can start a witness when P3 is disabled. */
static void x1_edges(DisasContext *s, uint64_t addr, uint32_t head, TCGLabel *match)
{
    uc_engine *uc = s->uc;
    const uint8_t *current = NULL;
    if ((uc->x1_hot || (uc->x1_metadata && (head & 0xfef80000u) == 0x36000000u)) &&
        !((s->pc_curr ^ s->base.tb->pc) & TARGET_PAGE_MASK) &&
        s->base.pc_next > s->pc_curr && x1_admit(s)) {
        CPUARMState *env = uc->cpu->env_ptr;
        current = tlb_vaddr_to_host(env, s->pc_curr, MMU_INST_FETCH,
                                    cpu_mmu_index(env, true));
    }
    x1_edge(s, current, 0, s->base.pc_next, head);
    gen_set_label(uc->tcg_ctx, match);
    x1_edge(s, current, 1, addr, head);
}
