/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef IUWP_X1_H
#define IUWP_X1_H
#include <stdint.h>
#include <stdbool.h>

/* The inline code contains only relative branches and CPU field offsets.
 * Page addresses, PAC keys, process pointers and TCG link sites stay local. */
enum { X1_CAPACITY = 512, X1_WORDS = 9 };
enum X1Kind { X1_LOOKUP, X1_COMPARE_EXCHANGE, X1_FIELD, X1_ARC, X1_ARC_LINK };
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
/* Compact, 8-byte-aligned record. The guest words are followed by one
 * end offset per instruction and then the position-independent prefix. */
typedef struct {
    uint64_t pc, cs_base;
    uint32_t flags, cflags;
    uint8_t count, length, input, output, jcc, reserved[3];
    uint32_t words[];
} X1Body;

/* Return the displacement width. Only direct, unconditional B/BL and
 * two-way B.cond, CBZ/CBNZ and TBZ/TBNZ have known exit conventions. */
static inline unsigned x1_exit_bits(uint32_t w)
{
    if ((w & 0x7c000000u) == 0x14000000u) return 26;
    if ((w & 0x7e000000u) == 0x36000000u) return 14;
    if ((w & 0x7e000000u) == 0x34000000u ||
        ((w & 0xff000010u) == 0x54000000u && (w & 15) < 14)) return 19;
    return 0;
}

typedef struct {
    uint8_t code[40], size, pc, block, jump;
} X1ResetStub;

typedef struct {
    uint64_t counts[X1_COUNT];
    X1Pack *pack;
    uint64_t translations, replayed, conditional;
    bool warm, early, templates, early_report;
    const X1Body *ready, *deferred;
    uint64_t early_hits, early_words, stub_hits;
    X1ResetStub reset;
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
X1Pack *x1_pack_open(unsigned);
const X1Block *x1_pack_find(X1Pack *, const X1Key *);
void x1_pack_add(X1Pack *, const X1Block *);
const X1Body *x1_body_find(X1Pack *, uint64_t);
bool x1_pack_ready(const X1Pack *);
void x1_body_add(X1Pack *, const X1Body *, const uint32_t *, const uint8_t *, const uint8_t *);
void x1_pack_close(X1Pack *, uint64_t);
unsigned x1_read(const X1Key *, uint8_t *, uint64_t *);
void x1_write(const X1Key *, const uint8_t *, unsigned, uint64_t *);
#endif
