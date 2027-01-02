// SPDX-License-Identifier: GPL-3.0-only
// Paired thread cycles on the same archive. Each loop toggles just one switch.
#include "../../../tests/unicorn_pair_fixture.h"
#include "x1-flow.h"

extern void iuwp_enable_identity_ram(uc_engine *);
extern void iuwp_x1_flow(uc_engine *, uint64_t *);

enum { PAGE = 16384, STEPS = 1 << 20, CARRY = 0, ARC, DISPATCH };
static const uint32_t guard[] = {
    0xb4000060, 0xd1000400, 0x17fffffe, 0x14000001 // CBZ, SUB, B guard, exit
};
static const uint32_t update[] = {
    0xf90000a9, 0xf94000a2, 0xab110043, 0x54000124, // STR, LDR, ADDS, B.MI end
    0xaa0203e6, 0xc8a67d03, 0xeb0200df, 0x54000040, // MOV, CAS, CMP, B.EQ ret
    0x14000004, 0xd65f03c0, 0xf10004e7, 0x54fffea1
};
static uint32_t targets[22] = {
    0x91000529, 0x9240092a, 0x8b0a0d8b, 0xd61f0160, // ++X9, &7, X12 + (X10 << 3), BR X11
    [20] = 0xf10004e7, [21] = 0x54fffd61           // SUBS, B.NE start
};
static const struct { const char *option; const uint32_t *words; size_t bytes; } tests[] = {
    {"IUWP_X1_CARRY", guard, sizeof guard}, {"IUWP_X1_ARC_LINK", update, sizeof update},
    {"IUWP_X1_DISPATCH", targets, sizeof targets}
};

static uint64_t run(uc_engine *uc, unsigned kind, unsigned count) {
    put(uc, kind == CARRY ? R0 : R0 + 7, count);
    put(uc, R2, 0);
    uint64_t begin = cycles();
    OK(uc_emu_start(uc, CODE, CODE + tests[kind].bytes, 0, 0));
    uint64_t elapsed = cycles() - begin;
    REQUIRE(!get(uc, kind == CARRY ? R0 : R0 + 7));
    if (kind == ARC) {
        uint64_t word;
        OK(uc_mem_read(uc, DATA, &word, sizeof word));
        REQUIRE(word == 8 && get(uc, R0 + 6) == 7);
    }
    if (kind == DISPATCH) REQUIRE(get(uc, R2) == (uint64_t)count / 8 * 36);
    return elapsed;
}

static void trial(unsigned kind, bool active, bool profile, unsigned round) {
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
    REQUIRE(!_putenv_s(tests[kind].option, active ? "1" : "0"));
    uc_engine *uc = open_cpu_fixture(PAGE, tests[kind].words, tests[kind].bytes, true, true);
    iuwp_enable_identity_ram(uc);
    if (kind == ARC) {
        put(uc, UC_ARM64_REG_X30, CODE + sizeof update - 8);
        put(uc, R0 + 5, DATA);
        put(uc, R0 + 8, DATA);
        put(uc, R0 + 9, 7);
        put(uc, R0 + 17, 1);
    } else if (kind == DISPATCH) {
        put(uc, R0 + 12, CODE + 16);
    }
    run(uc, kind, 4096);
    if (profile) {
        uint64_t c[X1_METRICS_COUNT];
        iuwp_x1_flow(uc, c);
        REQUIRE((c[X1_M_carry_skip] > 0) == (kind == CARRY && active));
        REQUIRE((c[X1_M_arc_link] > 0) == (kind == ARC && active));
        REQUIRE((c[X1_M_dispatch_probe] > c[X1_M_dispatch_miss]) == (kind == DISPATCH && active));
    } else {
        uint64_t elapsed = run(uc, kind, STEPS);
        printf("P%u,%u,%u,%u,%llu\n", 7 + kind, round, active, STEPS, (unsigned long long)elapsed);
    }
    OK(uc_close(uc));
    REQUIRE(!_putenv_s(tests[kind].option, "0"));
}

int main(void) {
    const char *reset[] = {"IUWP_REGION_STATS", "IUWP_REGION_CACHE", "IUWP_X1_STAGE2",
        "IUWP_X1_STAGE3", "IUWP_X1_HOT", "IUWP_X1_ARC", "IUWP_X1_PIC", "IUWP_X1_METADATA",
        "IUWP_X1_FASTMEM", "IUWP_X1_REGISTERS", "IUWP_X1_WINDOW_FIRST"};
    for (unsigned i = 0; i < sizeof reset / sizeof *reset; ++i) REQUIRE(!_putenv_s(reset[i], ""));
    for (unsigned i = 0; i < 8; ++i) {
        unsigned index = 4 + 2 * i;
        targets[index] = 0x91000042 | ((i + 1) << 10);
        targets[index + 1] = 0x14000000 | (20 - (index + 1));
    }
    for (unsigned k = 0; k <= DISPATCH; ++k) REQUIRE(!_putenv_s(tests[k].option, "0"));
    puts("feature,round,enabled,iterations,thread_cycles");
    for (unsigned k = 0; k <= DISPATCH; ++k) {
        for (unsigned i = 0; i < 2; ++i) trial(k, i, true, 0);
        for (unsigned r = 0; r < 12; ++r)
            for (unsigned i = 0; i < 2; ++i) trial(k, i ^ (r & 1), false, r + 1);
    }
}
