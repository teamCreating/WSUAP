/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private Application Mode startup cache. Reuse the existing relocatable
 * integer-body emitter and matcher. Never serialize the section itself.
 * Leave room in the pack for X1 region leaves even on large launches. */
enum { X1_WARM_BODIES = 512 };

static unsigned x1_isa(void)
{
    return !!have_bmi1 | (!!have_bmi2 << 1) | (!!have_avx1 << 2) |
           (!!have_avx2 << 3) | (!!have_lzcnt << 4) | (!!have_movbe << 5) |
           (!!have_popcnt << 6) | (!!iuwp_have_ssse3 << 7) | (!!iuwp_have_fma << 8);
}

void x1_prepare_bodies(TCGContext *s)
{
    X1Context *ctx = &s->lookup;
    QEMU_BUILD_BUG_ON(sizeof(IuwpNativeSlot) > X1_CAPACITY);
    IuwpNativeSection *section = calloc(1, sizeof(*section));
    if (!section) return;
    ctx->warm = section;
    for (unsigned k = 0; ctx->prepared < X1_WARM_BODIES; ++k) {
        const X1Block *block = x1_pack_at(ctx->pack, k);
        if (!block) break;
        if (block->key.kind != X1_BODY || block->length != sizeof(IuwpNativeSlot) ||
            block->key.words[2] != x1_isa()) continue;
        unsigned index = block->key.words[0], tag = block->key.words[1];
        if (!tag || index >= ARRAY_SIZE(section->slots) || section->tags[index]) continue;
        IuwpNativeSlot slot;
        memcpy(&slot, block->bytes, sizeof slot);
        if (iuwp_native_index(slot.pc) != index || !slot.count ||
            slot.count > ARRAY_SIZE(slot.words) || !slot.length ||
            slot.length > sizeof(slot.body) || slot.input > 31 || slot.output > 31) continue;
        bool valid = true;
        for (unsigned i = 0; i + 1 < slot.count; ++i)
            if (slot.ends[i] > slot.length || (i && slot.ends[i] < slot.ends[i-1]))
                valid = false;
        if (!valid) continue;
        section->slots[index] = slot;
        section->tags[index] = tag;
        ++ctx->prepared;
    }
}

static bool x1_private_body(TCGContext *s)
{
    return s->lookup.warm && !s->native_in && !s->native_out &&
           !s->native_peer_stats && !s->uc->iuwp_dispatch_stats;
}

/* Only the ordinary translator can populate the first snapshot. An
 * imported section is read-only for the lifetime of this engine. */
static void x1_record_body(TCGContext *s, TranslationBlock *tb, size_t start)
{
    X1Context *ctx = &s->lookup;
    if (ctx->prepared || ctx->warm_stats[0] >= X1_WARM_BODIES) return;
    uint64_t before = ctx->warm_stats[0];
    uint64_t *stats = s->native_stats;
    s->native_out = ctx->warm;
    s->native_stats = ctx->warm_stats;
    iuwp_native_publish(s, tb, start);
    s->native_stats = stats;
    s->native_out = NULL;
    if (before == ctx->warm_stats[0]) return;

    unsigned index = iuwp_native_index(tb->pc);
    X1Block b = { .key = { .kind = X1_BODY,
                            .words = { index, ctx->warm->tags[index], x1_isa() } },
                  .length = sizeof(IuwpNativeSlot) };
    memcpy(b.bytes, &ctx->warm->slots[index], b.length);
    x1_pack_add(ctx->pack, &b);
}

static int x1_replay_body(TCGContext *s, TranslationBlock *tb)
{
    X1Context *ctx = &s->lookup;
    if (!ctx->prepared || !ctx->warm->tags[iuwp_native_index(tb->pc)]) return 0;
    /* Match every decoded guest word, PC, translation flags and IR
     * eligibility. Rebuild local jumps, poll, PC and fault records. */
    uint64_t *stats = s->native_stats;
    s->native_in = ctx->warm;
    s->native_stats = ctx->warm_stats;
    int result = iuwp_native_replay(s, tb);
    s->native_stats = stats;
    s->native_in = NULL;
    return result;
}
