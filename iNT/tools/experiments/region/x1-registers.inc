/* SPDX-License-Identifier: GPL-2.0-or-later
 * Allocate the fall-through (or a forward B) and its successor together.
 * Only total, side-effect-free register operations are eligible. There is
 * no stack or host call in the leaf. RCX is env, RDX is reserved for stats,
 * RAX/R10 and XMM0 are scratch. Dirty values remain in R8/R9/R11 and
 * XMM1..4 across the guest edge. Each side exit has its own snapshot. */
typedef struct {
    uint32_t ops[6], compare, branch;
    unsigned count;
    uint64_t next, target;
} X1Part;

typedef struct {
    unsigned gpr[3], vec[4], ng, nv;
    uint32_t carried, carried_v;
    unsigned forwards, vectors, killed;
} X1Allocation;

static bool x1_vector_op(uint32_t w)
{
    switch (w & 0xffe0fc00u) {
    case 0x4e201c00u: case 0x4ea01c00u: case 0x6e201c00u: /* AND ORR EOR */
    case 0x4ea08400u: case 0x6ea08400u: /* ADD, SUB .4S */
        return true;
    }
    return false;
}

static bool x1_scalar_op(uint32_t w)
{
    if ((w & 31) == 31) return false;
    switch (w & 0x7fe0fc00u) {
    case 0x0b000000: case 0x4b000000: /* ADD SUB with no shift */
    case 0x0a000000: case 0x2a000000: case 0x4a000000: /* AND ORR EOR */
        return true;
    }
    /* ADD/SUB (immediate) with no SP or shift. */
    return (w & 0x3fc00000u) == 0x11000000u && ((w >> 5) & 31) != 31;
}

static bool x1_compare_op(uint32_t w)
{
    return (w & 0x7fe0fc1fu) == 0x6b00001fu ||
           ((w & 0x7fc0001fu) == 0x7100001fu && ((w >> 5) & 31) != 31);
}

static bool x1_part(DisasContext *s, const uint8_t *p, uint64_t pc, X1Part *part)
{
    uc_engine *uc = s->uc;
    for (unsigned i = 0; i < ARRAY_SIZE(part->ops); ++i, pc += 4) {
        if (pc < s->pc_curr || ((pc ^ s->pc_curr) & TARGET_PAGE_MASK) ||
            x1_visible(uc, pc)) return false;
        uint32_t w = ldl_le_p(p + (pc - s->pc_curr));
        part->count++;
        if (part->compare) {
            if ((w & 0xff000010u) != 0x54000000u || (w & 15) >= 14) return false;
        } else if (x1_compare_op(w)) {
            part->compare = w;
            continue;
        } else if (x1_scalar_op(w) || x1_vector_op(w)) {
            if (x1_vector_op(w) && (s->fp_excp_el || vec_full_reg_size(s) != 16 ||
                                     !dc_isar_feature(aa64_fp_simd, s))) return false;
            part->ops[i] = w;
            continue;
        }
        part->branch = w;
        part->next = pc + 4;
        if ((w >> 26) == 5) {
            part->next = part->target = pc + sextract32(w, 0, 26) * 4;
        } else if (part->compare || (w & 0x7e000000u) == 0x34000000u) {
            part->target = pc + sextract32(w, 5, 19) * 4;
        } else if ((w & 0x7e000000u) == 0x36000000u) {
            part->target = pc + sextract32(w, 5, 14) * 4;
        } else return false;
        return true;
    }
    return false;
}

static const uint8_t x1_regs[] = {8, 9, 11};

static void x1_operand(X1Emitter *b, X1Allocation *a, unsigned reg, unsigned dst)
{
    if (reg == 31) {
        if (dst == 0) { X1_OP(0x31, 0xc0); }
        else { X1_OP(0x45, 0x31, 0xd2); }
        return;
    }
    for (unsigned i = 0; i < a->ng; ++i) {
        if (a->gpr[i] != reg) continue;
        if (a->carried & (1u << reg)) a->forwards++;
        X1_OP(dst ? 0x4d : 0x4c, 0x89, 0xc0 | ((x1_regs[i] & 7) << 3) | (dst & 7));
        return;
    }
    x1_trace_metric(b, X1_M_leaf_load, 1);
    X1_OP(dst ? 0x4c : 0x48, 0x8b, 0x81 | ((dst & 7) << 3));
    x1_u32(b, offsetof(CPUARMState, xregs) + 8 * reg);
}

