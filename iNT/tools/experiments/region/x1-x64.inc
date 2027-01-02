/* SPDX-License-Identifier: GPL-2.0-or-later
 * A bounded, relocatable x64 leaf. No external calls, absolute addresses,
 * stack accesses or returns. It is spliced into a Win64 call boundary.
 * RCX is env, RDX (diagnostics only) is the counter base. EAX carries
 * the exit number. No nonvolatile register is touched.
 */
enum X1Label {
    L_HIT, L_HIT_STOP, L_ZERO, L_SLOW, L_CMP, L_FLAGS, L_DONE, L_MEMORY,
    L_SCAN, L_VICTIM, L_RESOLVED, L_RETURN_POLL, L_COUNT
};
typedef struct {
    uint8_t *bytes;
    unsigned size, refs, label[L_COUNT];
    struct { unsigned pos, label; } fix[16];
    bool failed, profile;
} X1Emitter;

static void x1_byte(X1Emitter *b, uint8_t value)
{
    if (b->size >= X1_CAPACITY) b->failed = true;
    else b->bytes[b->size++] = value;
}

static void x1_u32(X1Emitter *b, uint32_t value)
{
    for (int i = 0; i < 4; ++i) x1_byte(b, value >> (i * 8));
}

#define X1_OP(...) do { const uint8_t encoded[] = {__VA_ARGS__}; \
    for (unsigned byte = 0; byte < sizeof(encoded); ++byte) x1_byte(b, encoded[byte]); } while (0)

static void x1_jump(X1Emitter *b, unsigned cond, enum X1Label target)
{
    if (b->refs == ARRAY_SIZE(b->fix)) {
        b->failed = true;
        return;
    }
    if (cond) { X1_OP(0x0f, cond); } else x1_byte(b, 0xe9);
    b->fix[b->refs].pos = b->size;
    b->fix[b->refs++].label = target;
    x1_u32(b, 0);
}

static void x1_count(X1Emitter *b, enum X1Count index)
{
    if (b->profile) {
        if (index < 16) {
            X1_OP(0x48, 0xff, 0x42, index * 8); /* inc qword [rdx+disp8] */
        } else {
            X1_OP(0x48, 0xff, 0x82); x1_u32(b, index * 8);
        }
    }
}

static void x1_exit_id(X1Emitter *b, enum X1Exit id)
{
    x1_byte(b, 0xb8); x1_u32(b, id);
}

/* The two comparison operands span the entry, empty and dispatch blocks.
 * Reuse the same volatile pair for cursor/bound once the first comparison
 * is dead. R10 is scratch for the poll and then the modifier or wrap exit.
 * R11 is live only during flag publication. No spills across inner edges. */
enum X1Physical { X1_LEFT = 8, X1_RIGHT = 9, X1_TMP = 10 };

static void x1_trace_metric(X1Emitter *b, unsigned slot, unsigned n)
{
    if (!b->profile || !n) return;
    X1_OP(0x48, 0x83, 0x81);
    x1_u32(b, offsetof(ArchCPU, neg.x1_flow) - offsetof(ArchCPU, env) + 8 * slot);
    x1_byte(b, n);
}

static void x1_gpr_raw(X1Emitter *b, uint8_t opcode, enum X1Physical host, unsigned guest)
{
    X1_OP(0x4c, opcode, 0x81 | ((host - 8) << 3));
    x1_u32(b, offsetof(CPUARMState, xregs) + guest * 8);
}

static void x1_gpr(X1Emitter *b, uint8_t opcode, enum X1Physical host, unsigned guest)
{
    x1_trace_metric(b, opcode == 0x89 ? X1_M_leaf_store : X1_M_leaf_load, 1);
    x1_gpr_raw(b, opcode, host, guest);
}

