// SPDX-License-Identifier: GPL-3.0-only
// Mechanism checks only. The IPA comparison is the selection criterion.
#include "../../../tests/unicorn_pair_fixture.h"
#include "x1-flow.h"

extern void iuwp_enable_identity_ram(uc_engine *);
extern void iuwp_x1_flow(uc_engine *, uint64_t *);

enum { page = 16384, steps = 1 << 20 };
static const uint32_t memory[] = {
    0xf9000040, 0xf9000081, // STR X0,[X2] / STR X1,[X4]
    0xf9400045, 0xf9400086, // LDR X5,[X2] / LDR X6,[X4]
    0xf1000463, 0x54ffff61, // SUBS X3,X3,#1 / B.NE start
};
static const uint32_t chain[] = {
    0x8b010005, 0xb40000a5, // ADD X5,X0,X1 / CBZ X5,end
    0xca0200a5, 0x91000ca0, // EOR X5,X5,X2 / ADD X0,X5,#3
    0xd1000463, 0xb5ffff63, // SUB X3,X3,#1 / CBNZ X3,start
};

static uint64_t run(uc_engine *uc, unsigned n, bool arithmetic) {
    put(uc, R0, 1);
    put(uc, R1, 5);
    put(uc, R0 + 3, n);
    uint64_t start = cycles();
    OK(uc_emu_start(uc, CODE, CODE + sizeof memory, 0, 0));
    uint64_t cost = cycles() - start;
    REQUIRE(!get(uc, R0 + 3));
    if (arithmetic) REQUIRE(get(uc, R0) == 1 + 8 * n);
    else REQUIRE(get(uc, R0 + 5) == 1 && get(uc, R0 + 6) == 5);
    return cost;
}

static void trial(unsigned kind, bool active, bool profile, unsigned round) {
    const bool arithmetic = kind == 2;
    REQUIRE(!_putenv_s("IUWP_X1_FASTMEM", active && !arithmetic ? "1" : "0"));
    REQUIRE(!_putenv_s("IUWP_X1_REGISTERS", active && arithmetic ? "1" : "0"));
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
    uc_engine *uc = open_engine(page, arithmetic ? chain : memory, sizeof memory);
    iuwp_enable_identity_ram(uc);
    if (!arithmetic) {
        const uint64_t first = DATA + page;
        const uint64_t other = first + (kind == 1 ? (UINT64_C(1) << 30) : page);
        OK(uc_mem_map(uc, first, page, UC_PROT_READ | UC_PROT_WRITE));
        OK(uc_mem_map(uc, other, page, UC_PROT_READ | UC_PROT_WRITE));
        put(uc, R2, first);
        put(uc, R0 + 4, other);
    } else put(uc, R2, 0);
    if (profile) {
        run(uc, 4096, arithmetic);
        uint64_t counts[X1_METRICS_COUNT];
        iuwp_x1_flow(uc, counts);
        REQUIRE((counts[X1_M_trace_edges] > 0) == (active && arithmetic));
        REQUIRE((counts[X1_M_load_fast] > 0) == (active && kind == 1));
    } else {
        run(uc, 4096, arithmetic);
        uint64_t elapsed = run(uc, steps, arithmetic);
        printf("%s,%u,%u,%u,%llu\n", arithmetic ? "chain" : kind ? "alias" : "adjacent",
               round, active, steps, (unsigned long long)elapsed);
    }
    OK(uc_close(uc));
}

int main(void) {
    _Static_assert(sizeof memory == sizeof chain, "inconsistent loop endpoints");
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    REQUIRE(!_putenv_s("IUWP_REGION_CACHE", ""));
    REQUIRE(!_putenv_s("IUWP_X1_WINDOW_FIRST", "0"));
    puts("pattern,round,enabled,iterations,thread_cycles");
    for (unsigned kind = 0; kind < 3; ++kind) {
        for (unsigned i = 0; i < 2; ++i) trial(kind, i, true, 0);
        for (unsigned r = 0; r < 8; ++r)
            for (unsigned i = 0; i < 2; ++i) trial(kind, i ^ (r & 1), false, r + 1);
    }
}