/* The first two inputs are consumed before assigning the destination.
 * A later overwrite kills the previous writeback on this path only. */
static void x1_integer(X1Emitter *b, X1Allocation *a, uint32_t w, bool cmp)
{
    bool wide = w >> 31;
    unsigned dst = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
    x1_operand(b, a, rn, 0);
    if (w & (1u << 28)) {
        if (wide) x1_byte(b, 0x48);
        x1_byte(b, (w & (1u << 30)) ? 0x2d : 0x05);
        x1_u32(b, (w >> 10) & 4095);
    } else {
        x1_operand(b, a, rm, 10);
        unsigned op = (w >> 29) & 3;
        static const uint8_t logical[] = {0x21, 0x09, 0x31};
        uint8_t opcode = (w & (1u << 24)) ? (op & 2 ? 0x29 : 0x01) : logical[op];
        X1_OP(wide ? 0x4c : 0x44, opcode, 0xd0);
    }
    if (cmp) return;
    unsigned i = 0;
    while (i < a->ng && a->gpr[i] != dst) ++i;
    if (i == ARRAY_SIZE(a->gpr)) { b->failed = true; return; }
    if (i == a->ng) a->gpr[a->ng++] = dst;
    else ++a->killed;
    a->carried &= ~(1u << dst);
    X1_OP(0x49, 0x89, 0xc0 | (x1_regs[i] & 7));
}

static void x1_vec_source(DisasContext *s, X1Emitter *b, X1Allocation *a,
                          unsigned src, unsigned prefix, unsigned op)
{
    unsigned i = 0;
    while (i < a->nv && a->vec[i] != src) ++i;
    if (a->carried_v & (1u << src)) ++a->vectors;
    if (i < a->nv) {
        X1_OP(prefix, 0x0f, op, 0xc0 | (i + 1));
    } else {
        /* SSE2 arithmetic memory operands require 16-byte alignment. */
        unsigned off = offsetof(CPUARMState, vfp.zregs[src]);
        if (op != 0x6f) {
            X1_OP(0xf3, 0x0f, 0x6f, 0xa9); x1_u32(b, off); /* XMM5 */
            X1_OP(prefix, 0x0f, op, 0xc5);
        } else {
            X1_OP(0xf3, 0x0f, 0x6f, 0x81); x1_u32(b, off);
        }
    }
}

static void x1_vector(DisasContext *s, X1Emitter *b, X1Allocation *a, uint32_t w)
{
    unsigned dst = w & 31, i = 0;
    uint8_t op;
    switch (w & 0xffe0fc00u) {
    case 0x4e201c00u: op = 0xdb; break;
    case 0x4ea01c00u: op = 0xeb; break;
    case 0x6e201c00u: op = 0xef; break;
    case 0x4ea08400u: op = 0xfe; break;
    default: op = 0xfa; break;
    }
    x1_vec_source(s, b, a, (w >> 5) & 31, 0xf3, 0x6f);
    x1_vec_source(s, b, a, (w >> 16) & 31, 0x66, op);
    while (i < a->nv && a->vec[i] != dst) ++i;
    if (i == ARRAY_SIZE(a->vec)) { b->failed = true; return; }
    if (i == a->nv) a->vec[a->nv++] = dst;
    else ++a->killed;
    a->carried_v &= ~(1u << dst);
    X1_OP(0x66, 0x0f, 0x6f, 0xc0 | ((i + 1) << 3)); /* movdqa xmmN,xmm0 */
}