static void x1_charge(X1Emitter *b, const X1Key *k, unsigned blocks,
                      unsigned instructions, enum X1Label slow)
{
    X1_OP(0x8b, 0x81); x1_u32(b, k->budget);        /* eax = budget */
    x1_byte(b, 0x05); x1_u32(b, (blocks << 16) | instructions);
    X1_OP(0x44, 0x0f, 0xb7, 0x91); x1_u32(b, k->stop);
    X1_OP(0x41, 0x09, 0xc2);                         /* or r10d,eax */
    X1_OP(0x41, 0xf7, 0xc2); x1_u32(b, 0x80008000u);
    x1_jump(b, 0x85, slow);                          /* jne */
    X1_OP(0x89, 0x81); x1_u32(b, k->budget);
}

static void x1_sub_flags(X1Emitter *b, const X1Key *k);
static unsigned x1_finish(X1Emitter *b);

static unsigned x1_generate(uint8_t *out, const X1Key *k, const LookupRegion *r)
{
    X1Emitter code = { .bytes = out, .profile = k->profile };
    X1Emitter *b = &code;
    x1_trace_metric(b, X1_M_lookup, 1);
    x1_gpr(b, 0x8b, X1_LEFT, r->key);
    x1_gpr(b, 0x8b, X1_RIGHT, r->selector);
    X1_OP(0x4d, 0x39, 0xc8);                         /* cmp r8,r9 */
    x1_jump(b, 0x84, L_HIT);
    x1_count(b, X1_TAKEN);
    X1_OP(0x4d, 0x85, 0xc0);                         /* test r8,r8 */
    x1_jump(b, 0x84, L_ZERO);
    x1_charge(b, k, 2, 3, L_SLOW);
    x1_count(b, X1_FUSED);

    /* The first CMP is overwritten before observation on this edge. */
    x1_gpr(b, 0x8b, X1_LEFT, r->cursor);
    x1_gpr(b, 0x8b, X1_RIGHT, r->bound);
    x1_exit_id(b, X1_NEXT);
    X1_OP(0x41, 0xba); x1_u32(b, X1_WRAP);
    X1_OP(0x4d, 0x29, 0xc8,                          /* sub r8,r9 */
          0x41, 0x0f, 0x42, 0xc2);                   /* cmovb eax,r10d */
    x1_jump(b, 0, L_FLAGS);

    b->label[L_HIT] = b->size;
    if (r->dispatch) {
        x1_charge(b, k, 1, 3, L_HIT_STOP);
        x1_count(b, X1_DISPATCH);
        x1_gpr(b, 0x8b, X1_TMP, r->bound);
        X1_OP(0x4d, 0x31, 0xca);                     /* xor r10,r9 */
        x1_gpr(b, 0x33, X1_TMP, r->klass);
        x1_gpr(b, 0x89, X1_TMP, r->bound);
        x1_exit_id(b, X1_BRANCH);
        x1_jump(b, 0, L_CMP);
        b->label[L_HIT_STOP] = b->size;
        x1_count(b, X1_SLOW);
    }
    x1_exit_id(b, X1_HIT);
    x1_jump(b, 0, L_CMP);

    b->label[L_ZERO] = b->size;
    x1_charge(b, k, 1, 1, L_SLOW);
    x1_count(b, X1_EMPTY);
    x1_exit_id(b, X1_MISS);
    x1_jump(b, 0, L_CMP);

    b->label[L_SLOW] = b->size;
    x1_count(b, X1_SLOW);
    x1_exit_id(b, X1_RETRY);
    b->label[L_CMP] = b->size;
    X1_OP(0x4d, 0x29, 0xc8);                         /* sub r8,r9 */
    b->label[L_FLAGS] = b->size;
    x1_sub_flags(b, k);
    return x1_finish(b);
}

