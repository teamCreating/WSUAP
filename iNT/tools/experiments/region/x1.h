/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef IUWP_X1_H
#define IUWP_X1_H
#include <stdint.h>
#include <stdbool.h>

/* The inline code contains only relative branches and CPU field offsets.
 * Page addresses, PAC keys, process pointers and TCG link sites stay local. */
enum { X1_CAPACITY = 512, X1_WORDS = 9 };
enum X1Kind { X1_LOOKUP, X1_COMPARE_EXCHANGE, X1_FIELD, X1_ARC, X1_ARC_LINK, X1_BODY };
typedef struct {
    uint32_t words[X1_WORDS]; /* head, tail, optional dispatch */
    uint32_t profile, flags, regs, nf, zf, cf, vf, stop, budget;
    uint32_t kind, tlb;
} X1Key;

enum X1Count {
    X1_SITES, X1_TAKEN, X1_FUSED, X1_DISPATCH, X1_EMPTY, X1_SLOW,
    X1_GENERATED, X1_REUSED, X1_LOADED, X1_SAVED, X1_REJECTED, X1_REFUND,
    X1_CAS, X1_COLLISION, X1_FIELD_READ, X1_MEMORY_EXIT, X1_SECOND_LINK,
    X1_WRITABLE, X1_COUNT
};

enum X1Exit {
    X1_NEXT, X1_HIT, X1_RETRY, X1_WRAP, X1_MISS, X1_BRANCH, X1_RETURN_POLL
};

typedef struct {
    X1Key key;
    uint32_t length;
    uint8_t bytes[X1_CAPACITY];
} X1Block;

enum { X1_THRESHOLD = 64, X1_HOT_SLOTS = 4096, X1_TARGET_SETS = 1024,
       X1_MESSAGE = 4, X1_RETURN = 5 };
typedef struct {
    uint64_t pc;
    unsigned edge;
} X1Hot;

typedef struct {
    uint64_t site, epoch;
    struct TranslationBlock *way[4];
    unsigned next, last;
} X1Targets;

typedef struct X1Pack X1Pack;
typedef struct {
    uint64_t counts[X1_COUNT];
    X1Pack *pack;
    struct IuwpNativeSection *warm;
    uint64_t warm_stats[2];
    unsigned prepared;
    struct TranslationBlock *emitting;
    void *dispatch;
    unsigned conditional_input;
    uint64_t site;
    X1Hot hot[X1_HOT_SLOTS];
    X1Targets targets[X1_TARGET_SETS];
    X1Block registers; /* Scratch body, consumed before the next TB. */
    X1Block entries[16];
    const X1Block *current;
    unsigned next;
    bool profile, configured;
} X1Context;

static inline X1Hot *x1_hot_slot(X1Context *ctx, uint64_t pc)
{
    return &ctx->hot[((pc >> 2) ^ (pc >> 16)) & (X1_HOT_SLOTS - 1)];
}

/* The reader accepts only a complete local record with an identical key. */
X1Pack *x1_pack_open(void);
const X1Block *x1_pack_find(X1Pack *, const X1Key *);
void x1_pack_add(X1Pack *, const X1Block *);
const X1Block *x1_pack_at(X1Pack *, unsigned);
void x1_pack_close(X1Pack *, unsigned, uint64_t);
unsigned x1_read(const X1Key *, uint8_t *, uint64_t *);
void x1_write(const X1Key *, const uint8_t *, unsigned, uint64_t *);
#endif
