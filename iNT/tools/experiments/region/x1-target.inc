/* SPDX-License-Identifier: GPL-2.0-or-later
 * Keep the standard two patchable jumps on standalone indirect sites.
 * This bounded cache serves fused sends and returns with no free slots.
 * It remembers only translations. Each send still reads the method
 * cache and resolves the architectural destination before we run. */
static inline QEMU_ALWAYS_INLINE void *x1_probe(CPUArchState *env, uint64_t site,
                                               uint32_t kind)
{
    CPUState *cpu = env_cpu(env);
    uc_engine *uc = cpu->uc;
    uint64_t *flow = uc->x1_profile ? cpu_neg(cpu)->x1_flow : NULL;
    uint64_t *stats = uc->iuwp_dispatch_stats;
    if (stats) stats += 3 * (kind == X1_MESSAGE ? 1 : 3);
    uint32_t flags;
    if (!iuwp_a64_tb_flags(env, &flags)) return iuwp_lookup(env, stats);

    const uint64_t pc = env->pc;
    /* Different destinations at a shared dispatcher can occupy different
     * sets. Retain a last-target prediction within a return site's set. */
    uint64_t hash = site; /* Folded once at translation time. */
    if (kind == X1_MESSAGE) hash ^= (pc >> 4) ^ (pc >> 16);
    X1Targets *set = &uc->tcg_ctx->lookup.targets[hash & (X1_TARGET_SETS - 1)];
    uint32_t cf = (curr_cflags() & ~CF_CLUSTER_MASK) |
                  ((uint32_t)cpu->cluster_index << CF_CLUSTER_SHIFT);
    if (flow) {
        ++flow[X1_M_pic];
        if (kind == X1_RETURN) ++flow[X1_M_returns];
        if (kind == X1_MESSAGE) ++flow[X1_M_messages];
    }
    /* Check the epoch before dereferencing anything. CPU cache flushes
     * and page eviction advance it before TB storage can be reused.
     * Targeted invalidation sets CF_INVALID in the existing allocation. */
    if (set->epoch != cpu->x1_epoch || set->site != site) {
        *set = (X1Targets){ .site = site, .epoch = cpu->x1_epoch };
    } else {
        /* On a wrong return prediction use the regular CPU cache instead
         * of scanning three more ways ahead of that same lookup. */
        unsigned ways = kind == X1_RETURN ? 1 : ARRAY_SIZE(set->way);
        for (unsigned j = 0; j < ways; ++j) {
            unsigned i = (set->last + j) & (ARRAY_SIZE(set->way) - 1);
            TranslationBlock *tb = set->way[i];
            if (!iuwp_tb_match(cpu, tb, pc, 0, flags, cf)) continue;
            if (flow) {
                ++flow[X1_M_pic_hit];
                if (kind == X1_RETURN && !j) ++flow[X1_M_predicted];
                if (kind == X1_MESSAGE) ++flow[X1_M_message_hit];
            }
            if (stats) ++stats[0];
            set->last = i;
            return tb->tc.ptr;
        }
    }

    unsigned slot = tb_jmp_cache_hash_func(uc, pc);
    TranslationBlock *tb = iuwp_tb_probe(cpu, slot, pc, 0, flags, cf);
    if (tb) {
        if (stats) ++stats[0];
    } else {
        tb = tb_htable_lookup(cpu, pc, 0, flags, cf);
        if (stats) ++stats[tb ? 1 : 2];
        if (!tb) return uc->tcg_ctx->code_gen_epilogue;
        iuwp_tb_install(cpu, slot, tb);
    }
    if (tb->page_addr[1] == -1 && !(tb_cflags(tb) & (CF_NOCACHE | CF_INVALID))) {
        if (kind == X1_MESSAGE) set->last = set->next++ & (ARRAY_SIZE(set->way) - 1);
        set->way[set->last] = tb;
    }
    return tb->tc.ptr;
}

void *HELPER(x1_message_target)(CPUArchState *env, uint64_t site)
{
    return x1_probe(env, site, X1_MESSAGE);
}

void *HELPER(x1_return_target)(CPUArchState *env, uint64_t site)
{
    return x1_probe(env, site, X1_RETURN);
}

void *x1_dispatch_miss(CPUArchState *env)
{
    CPUState *cpu = env_cpu(env);
    if (cpu->uc->x1_profile) ++cpu_neg(cpu)->x1_flow[X1_M_dispatch_miss];
    return iuwp_lookup(env, NULL);
}
