/* SPDX-License-Identifier: GPL-2.0-or-later
 * Decode a message lookup graph at the closing B.NE. The normal frontend
 * retains the faultable pair load and any preceding bucket calculation.
 * A proven hit can continue through both modifier operations and BR[A/B].
 */
typedef struct {
    uint64_t head, tail, miss;
    unsigned key, selector, cursor, bound, klass;
    uint32_t dispatch;
} LookupRegion;

#include "x1-x64.inc"

static void disas_uncond_b_reg(DisasContext *, uint32_t);

static bool x1_visible(uc_engine *uc, uint64_t pc)
{
    return uc_addr_is_exit(uc, pc) || cpu_breakpoint_test(uc->cpu, pc, ~0);
}

static bool lookup_region_decode(DisasContext *s, uint64_t tail, LookupRegion *r, X1Key *k)
{
    uc_engine *uc = s->uc; /* TARGET_PAGE_MASK is a per-engine property. */
    TCGContext *tcg = uc->tcg_ctx;
    TranslationBlock *tb = s->base.tb;
    CPUState *cpu = s->uc->cpu;
    uint64_t branch = s->pc_curr;
    if (s->base.num_insns < 3 || s->iuwp_cmp_next != s->base.num_insns ||
        !s->iuwp_cmp_sf || s->iuwp_cmp_rm < 0 || tail <= branch || tail + 11 < tail ||
        TARGET_PAGE_BITS != 14 || HOOK_EXISTS(uc, UC_HOOK_EDGE_GENERATED) ||
        ((tb->pc ^ (tail + 11)) & TARGET_PAGE_MASK) ||
        !tcg->iuwp_entry_poll || !s->uc->iuwp_identity_ram || !iuwp_pair_q(s) ||
        s->base.singlestep_enabled || s->ss_active || s->btype || s->sctlr_b ||
        tcg->native_in || tcg->native_out || (uc->iuwp_dispatch_stats && !uc->x1_profile) ||
        (tb->cflags & (CF_NOCACHE | CF_LAST_IO | CF_USE_ICOUNT | CF_PARALLEL)) ||
        HOOK_EXISTS(s->uc, UC_HOOK_CODE) || HOOK_EXISTS(s->uc, UC_HOOK_BLOCK) ||
        HOOK_EXISTS(s->uc, UC_HOOK_TCG_OPCODE) || HOOK_EXISTS(s->uc, UC_HOOK_MEM_FETCH))
        return false;

    /* Read only the already resident plain instruction page. The extra
     * bytes become invalidation dependencies, never extra entry charges. */
    CPUARMState *env = cpu->env_ptr;
    const uint8_t *p = tlb_vaddr_to_host(env, branch, MMU_INST_FETCH,
                                         cpu_mmu_index(env, true));
    if (!p) return false;
    uint32_t load = ldl_le_p(p - 8);
    if ((load & 0xffc00000u) != 0xa8c00000u) return false; /* LDP X post */
    unsigned cursor = (load >> 5) & 31, key = s->iuwp_cmp_rn;
    if (cursor == 31 || (key != (load & 31) && key != ((load >> 10) & 31)))
        return false;
    const uint8_t *edge = p;
    p += tail - branch;
    uint32_t test = ldl_le_p(p), cmp = ldl_le_p(p + 4), back = ldl_le_p(p + 8);
    if ((test & 0xff00001fu) != (0xb4000000u | key) ||
        (cmp & 0xffe0ffffu) != (0xeb00001fu | (cursor << 5)) ||
        ((cmp >> 16) & 31) == 31 ||
        (back & 0xff00001fu) != 0x54000002u ||
        tail + 8 + sextract32(back, 5, 19) * 4 != branch - 8)
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        if (x1_visible(uc, tail + 4 * i)) return false;
        k->words[i] = ldl_le_p(edge - 8 + 4 * i);
        k->words[3 + i] = ldl_le_p(p + 4 * i);
    }
    *r = (LookupRegion){ .head = branch - 8, .tail = tail,
        .miss = tail + sextract32(test, 5, 19) * 4, .key = key,
        .selector = s->iuwp_cmp_rm, .cursor = cursor, .bound = (cmp >> 16) & 31 };

    /* Admit the hit arm only if both unshifted EORs update the modifier,
     * the target is the other loaded word, and every inner PC is ordinary.
     * A different hit sequence still benefits from the miss specialization. */
    if (tail != branch + 16) return true;
    uint32_t a = ldl_le_p(edge + 4), b = ldl_le_p(edge + 8), j = ldl_le_p(edge + 12);
    unsigned reg = r->bound, klass = (b >> 16) & 31;
    unsigned target = (load & 31) == key ? (load >> 10) & 31 : load & 31;
    uint32_t eor = 0xca000000u | (reg << 5) | reg;
    if (a != (eor | (r->selector << 16)) || b != (eor | (klass << 16)) ||
        target == 31 || target == reg || target == key || klass == 31 ||
        reg == klass || reg == r->selector || reg == key ||
        x1_visible(uc, branch + 4) || x1_visible(uc, branch + 8) ||
        x1_visible(uc, branch + 12)) return true;
    if (j != (0xd61f0000u | (target << 5)) &&
        (!dc_isar_feature(aa64_pauth, s) ||
         (j & ~0x400u) != (0xd71f0800u | (target << 5) | reg))) return true;
    r->dispatch = j;
    r->klass = klass;
    k->words[6] = a;
    k->words[7] = b;
    k->words[8] = j;
    return true;
}

