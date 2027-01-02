/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef IUWP_X1_FLOW_H
#define IUWP_X1_FLOW_H
#include <stdint.h>
#include <stdbool.h>

/* The data window ends above the iOS guest address limit. The byte map
 * immediately below it is private, non-executable and never guest RAM. */
enum { X1_PAGE_SHIFT = 14, X1_INDEX_BITS = 23, X1_PAGES = 1 << X1_INDEX_BITS };
#define X1_WINDOW_SIZE ((uint64_t)X1_PAGES << X1_PAGE_SHIFT)
typedef struct {
    uint8_t *base;
    uint64_t active[X1_PAGES / 4096 / 64];
    unsigned splitting;
    bool disabled;
} X1Window;
void x1_window_open(X1Window *);
void x1_window_close(X1Window *);
void *x1_back(X1Window *, uint64_t, uint64_t);
void x1_release(X1Window *, uint64_t, uint64_t);
void x1_forget(X1Window *, uint64_t, uint64_t);
void x1_clear(X1Window *);
void x1_publish(X1Window *, uint64_t);
bool x1_setting(const char *, bool);

#define X1_METRICS(X) \
    X(blocks) X(insns) X(loop_insns) X(loads) X(stores) X(atomics) \
    X(load_tlb) X(store_tlb) X(atomic_tlb) X(load_fast) X(store_fast) X(atomic_fast) \
    X(gpr_load) X(gpr_store) X(direct) X(direct_reset) X(indirect) \
    X(way0) X(way1) X(unlinked) X(trace) X(trace_insns) X(trace_edges) X(trace_tail) \
    X(trace_forward) X(trace_dead) X(trace_vector) X(trace_flags) X(trace_poll) \
    X(lookup) X(field_poll) X(leaf_load) X(leaf_store) \
    X(promote) X(hot_compile) X(hot_taken) X(hot_fall) X(hot_constant) X(hot_elide) \
    X(hot_tail) X(tier_poll) X(arc_equal) X(arc_return) X(pic) X(pic_hit) \
    X(predicted) X(returns) X(messages) X(message_hit) X(metadata) X(metadata_retry) \
    X(witness) X(witness_tail) X(metadata_victim) \
    X(carry_skip) X(arc_link) X(arc_link_poll) X(dispatch_probe) X(dispatch_miss) \
    X(copy_bytes) X(compact_poll)
#define X1_ENUM(x) X1_M_##x,
enum X1Metric { X1_METRICS(X1_ENUM) X1_METRICS_COUNT };
#undef X1_ENUM
#endif
