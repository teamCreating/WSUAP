// SPDX-License-Identifier: GPL-3.0-only
#include "x1-flow.h"

extern void iuwp_x1_flow(uc_engine *, uint64_t *);
extern void iuwp_dispatch_stats(uc_engine *, uint64_t *);

static void flow(uc_engine *uc, uint64_t *c) {
    iuwp_x1_flow(uc, c);
    REQUIRE(c[X1_M_direct] >= c[X1_M_direct_reset]);
    REQUIRE(c[X1_M_indirect] >= c[X1_M_way0] + c[X1_M_way1]);
    REQUIRE(c[X1_M_way0] + c[X1_M_way1] >= c[X1_M_unlinked]);
    for (int i = 0; i < 3; ++i)
        REQUIRE(c[X1_M_loads+i] >= c[X1_M_load_tlb+i] + c[X1_M_load_fast+i]);
}

static void check_window(void) {
    // Two stores and a load. Only the first store may publish the slot.
    const uint32_t code[] = {0xf9000040, 0xf9000041, 0xf9400043};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    const uint64_t base = DATA + 2 * PAGE;
    OK(uc_mem_map(uc, base, 3 * PAGE, UC_PROT_READ | UC_PROT_WRITE));
    uint64_t c[X1_METRICS_COUNT], v;
    put(uc, R0, 42);
    for (unsigned i = 0; i < 3; ++i) {
        put(uc, R1, 100 + i);
        put(uc, R2, base + PAGE * i);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        REQUIRE(get(uc, R0 + 3) == 100 + i);
        flow(uc, c);
        REQUIRE(c[X1_M_store_fast] == i + 1 && c[X1_M_load_fast] == i + 1);
    }
    // Reload the same linked TB after a permission split and after an
    // anonymous page is rearmed. Neighbors must keep their original bytes.
    put(uc, R2, base + PAGE);
    iuwp_rearm_write(uc, base + PAGE, PAGE);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    flow(uc, c);
    REQUIRE(c[X1_M_store_fast] == 4);
    OK(iuwp_paged_protect(uc, base + PAGE, PAGE, UC_PROT_READ));
    REQUIRE(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0) == UC_ERR_WRITE_PROT);
    OK(uc_mem_read(uc, base, &v, sizeof v));
    REQUIRE(v == 100);
    OK(uc_mem_read(uc, base + 2 * PAGE, &v, sizeof v));
    REQUIRE(v == 102);
    OK(iuwp_paged_unmap(uc, base + PAGE, PAGE));
    REQUIRE(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0) == UC_ERR_WRITE_UNMAPPED);
    OK(uc_mem_map(uc, base + PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    OK(uc_mem_read(uc, base + PAGE, &v, sizeof v));
    REQUIRE(!v);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    flow(uc, c);
    REQUIRE(c[X1_M_store_fast] == 5);
    put(uc, R2, base + 2 * PAGE - 3); // unaligned, crosses the guest page
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    REQUIRE(get(uc, R0 + 3) == 102);
    flow(uc, c);
    REQUIRE(c[X1_M_store_fast] == 5);
    put(uc, R2, base);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    OK(uc_ctl_flush_tlb(uc));
    flow(uc, c);
    uint64_t before = c[X1_M_store_fast];
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    flow(uc, c);
    REQUIRE(c[X1_M_store_fast] == before + 1);
    // External shared backing must never alias the fixed window.
    uint8_t *shared = calloc(1, PAGE);
    REQUIRE(shared);
    OK(iuwp_paged_unmap(uc, base, PAGE));
    OK(uc_mem_map_ptr(uc, base, PAGE, UC_PROT_READ | UC_PROT_WRITE, shared));
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    flow(uc, c);
    memcpy(&v, shared, sizeof v);
    REQUIRE(v == 102 && c[X1_M_store_fast] == before + 1);
    OK(uc_close(uc));
    free(shared);
}

static void profile_link(void) {
    const uint32_t code[] = {0xd61f0020, 0xd2800020, 0x14000003, 0xd2800040, 0x14000001,
                             // Keep the shared destination away from the
                             // exit block invalidated on each uc_emu_start.
                             0xd503201f, 0xd503201f, 0xd503201f, 0xd503201f,
                             0x14000001, 0xd503201f, 0x14000001};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    uint64_t stats[15] = {0}, c[X1_METRICS_COUNT];
    iuwp_dispatch_stats(uc, stats);
    for (unsigned pass = 0; pass < 10; ++pass) {
        put(uc, R1, CODE + 4 + (pass % 2) * 8);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        REQUIRE(get(uc, R0) == 1 + pass % 2);
    }
    flow(uc, c);
    REQUIRE(c[X1_M_indirect] == 10 && c[X1_M_way0] == 4 && c[X1_M_way1] == 4);
    REQUIRE(c[X1_M_direct] >= 10 && c[X1_M_direct] > c[X1_M_direct_reset]);
    OK(uc_close(uc));
}

typedef struct {
    Result r;
    uint64_t vectors[6][2];
} AllocResult;

static void chain(unsigned kind, unsigned condition, uint32_t seed, uint64_t input, bool profile) {
    uint32_t ops[] = {
        0x8b010005, // ADD X5,X0,X1
        0xb40000a5, // CBZ X5,end
        0xca0200a5, // EOR X5,X5,X2
        0x91000ca6, // ADD X6,X5,#3
        0xb5000046, // CBNZ X6,end
        0xd2800027, // MOV X7,#1
    };
    if (kind == 1) {
        ops[0] = 0x6e211c05; // EOR V5.16B,V0.16B,V1.16B
        ops[1] = 0x14000001; // B +4
        ops[2] = 0x4ea284a5; // ADD V5.4S,V5.4S,V2.4S
        ops[3] = 0x4ea51ca3; // ORR V3.16B,V5.16B,V5.16B
    } else if (kind == 2 || kind == 3) {
        uint32_t sf = kind == 3 ? 0 : 0x80000000;
        ops[0] = sf | 0x6b01001f; // CMP X0,X1 (or W0,W1)
        ops[1] = 0x540000a0 | condition;
        ops[2] = sf | 0x11000c05; // ADD X5,X0,#3
        ops[3] = sf | 0x710008bf; // CMP X5,#2
        ops[4] = 0x54000040 | (condition ^ 1);
    } else if (kind == 4) {
        ops[0] = 0x4b010005; // SUB W5,W0,W1
        ops[1] = 0x370000a5; // TBNZ W5,#0,end
        ops[2] = 0x2a0503e6; // MOV W6,W5
        ops[3] = 0x4a0200c5; // EOR W5,W6,W2
        ops[4] = 0xb6f80045; // TBZ X5,#63,end
    }
    AllocResult pairResult[2] = {0};
    for (unsigned active = 0; active < 2; ++active) {
        uc_engine *uc = open_cpu_fixture(PAGE, ops, sizeof ops, true, true);
        if (active) iuwp_enable_identity_ram(uc);
        AllocResult *res = &pairResult[active];
        put(uc, R0, input);
        put(uc, R1, 1);
        put(uc, R2, 0xabcdefabcdefULL);
        put(uc, UC_ARM64_REG_NZCV, 0x90000000);
        for (unsigned j = 0; j < 6; ++j) {
            uint64_t v[2] = {input + j * 31, ~input - j * 73};
            OK(uc_reg_write(uc, UC_ARM64_REG_Q0 + j, v));
        }
        Result *r = &res->r;
        Poll p = {iuwp_attach_budget(uc, seed, CODE, CODE + PAGE, true), r};
        iuwp_bind_poll(uc, stop, &p);
        uint64_t end = CODE + sizeof ops;
        OK(uc_emu_start(uc, CODE, end, 0, 0));
        if (r->polls) {
            *p.budget = 0;
            OK(uc_emu_start(uc, r->poll.pc, end, 0, 0));
        }
        snapshot(uc, *p.budget, &r->exit);
        for (unsigned j = 0; j < 6; ++j)
            OK(uc_reg_read(uc, UC_ARM64_REG_Q0 + j, res->vectors[j]));
        if (active && profile) {
            uint64_t c[X1_METRICS_COUNT];
            flow(uc, c);
            REQUIRE(c[X1_M_trace] == 1);
            if (!seed && kind == 1) REQUIRE(c[X1_M_trace_vector] && c[X1_M_trace_dead]);
            if (!seed && kind == 0 && input != UINT64_MAX)
                REQUIRE(c[X1_M_trace_forward] && c[X1_M_trace_dead]);
            if (kind == 1 && seed == 0x7ffc) REQUIRE(c[X1_M_trace_poll] == 1);
        }
        OK(uc_close(uc));
    }
    if (memcmp(pairResult, pairResult + 1, sizeof(AllocResult))) {
        fprintf(stderr, "chain kind=%u cond=%u seed=%x input=%llx\n", kind, condition, seed, input);
        for (unsigned i = 0; i < sizeof(AllocResult) / 8; ++i) {
            uint64_t x, y;
            memcpy(&x, (char *)pairResult + i * 8, 8);
            memcpy(&y, (char *)(pairResult + 1) + i * 8, 8);
            if (x != y) fprintf(stderr, "word %u %llx vs %llx\n", i, x, y);
        }
        exit(1);
    }
}

static void conflict_window(bool snapshot) {
    // Same TLB index for these addresses, distinct virtual/physical RAM.
    // A window hit must continue at the actual access with intact operands.
    const uint32_t code[] = {0xf9000040, 0xf9000081, 0xf9400043,
                             0xf9000041, 0xf9400085, 0xf9400046};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    uint64_t a = DATA + PAGE, b = a + (UINT64_C(1) << 30);
    OK(uc_mem_map(uc, a, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    OK(uc_mem_map(uc, b, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    put(uc, R2, a);
    put(uc, R0 + 4, b);
    put(uc, R0, 31);
    put(uc, R1, 51);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    REQUIRE(get(uc, R0 + 3) == 31 && get(uc, R0 + 5) == 51 && get(uc, R0 + 6) == 51);
    uint64_t c[X1_METRICS_COUNT], old, v;
    flow(uc, c);
    REQUIRE(c[X1_M_load_fast] && c[X1_M_store_fast]);
    old = c[X1_M_store_fast];
    if (snapshot) {
        uc_context *saved = NULL;
        OK(uc_ctl_context_mode(uc, UC_CTL_CONTEXT_MEMORY | UC_CTL_CONTEXT_CPU));
        OK(uc_context_alloc(uc, &saved));
        OK(uc_context_save(uc, saved));
        put(uc, R1, 93);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        OK(uc_mem_read(uc, a, &v, 8));
        REQUIRE(v == 93);
        flow(uc, c);
        REQUIRE(c[X1_M_store_fast] == old);
        OK(uc_context_restore(uc, saved));
        OK(uc_mem_read(uc, a, &v, 8));
        REQUIRE(v == 51);
        OK(uc_context_free(saved));
    } else {
        OK(iuwp_paged_protect(uc, a, PAGE, UC_PROT_READ));
        REQUIRE(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0) == UC_ERR_WRITE_PROT);
        OK(uc_mem_read(uc, a, &v, 8));
        REQUIRE(v == 51);
        flow(uc, c);
        REQUIRE(c[X1_M_store_fast] == old);
    }
    OK(uc_close(uc));
}

static void observed_write(uc_engine *uc, uc_mem_type type, uint64_t address,
                           int size, int64_t value, void *opaque) {
    (void)uc;
    (void)address;
    (void)size;
    (void)value;
    REQUIRE(type == UC_MEM_WRITE);
    ++*(unsigned *)opaque;
}

static void disjoint_window(void) {
    // A high address can share every index bit with an eligible page.
    // It must continue through ordinary translation with its full address.
    const uint32_t code[] = {0xf9000040, 0xf9000081, 0xf9400045, 0xf9400086};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    const uint64_t lo = DATA + PAGE, hi = lo + X1_WINDOW_SIZE;
    OK(uc_mem_map(uc, lo, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    OK(uc_mem_map(uc, hi, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    put(uc, R2, lo);
    put(uc, R0 + 4, hi);
    put(uc, R0, 11);
    put(uc, R1, 22);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    REQUIRE(get(uc, R0 + 5) == 11 && get(uc, R0 + 6) == 22);
    OK(iuwp_paged_unmap(uc, hi, PAGE));
    REQUIRE(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0) == UC_ERR_WRITE_UNMAPPED);
    uint64_t observed;
    OK(uc_mem_read(uc, lo, &observed, sizeof observed));
    REQUIRE(observed == 11);
    OK(uc_close(uc));
}

static void wide_window(bool observe) {
    // Evict x2's TLB slot before each wide access and before the CAS.
    const uint32_t code[] = {
        0xf9000040, 0xf9000081, 0xc8a67c43, // STR X0, STR X1, CAS X6,X3,[X2]
        0xf9000081, 0x3d800440,             // STR X1, STR Q0,[X2,#16]
        0xf9000081, 0x3dc00441,             // STR X1, LDR Q1,[X2,#16]
        0xf9000081, 0xa9412448,             // STR X1, LDP X8,X9,[X2,#16]
    };
    uc_engine *uc = open_cpu_fixture(PAGE, code, sizeof code, true, true);
    iuwp_enable_identity_ram(uc);
    const uint64_t a = DATA + PAGE, b = a + (UINT64_C(1) << 30);
    OK(uc_mem_map(uc, a, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    OK(uc_mem_map(uc, b, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    unsigned writes = 0;
    uc_hook hook;
    if (observe)
        OK(uc_hook_add(uc, &hook, UC_HOOK_MEM_WRITE, observed_write, &writes, 1, 0));
    put(uc, R0, 31);
    put(uc, R1, 51);
    put(uc, R2, a);
    put(uc, R0 + 3, 73);
    put(uc, R0 + 4, b);
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint64_t c[X1_METRICS_COUNT], v, q[2], input[2] = {pair[pass], pair[1 - pass]};
        put(uc, R0 + 6, 31 + pass);
        OK(uc_reg_write(uc, UC_ARM64_REG_Q0, input));
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        OK(uc_mem_read(uc, a, &v, sizeof v));
        REQUIRE(v == (pass ? 31 : 73) && get(uc, R0 + 6) == 31);
        OK(uc_reg_read(uc, UC_ARM64_REG_Q1, q));
        REQUIRE(!memcmp(q, input, sizeof q));
        REQUIRE(get(uc, R0 + 8) == input[0] && get(uc, R0 + 9) == input[1]);
        flow(uc, c);
        if (observe) {
            REQUIRE(!c[X1_M_load_fast] && !c[X1_M_store_fast] && !c[X1_M_atomic_fast]);
            REQUIRE(writes >= (pass + 1) * 6);
        } else {
            REQUIRE(c[X1_M_atomic_fast] == pass + 1);
            REQUIRE(c[X1_M_store_fast] >= pass + 1);
            REQUIRE(c[X1_M_load_fast] == 2 * (pass + 1));
        }
    }
    OK(uc_close(uc));
}

static void changed_chain(void) {
    uint32_t ops[] = {0x8b010005, 0xb4000085, 0x91000ca6, 0x14000002,
                      0xd2800026, 0xd503201f};
    uc_engine *uc = open_engine(PAGE, ops, sizeof ops);
    iuwp_enable_identity_ram(uc);
    put(uc, R0, 7);
    put(uc, R1, 1);
    uint64_t c[X1_METRICS_COUNT];
    for (unsigned i = 0; i < 2; ++i) {
        if (i) {
            uint32_t replacement = 0x910010a6; // ADD X6,X5,#4
            OK(uc_mem_write(uc, CODE + 8, &replacement, 4));
            OK(uc_ctl_remove_cache(uc, CODE + 8, CODE + 12));
        }
        OK(uc_emu_start(uc, CODE, CODE + sizeof ops, 0, 0));
        REQUIRE(get(uc, R0 + 6) == 11 + i);
    }
    flow(uc, c);
    REQUIRE(c[X1_M_trace_forward] == 2);
    OK(uc_close(uc));
    uc = open_engine(PAGE, ops, sizeof ops);
    iuwp_enable_identity_ram(uc);
    put(uc, R1, 1);
    OK(uc_emu_start(uc, CODE, CODE + 8, 0, 0));
    REQUIRE(get(uc, R0 + 5) == 1 && !get(uc, R0 + 6));
    flow(uc, c);
    REQUIRE(!c[X1_M_trace]);
    OK(uc_close(uc));
}

static void check_stage1(void) {
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_FASTMEM", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_WINDOW_FIRST", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_REGISTERS", "1"));
    check_window();
    disjoint_window();
    REQUIRE(!_putenv_s("IUWP_X1_WINDOW_FIRST", "0"));
    disjoint_window();
    conflict_window(false);
    conflict_window(true);
    wide_window(false);
    wide_window(true);
    changed_chain();
    profile_link();
    const uint64_t inputs[] = {0, 1, UINT64_MAX, INT64_MIN, 0x80000000, UINT64_MAX - 3};
    const uint32_t seeds[] = {0, 0x7ffc, 0x7ffe0000};
    unsigned n = 0;
    for (unsigned profile = 0; profile < 2; ++profile) {
        REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
        for (unsigned kind = 0; kind < 5; ++kind)
            for (unsigned cond = 0; cond < ((kind == 2 || kind == 3) ? 14u : 1u); ++cond)
                for (unsigned input = 0; input < sizeof inputs / sizeof *inputs; ++input)
                    for (unsigned seed = 0; seed < sizeof seeds / sizeof *seeds; ++seed) {
                        chain(kind, cond, seeds[seed], inputs[input], profile);
                        ++n;
                    }
    }
    printf("%u cross-block cases in both profiling modes, guarded memory and dynamic link accounting passed\n", n / 2);
}