static void x1_sub_flags(X1Emitter *b, const X1Key *k)
{
    /* ARM uses no-borrow for C. QEMU tests bit 31 of NF and VF, and
     * tests the whole ZF word for zero. Capture both x86 flags first. */
    X1_OP(0x41, 0x0f, 0x93, 0xc2,                    /* setae r10b */
          0x41, 0x0f, 0x90, 0xc1,                    /* seto r9b */
          0x45, 0x0f, 0xb6, 0xd2,                    /* movzx r10d,r10b */
          0x41, 0xc1, 0xe1, 31,                      /* shl r9d,31 */
          0x4d, 0x89, 0xc3,                          /* mov r11,r8 */
          0x49, 0xc1, 0xeb, 32);                     /* shr r11,32 */
    X1_OP(0x44, 0x89, 0x91); x1_u32(b, k->cf);
    X1_OP(0x44, 0x89, 0x89); x1_u32(b, k->vf);
    X1_OP(0x44, 0x89, 0x99); x1_u32(b, k->nf);
    X1_OP(0x45, 0x09, 0xc3);                         /* or r11d,r8d */
    X1_OP(0x44, 0x89, 0x99); x1_u32(b, k->zf);
}

static unsigned x1_finish(X1Emitter *b)
{
    if (b->failed) return 0;
    for (unsigned i = 0; i < b->refs; ++i) {
        unsigned pos = b->fix[i].pos, dst = b->label[b->fix[i].label];
        if (!dst || pos + 4 > b->size) return 0;
        stl_le_p(b->bytes + pos, dst - (pos + 4));
    }
    return b->size;
}

/* R8 starts as the guest address, R9 selects the live per-CPU TLB
 * entry. A tag mismatch includes MMIO, dirty tracking, watched pages and
 * permission failures. Aligned eight-byte accesses cannot span pages. */
static void x1_translate_field(X1Emitter *b, const X1Key *k, bool write)
{
    X1_OP(0x4d, 0x89, 0xc1, 0x49, 0xc1, 0xe9, 14 - CPU_TLB_ENTRY_BITS);
    X1_OP(0x4c, 0x23, 0x89); x1_u32(b, k->tlb + offsetof(CPUTLBDescFast, mask));
    X1_OP(0x4c, 0x03, 0x89); x1_u32(b, k->tlb + offsetof(CPUTLBDescFast, table));
    X1_OP(0x4d, 0x89, 0xc2, 0x49, 0x81, 0xe2);     /* r10 = page | low bits */
    x1_u32(b, ~((1u << 14) - 1) | 7u);
    X1_OP(0x4d, 0x3b, 0x51, offsetof(CPUTLBEntry, addr_read));
    x1_jump(b, 0x85, L_MEMORY);
    if (write) {
        X1_OP(0x4d, 0x3b, 0x51, offsetof(CPUTLBEntry, addr_write));
        x1_jump(b, 0x85, L_MEMORY);
    }
    X1_OP(0x4d, 0x03, 0x41, offsetof(CPUTLBEntry, addend));
}