static unsigned x1_apply(DisasContext *s, X1Emitter *b, X1Allocation *a,
                         const X1Part *part)
{
    unsigned w = part->branch;
    for (unsigned i = 0; i < ARRAY_SIZE(part->ops) && part->ops[i]; ++i) {
        if (x1_vector_op(part->ops[i])) x1_vector(s, b, a, part->ops[i]);
        else x1_integer(b, a, part->ops[i], false);
    }
    if (part->compare) {
        static const uint8_t tests[14] = {
            4, 5, 3, 2, 8, 9, 0, 1, 7, 6, 13, 12, 15, 14
        };
        x1_integer(b, a, part->compare, true);
        return tests[w & 15];
    }
    if (w >> 26 == 5) return 16;
    x1_operand(b, a, w & 31, 0);
    if (w & (1u << 25)) {
        X1_OP(0x48, 0x0f, 0xba, 0xe0, ((w >> 26) & 32) | ((w >> 19) & 31));
        return w & (1u << 24) ? 2 : 3; /* BT sets carry */
    }
    if (w >> 31) x1_byte(b, 0x48);
    X1_OP(0x85, 0xc0);
    return w & (1u << 24) ? 5 : 4;
}

static void x1_publish_regs(DisasContext *s, X1Emitter *b, const X1Key *k,
                            const X1Allocation *a, uint32_t cmp)
{
    /* Only MOV instructions before capturing the flags of the final CMP. */
    for (unsigned i = 0; i < a->ng; ++i)
        x1_gpr_raw(b, 0x89, (enum X1Physical)x1_regs[i], a->gpr[i]);
    for (unsigned i = 0; i < a->nv; ++i) {
        X1_OP(0xf3, 0x0f, 0x7f, 0x81 | ((i + 1) << 3));
        x1_u32(b, offsetof(CPUARMState, vfp.zregs[a->vec[i]]));
    }
    if (cmp >> 31) {
        X1_OP(0x49, 0x89, 0xc0); /* R8 = difference */
        x1_sub_flags(b, k);
    } else if (cmp) {
        X1_OP(0x41, 0x0f, 0x93, 0xc2, 0x41, 0x0f, 0x90, 0xc1,
              0x45, 0x0f, 0xb6, 0xd2, 0x41, 0xc1, 0xe1, 31);
        X1_OP(0x44, 0x89, 0x91); x1_u32(b, k->cf);
        X1_OP(0x44, 0x89, 0x89); x1_u32(b, k->vf);
        X1_OP(0x89, 0x81); x1_u32(b, k->nf);
        X1_OP(0x89, 0x81); x1_u32(b, k->zf);
    }
    x1_trace_metric(b, X1_M_leaf_store, a->ng);
}

static unsigned x1_allocate(DisasContext *s, const X1Key *k, uint8_t *out,
                            const X1Part *first, const X1Part *second)
{
    X1Emitter code = { .bytes = out, .profile = s->uc->x1_profile };
    X1Emitter *b = &code;
    X1Allocation a = {0};
    x1_trace_metric(b, X1_M_trace, 1);
    x1_trace_metric(b, X1_M_trace_insns, first->count);
    unsigned test = x1_apply(s, b, &a, first);
    if (test != 16) x1_jump(b, 0x80 | test, L_HIT);
    X1Allocation head = a;
    for (unsigned i = 0; i < a.ng; ++i) a.carried |= 1u << a.gpr[i];
    for (unsigned i = 0; i < a.nv; ++i) a.carried_v |= 1u << a.vec[i];
    a.killed = 0;
    x1_charge(b, k, 1, second->count, L_SLOW);
    test = x1_apply(s, b, &a, second);
    if (!a.forwards && !a.vectors && !a.killed && !first->compare) return 0;
    /* EDX returns the selected exit after any NZCV publication. */
    if (test == 16) { X1_OP(0xba, 0, 0, 0, 0); }
    else { X1_OP(0x0f, 0x90 | test, 0xc2, 0x0f, 0xb6, 0xd2); }
    x1_publish_regs(s, b, k, &a, second->compare);
    x1_trace_metric(b, X1_M_trace_insns, second->count);
    x1_trace_metric(b, X1_M_trace_edges, 1);
    x1_trace_metric(b, X1_M_trace_tail, second->count);
    x1_trace_metric(b, X1_M_trace_forward, a.forwards);
    x1_trace_metric(b, X1_M_trace_vector, a.vectors);
    x1_trace_metric(b, X1_M_trace_dead, a.killed);
    x1_trace_metric(b, X1_M_trace_flags, first->compare != 0);
    X1_OP(0x89, 0xd0);
    x1_jump(b, 0, L_DONE);
    b->label[L_SLOW] = b->size;
    x1_trace_metric(b, X1_M_trace_poll, 1);
    X1_OP(0xba, 3, 0, 0, 0);
    x1_jump(b, 0, L_FLAGS);
    b->label[L_HIT] = b->size;
    X1_OP(0xba, 2, 0, 0, 0);
    b->label[L_FLAGS] = b->size;
    /* A budget miss clobbers x86 flags. Reconstruct the first CMP only
     * for the side exits that can observe it. No second-block effects. */
    if (first->compare) x1_integer(b, &head, first->compare, true);
    x1_publish_regs(s, b, k, &head, first->compare);
    X1_OP(0x89, 0xd0);
    b->label[L_DONE] = b->size;
    return x1_finish(b);
}