static const X1Block *x1_compile(X1Context *ctx, const X1Key *key, const LookupRegion *r)
{
    if (ctx->pack) {
        const X1Block *hit = x1_pack_find(ctx->pack, key);
        if (hit) {
            ctx->counts[X1_REUSED]++;
            return hit;
        }
    }
    for (unsigned i = 0; i < ARRAY_SIZE(ctx->entries); ++i) {
        const X1Block *block = &ctx->entries[i];
        if (block->length && !memcmp(&block->key, key, sizeof(*key))) {
            ctx->counts[X1_REUSED]++;
            return block;
        }
    }
    X1Block *block = &ctx->entries[ctx->next++ % ARRAY_SIZE(ctx->entries)];
    block->key = *key;
    block->length = ctx->pack ? 0 : x1_read(key, block->bytes, ctx->counts);
    if (!block->length) {
        block->length = key->kind == X1_LOOKUP ? x1_generate(block->bytes, key, r)
                                               : x1_generate_field(block->bytes, key);
        if (!block->length) return NULL;
        ctx->counts[X1_GENERATED]++;
        if (ctx->pack) x1_pack_add(ctx->pack, block);
        else x1_write(key, block->bytes, block->length, ctx->counts);
    }
    return block;
}

static void x1_leave(TCGContext *tcg, uint64_t pc)
{
    gen_a64_set_pc_im(tcg, pc);
    tcg_gen_lookup_and_goto_ptr(tcg);
}

static void x1_dispatch(DisasContext *s, const LookupRegion *r)
{
    TCGContext *tcg = s->uc->tcg_ctx;
    if ((r->dispatch & 0xfffffc1fu) != 0xd61f0000u && s->pauth_active) {
        TCGLabel *ready = gen_new_label(tcg);
        TCGv_i32 ok = tcg_temp_new_i32(tcg);
        gen_helper_x1_auth_ok(tcg, ok, tcg->cpu_env);
        tcg_gen_brcondi_i32(tcg, TCG_COND_NE, ok, 0, ready);
        tcg_temp_free_i32(tcg, ok);
        /* A trap needs the BR[A/B] instruction's own restore metadata.
         * Undo both XORs and the reserved block before re-entering it. */
        TCGv_i64 mod = cpu_reg(s, r->bound);
        tcg_gen_xor_i64(tcg, mod, mod, cpu_reg(s, r->klass));
        tcg_gen_xor_i64(tcg, mod, mod, cpu_reg(s, r->selector));
        intptr_t off = (intptr_t)offsetof(ArchCPU, neg.iuwp_budget) -
                       (intptr_t)offsetof(ArchCPU, env);
        TCGv_i32 budget = tcg_temp_new_i32(tcg);
        tcg_gen_ld_i32(tcg, budget, tcg->cpu_env, off);
        tcg_gen_subi_i32(tcg, budget, budget, (1u << 16) | 3);
        tcg_gen_st_i32(tcg, budget, tcg->cpu_env, off);
        tcg_temp_free_i32(tcg, budget);
        if (tcg->lookup.profile) {
            TCGv_ptr p = tcg_const_ptr(tcg, &tcg->lookup.counts[X1_REFUND]);
            TCGv_i64 n = tcg_temp_new_i64(tcg);
            tcg_gen_ld_i64(tcg, n, p, 0);
            tcg_gen_addi_i64(tcg, n, n, 1);
            tcg_gen_st_i64(tcg, n, p, 0);
            tcg_temp_free_i64(tcg, n);
            tcg_temp_free_ptr(tcg, p);
        }
        x1_leave(tcg, s->base.pc_next);
        gen_set_label(tcg, ready);
    }
    /* Reuse the architecture decoder for authentication, TBI and BTYPE.
     * The PC lookup uses the actual authenticated destination each time. */
    disas_uncond_b_reg(s, r->dispatch);
    iuwp_gen_lookup_and_goto_ptr(tcg, s->uc->x1_pic ? X1_MESSAGE : s->iuwp_lookup_kind);
    s->base.is_jmp = DISAS_NORETURN;
}