static unsigned x1_generate_field(uint8_t *out, const X1Key *k)
{
    X1Emitter code = { .bytes = out, .profile = k->profile };
    X1Emitter *b = &code;
    uint32_t first = k->words[0], second = k->words[1];
    bool joined = k->kind == X1_ARC_LINK;
    bool arc = k->kind == X1_ARC || joined;
    if (k->kind == X1_COMPARE_EXCHANGE || arc) {
        unsigned old = (first >> 16) & 31, tmp = first & 31;
        x1_gpr(b, 0x8b, X1_LEFT, (second >> 5) & 31);
        x1_translate_field(b, k, true);
        x1_charge(b, k, 1, 4, L_SLOW);
        if (joined) {
            /* Keep the prospective RET charge in R11D across the CAS.
             * The collision arm commits only the first four instructions. */
            X1_OP(0x44, 0x8d, 0x98); x1_u32(b, (1u << 16) | 1);
        }
        x1_gpr(b, 0x8b, X1_RIGHT, old);
        x1_gpr(b, 0x8b, X1_TMP, second & 31);
        if (arc) {
            x1_count(b, X1_CAS);
            x1_trace_metric(b, X1_M_leaf_store, 1);
        }
        X1_OP(0x4c, 0x89, 0xc8,                      /* rax = saved value */
              0xf0, 0x4d, 0x0f, 0xb1, 0x10);         /* lock cmpxchg [r8],r10 */
        if (arc) {
            /* MOV preserves the hardware equality result. On a mismatch
             * ARM CMP needs observed - saved, the reverse of CMPXCHG. */
            X1_OP(0x48, 0x89, 0x81);
            x1_u32(b, offsetof(CPUARMState, xregs) + tmp * 8);
            x1_jump(b, 0x84, L_HIT);
        }
        X1_OP(0x49, 0x89, 0xc0);                     /* r8 = observed */
        if (!arc) {
            x1_gpr(b, 0x89, X1_LEFT, tmp);
            x1_count(b, X1_CAS);
        }
        X1_OP(0x4d, 0x29, 0xc8);                     /* compare observed,saved */
        x1_sub_flags(b, k);
        /* x1_sub_flags ends in OR of the two halves of the difference. */
        if (!arc) x1_jump(b, 0x84, L_HIT);
        x1_count(b, X1_COLLISION);
    } else {
        x1_gpr(b, 0x8b, X1_LEFT, (first >> 5) & 31);
        X1_OP(0x49, 0x81, 0xc0); x1_u32(b, ((first >> 10) & 4095) * 8);
        x1_translate_field(b, k, false);
        x1_charge(b, k, 1, 2, L_SLOW);
        X1_OP(0x4d, 0x8b, 0x00);                     /* mov r8,[r8] */
        x1_gpr(b, 0x89, X1_LEFT, first & 31);
        x1_count(b, X1_FIELD_READ);
        X1_OP(0x4d, 0x85, 0xc0);                     /* test r8,r8 */
        x1_jump(b, 0x85, L_HIT);
    }
    x1_exit_id(b, X1_MISS);
    x1_jump(b, 0, L_DONE);
    b->label[L_HIT] = b->size;
    if (arc) {
        /* CAS success fixes the following CMP to equal, including C.
         * The slow and mismatched cases still report the observed word. */
        x1_trace_metric(b, X1_M_arc_equal, 1);
        X1_OP(0x31, 0xc0);
        X1_OP(0x89, 0x81); x1_u32(b, k->nf);
        X1_OP(0x89, 0x81); x1_u32(b, k->vf);
        X1_OP(0x89, 0x81); x1_u32(b, k->zf);
        X1_OP(0xff, 0xc0, 0x89, 0x81); x1_u32(b, k->cf);
        if (joined) {
            /* A stop may arrive during the atomic update. A poll at the
             * RET must see the completed CAS and the exact equal flags. */
            X1_OP(0x44, 0x0f, 0xb7, 0x91); x1_u32(b, k->stop);
            X1_OP(0x45, 0x09, 0xda, 0x41, 0xf7, 0xc2); x1_u32(b, 0x80008000u);
            x1_jump(b, 0x85, L_RETURN_POLL);
            X1_OP(0x44, 0x89, 0x99); x1_u32(b, k->budget);
            x1_trace_metric(b, X1_M_arc_return, 1);
            x1_trace_metric(b, X1_M_arc_link, 1);
        }
    }
    x1_exit_id(b, X1_HIT);
    x1_jump(b, 0, L_DONE);
    if (joined) {
        b->label[L_RETURN_POLL] = b->size;
        x1_trace_metric(b, X1_M_arc_link_poll, 1);
        x1_exit_id(b, X1_RETURN_POLL);
        x1_jump(b, 0, L_DONE);
    }
    b->label[L_MEMORY] = b->size;
    x1_count(b, X1_MEMORY_EXIT);
    if (b->profile) x1_jump(b, 0, L_HIT_STOP);
    b->label[L_SLOW] = b->size;
    x1_trace_metric(b, X1_M_field_poll, 1);
    b->label[L_HIT_STOP] = b->size;
    x1_exit_id(b, X1_RETRY);
    b->label[L_DONE] = b->size;
    return x1_finish(b);
}