static bool x1_register_region(DisasContext *s, uint32_t word)
{
    uc_engine *uc = s->uc;
    TCGContext *tcg = uc->tcg_ctx;
    TranslationBlock *tb = s->base.tb;
    if (!uc->x1_trace || s->base.num_insns != 1 ||
        !(x1_scalar_op(word) || x1_compare_op(word) || x1_vector_op(word)) ||
        !tcg->iuwp_entry_poll || !uc->iuwp_identity_ram || !iuwp_pair_q(s) ||
        (uc->iuwp_dispatch_stats && !uc->x1_profile) ||
        TARGET_PAGE_BITS != 14 || s->base.singlestep_enabled || s->ss_active ||
        s->btype || s->sctlr_b || tcg->native_in || tcg->native_out ||
        (tb->cflags & (CF_NOCACHE | CF_LAST_IO | CF_USE_ICOUNT | CF_PARALLEL | CF_COUNT_MASK)) ||
        HOOK_EXISTS(uc, UC_HOOK_EDGE_GENERATED) || HOOK_EXISTS(uc, UC_HOOK_CODE) ||
        HOOK_EXISTS(uc, UC_HOOK_BLOCK) || HOOK_EXISTS(uc, UC_HOOK_TCG_OPCODE) ||
        HOOK_EXISTS(uc, UC_HOOK_MEM_FETCH)) return false;
    CPUARMState *env = uc->cpu->env_ptr;
    const uint8_t *p = tlb_vaddr_to_host(env, s->pc_curr, MMU_INST_FETCH,
                                         cpu_mmu_index(env, true));
    X1Part first = {0}, second = {0};
    if (!p || !x1_part(s, p, s->pc_curr, &first) ||
        first.next < s->pc_curr + first.count * 4 ||
        !x1_part(s, p, first.next, &second) ||
        (first.compare && !second.compare)) return false;
    X1Key k = x1_key(s);
    X1Context *ctx = &tcg->lookup;
    X1Block *leaf = &ctx->registers;
    leaf->length = x1_allocate(s, &k, leaf->bytes, &first, &second);
    if (!leaf->length) return false;
    ctx->current = leaf;
    tb->lookup_span = first.next - s->pc_curr + second.count * 4;
    for (unsigned i = 1; i < first.count; ++i)
        tcg_gen_insn_start(tcg, s->pc_curr + 4 * i, 0, 0);
    s->base.num_insns = first.count;
    s->base.pc_next = s->pc_curr + first.count * 4;
    TCGLabel *stop = gen_new_label(tcg), *taken = gen_new_label(tcg);
    /* Common compare ladders share an exit. Reuse its direct link instead
     * of falling through to a second lookup for the same guest PC. */
    bool separate = second.target != second.next && second.target != first.target;
    TCGLabel *tail = separate ? gen_new_label(tcg) : taken;
    TCGv_i32 id = x1_issue(tcg, ctx);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, id, 3, stop);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, id, 2, taken);
    if (second.target != second.next)
        tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, id, 1, tail);
    tcg_temp_free_i32(tcg, id);
    gen_goto_tb(s, 0, second.next);
    if (separate) {
        gen_set_label(tcg, tail);
        x1_leave(tcg, second.target);
    }
    gen_set_label(tcg, stop);
    x1_leave(tcg, first.next);
    gen_set_label(tcg, taken);
    gen_goto_tb(s, 1, first.target);
    return true;
}
#undef X1_OP