static X1Key x1_key(DisasContext *s)
{
    X1Context *ctx = &s->uc->tcg_ctx->lookup;
    X1Key k = {
        .flags = s->base.tb->flags, .regs = offsetof(CPUARMState, xregs),
        .nf = offsetof(CPUARMState, NF), .zf = offsetof(CPUARMState, ZF),
        .cf = offsetof(CPUARMState, CF), .vf = offsetof(CPUARMState, VF),
        .budget = (uint32_t)(offsetof(ArchCPU, neg.iuwp_budget) - offsetof(ArchCPU, env)),
        .stop = (uint32_t)(offsetof(ArchCPU, neg.icount_decr.u16.high) - offsetof(ArchCPU, env))
    };
    if (!ctx->configured) {
        ctx->configured = true;
        const char *stats = getenv("IUWP_REGION_STATS");
        ctx->profile = s->uc->x1_profile || (stats && !strcmp(stats, "1"));
    }
    k.profile = ctx->profile;
    return k;
}

static TCGv_i32 x1_issue(TCGContext *tcg, X1Context *ctx)
{
    TCGv_i32 result = tcg_temp_local_new_i32(tcg);
    TCGv_ptr counts = ctx->profile ? tcg_const_ptr(tcg, ctx->counts) : NULL;
    /* The call allocator syncs guest state, sets up RCX[/RDX] and assigns
     * EAX. The backend consumes this context marker only during codegen. */
    TCGOp *op = tcg_emit_op(tcg, INDEX_op_call);
    TCGOP_CALLO(op) = 1;
    TCGOP_CALLI(op) = ctx->profile ? 2 : 1;
    op->args[0] = tcgv_i32_arg(tcg, result);
    op->args[1] = tcgv_ptr_arg(tcg, tcg->cpu_env);
    if (ctx->profile) op->args[2] = tcgv_ptr_arg(tcg, counts);
    op->args[1 + TCGOP_CALLI(op)] = (TCGArg)ctx;
    op->args[2 + TCGOP_CALLI(op)] = 0; /* may read and write globals */
    if (ctx->profile) tcg_temp_free_ptr(tcg, counts);
    return result;
}

#include "x1-tier.inc"
static void iuwp_indirect_site(DisasContext *);
#include "x1-fields.inc"
#include "x1-metadata.inc"
#include "x1-registers.inc"

static bool lookup_region_emit(DisasContext *s, uint64_t tail)
{
    TCGContext *tcg = s->uc->tcg_ctx;
    X1Context *ctx = &tcg->lookup;
    LookupRegion r;
    X1Key k = x1_key(s);
    if (!lookup_region_decode(s, tail, &r, &k)) return false;
    ctx->current = x1_compile(ctx, &k, &r);
    if (!ctx->current) return false;
    ctx->counts[X1_SITES]++;
    s->base.tb->lookup_span = tail + 12 - s->base.tb->pc;

    /* The native leaf owns the CMP. Mark its earlier pure flag definitions
     * dead before the global sync so TCG can eliminate the eager writes. */
    tcg_gen_discard_i32(tcg, tcg->cpu_NF);
    tcg_gen_discard_i32(tcg, tcg->cpu_ZF);
    tcg_gen_discard_i32(tcg, tcg->cpu_CF);
    tcg_gen_discard_i32(tcg, tcg->cpu_VF);

    TCGv_i32 result = x1_issue(tcg, ctx);
    TCGLabel *hit = gen_new_label(tcg), *wrap = gen_new_label(tcg);
    TCGLabel *retry = gen_new_label(tcg), *miss = gen_new_label(tcg);
    TCGLabel *next = gen_new_label(tcg);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, result, X1_NEXT, next);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, result, X1_HIT, hit);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, result, X1_RETRY, retry);
    tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, result, X1_WRAP, wrap);
    if (r.dispatch) {
        tcg_gen_brcondi_i32(tcg, TCG_COND_EQ, result, X1_MISS, miss);
        x1_dispatch(s, &r);
    }
    tcg_temp_free_i32(tcg, result);
    gen_set_label(tcg, miss);
    x1_leave(tcg, r.miss);
    gen_set_label(tcg, retry);
    x1_leave(tcg, tail);
    gen_set_label(tcg, wrap);
    x1_leave(tcg, tail + 12);
    gen_set_label(tcg, hit);
    gen_goto_tb(s, 0, s->base.pc_next);
    gen_set_label(tcg, next);
    gen_goto_tb(s, 1, r.head);
    return true;
}

void iuwp_region_counters(uc_engine *uc, uint64_t counts[3])
{
    memcpy(counts, uc->tcg_ctx->lookup.counts, 3 * sizeof(*counts));
}

void iuwp_x1_counters(uc_engine *uc, uint64_t *counts)
{
    memcpy(counts, uc->tcg_ctx->lookup.counts, X1_COUNT * sizeof(*counts));
}

void iuwp_x1_flow(uc_engine *uc, uint64_t *out)
{
    CPUARMState *env = uc->cpu->env_ptr;
    memcpy(out, cpu_neg(env_cpu(env))->x1_flow, X1_METRICS_COUNT * sizeof(*out));
}

static void x1_early_stats(const X1Context *ctx)
{
    if (ctx->early_report)
        fprintf(stderr, "iNTX1Early hits=%" PRIu64 " words=%" PRIu64 " stubs=%" PRIu64 "\n",
                ctx->early_hits, ctx->early_words, ctx->stub_hits);
}

/* Keep phase snapshots cumulative. The marker itself is emitted by the
 * same bridge as the guest clock, independently of the host counters. */
void iuwp_x1_marker(uc_engine *uc)
{
    X1Context *ctx = &uc->tcg_ctx->lookup;
    if (ctx->warm)
        fprintf(stderr, "iNTX1Coverage translations=%" PRIu64 " replayed=%" PRIu64
                " conditional=%" PRIu64 "\n", ctx->translations, ctx->replayed,
                ctx->conditional);
    x1_early_stats(ctx);
    if (!uc->x1_profile) return;
    uint64_t f[X1_METRICS_COUNT];
    iuwp_x1_flow(uc, f);
    const uint64_t *c = uc->tcg_ctx->lookup.counts;
    uint64_t extra = 3 * (c[X1_FUSED] + c[X1_DISPATCH] - c[X1_REFUND]) +
                     c[X1_EMPTY] + 4 * c[X1_CAS] + 2 * c[X1_FIELD_READ];
    fprintf(stderr, "iNTX1");
#define X1_PRINT(name) fprintf(stderr, " " #name "=%" PRIu64, f[X1_M_##name]);
    X1_METRICS(X1_PRINT)
#undef X1_PRINT
    fprintf(stderr, " extra=%" PRIu64 " cas=%" PRIu64 " field=%" PRIu64
            " collision=%" PRIu64 " memory_exit=%" PRIu64 " lookup_slow=%" PRIu64
            " auth_exit=%" PRIu64 " promoted=%" PRIu64 "\n", extra, c[X1_CAS],
            c[X1_FIELD_READ], c[X1_COLLISION], c[X1_MEMORY_EXIT], c[X1_SLOW],
            c[X1_REFUND], c[X1_WRITABLE]);
}

/* Called after A64 context initialization and the entry exit check. The
 * pack contains only prefixes admitted by x1_shape at publication. Check
 * everything that can change independently of the decoded instructions. */
bool x1_early_block(DisasContextBase *db, CPUState *cpu)
{
    TranslationBlock *tb = db->tb;
    uc_engine *uc = cpu->uc;
    TCGContext *t = uc->tcg_ctx;
    const X1Body *b = x1_body_find(t->lookup.pack, tb->pc);
    if (!b || b->flags != tb->flags || b->cflags != tb->cflags ||
        b->cs_base != tb->cs_base || b->count > db->max_insns ||
        !FIELD_EX32(tb->flags, TBFLAG_ANY, AARCH64_STATE)) return false;
    DisasContext *dc = container_of(db, DisasContext, base);
    if (db->singlestep_enabled || dc->ss_active || dc->sctlr_b ||
        !uc->iuwp_budget || !uc->iuwp_local_stop || !uc->iuwp_identity_ram ||
        uc->snapshot_level || uc->iuwp_dispatch_stats || uc->x1_metadata ||
        uc->invalid_error != UC_ERR_OK || t->native_in || t->native_out ||
        t->native_peer_stats || !QTAILQ_EMPTY(&cpu->breakpoints) ||
        (tb->cflags & (CF_LAST_IO | CF_NOCACHE | CF_USE_ICOUNT | CF_PARALLEL | CF_INVALID)) ||
        HOOK_EXISTS(uc, UC_HOOK_CODE) || HOOK_EXISTS(uc, UC_HOOK_BLOCK) ||
        HOOK_EXISTS(uc, UC_HOOK_TCG_OPCODE) || HOOK_EXISTS(uc, UC_HOOK_MEM_FETCH) ||
        HOOK_EXISTS(uc, UC_HOOK_EDGE_GENERATED) ||
        tcg_regset_test_reg(t->reserved_regs, TCG_REG_RBX)) return false;
    /* A landing pad must pass the current page's BTI check. Keep the
     * original post-decode matcher for the resulting local IR. */
    if (dc->btype) {
        t->lookup.deferred = b;
        return false;
    }

    unsigned size = 4 * b->count;
    if ((tb->pc & 3) || tb->pc > UINT64_MAX - size ||
        (tb->pc & ~TARGET_PAGE_MASK) + size > TARGET_PAGE_SIZE) return false;
    if (uc->use_exits) {
        for (unsigned i = 1; i < b->count; ++i)
            if (uc_addr_is_exit(uc, tb->pc + 4*i)) return false;
    } else if (!uc->nested_level || uc->exits[uc->nested_level - 1] - tb->pc < size) {
        return false;
    }
    uint32_t last = b->words[b->count - 1];
    unsigned bits = x1_exit_bits(last);
    if (!bits || !!b->jcc != (bits != 26)) return false;
    uint64_t next = tb->pc + size;
    int64_t delta = sextract32(last, b->jcc ? 5 : 0, bits);
    if (!use_goto_tb(dc, b->jcc != 0, next - 4 + delta * 4) ||
        (b->jcc && !use_goto_tb(dc, 0, next))) return false;
    extern const uint8_t *x1_fetch_page(CPUARMState *, target_ulong);
    const uint8_t *code = x1_fetch_page(cpu->env_ptr, tb->pc);
    if (!code || memcmp(code, b->words, size)) return false;
    tb->size = size;
    tb->icount = b->count;
    t->lookup.ready = b;
    return true;
}

void iuwp_x1_prewarm(uc_engine *uc)
{
    TCGContext *s = uc->tcg_ctx;
    if (s && !s->lookup.pack) {
        extern unsigned x1_isa(void);
        s->lookup.pack = x1_pack_open(x1_isa());
        s->lookup.warm = s->lookup.pack && !uc->x1_profile && !uc->x1_trace &&
                         !uc->x1_hot && !uc->x1_carry && !s->native_in && !s->native_out;
        s->lookup.early = s->lookup.warm && x1_pack_ready(s->lookup.pack) &&
                          x1_setting("IUWP_X1_EARLY", true);
        s->lookup.templates = s->lookup.warm && x1_setting("IUWP_X1_EXIT_TEMPLATE", false);
        s->lookup.early_report = x1_setting("IUWP_X1_EARLY_REPORT", false);
    }
}

void iuwp_region_report(uc_engine *uc)
{
    if (uc->tcg_ctx && uc->tcg_ctx->lookup.pack) {
        X1Context *ctx = &uc->tcg_ctx->lookup;
        x1_early_stats(ctx);
        x1_pack_close(ctx->pack, ctx->replayed);
        ctx->warm = false;
        ctx->pack = NULL;
    }
    if (!uc->tcg_ctx || !uc->tcg_ctx->lookup.profile || uc->x1_profile) return;
    uint64_t *c = uc->tcg_ctx->lookup.counts;
    fprintf(stderr, "iNTField cas=%" PRIu64 " changed=%" PRIu64 " read=%" PRIu64
            " memory_exit=%" PRIu64 " second_link=%" PRIu64 " writable=%" PRIu64 "\n",
            c[X1_CAS], c[X1_COLLISION], c[X1_FIELD_READ], c[X1_MEMORY_EXIT],
            c[X1_SECOND_LINK], c[X1_WRITABLE]);
    fprintf(stderr, "iNTRegion compiled=%" PRIu64 " taken=%" PRIu64 " fused=%" PRIu64
            " dispatch=%" PRIu64 " empty=%" PRIu64 " slow=%" PRIu64
            " generated=%" PRIu64 " reused=%" PRIu64 " loaded=%" PRIu64
            " saved=%" PRIu64 " rejected=%" PRIu64 " refund=%" PRIu64 "\n",
            c[X1_SITES], c[X1_TAKEN], c[X1_FUSED], c[X1_DISPATCH] - c[X1_REFUND],
            c[X1_EMPTY], c[X1_SLOW], c[X1_GENERATED], c[X1_REUSED], c[X1_LOADED],
            c[X1_SAVED], c[X1_REJECTED], c[X1_REFUND]);
}
