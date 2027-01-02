// SPDX-License-Identifier: GPL-3.0-only
// Two startup targets followed by a different hot target at the same site.
#include "../../../../tests/unicorn_pair_fixture.h"
#include "x1.h"
#include "x1-flow.h"

extern void iuwp_enable_identity_ram(uc_engine *);
extern void iuwp_x1_flow(uc_engine *, uint64_t *);
extern void iuwp_x1_counters(uc_engine *, uint64_t *);

enum { page = 16384 };
static const uint64_t end = CODE + 256;
static const uint64_t first = CODE + page, second = CODE + 2 * page;
static const uint64_t third = CODE + 3 * page, outside = CODE + 4 * page;

static void block(uc_engine *uc, uint64_t pc, unsigned value) {
    const uint32_t code[] = {
        0xd2800000 | (value << 5), // mov x0,#value
        0x14000000 | (uint32_t)(((end - pc - 4) >> 2) & 0x03ffffff)
    };
    OK(uc_mem_write(uc, pc, code, sizeof code));
}

static void jump_from(uc_engine *uc, uint64_t src, uint64_t dest, unsigned value) {
    put(uc, R1, dest);
    put(uc, R0, 0);
    OK(uc_emu_start(uc, src, end, 0, 0));
    REQUIRE(get(uc, R0) == value && get(uc, UC_ARM64_REG_PC) == end);
}

static void jump(uc_engine *uc, uint64_t dest, unsigned value) {
    jump_from(uc, CODE, dest, value);
}

static uint64_t links(uc_engine *uc) {
    uint64_t counts[X1_COUNT];
    iuwp_x1_counters(uc, counts);
    return counts[X1_SECOND_LINK];
}

static void halt(uc_engine *uc, uint64_t pc, uint32_t size, void *data) {
    REQUIRE(pc == third && size == 8);
    ++*(unsigned *)data;
    OK(uc_emu_stop(uc));
}

static void exercise(uint32_t branch, bool enabled, bool profile, bool dispatch) {
    REQUIRE(!_putenv_s("IUWP_X1_HOT_LINKS", enabled ? "1" : "0"));
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
    REQUIRE(!_putenv_s("IUWP_X1_DISPATCH", dispatch ? "1" : "0"));
    uc_engine *uc = open_engine(page, &branch, sizeof branch);
    uint32_t *budget = iuwp_attach_budget(uc, 0, CODE, outside, true);
    unsigned stops = 0;
    iuwp_bind_poll(uc, halt, &stops);
    iuwp_enable_identity_ram(uc);
    for (unsigned i = 1; i <= 4; ++i) {
        uint64_t pc = CODE + i * page;
        OK(uc_mem_map(uc, pc, page, UC_PROT_ALL));
        block(uc, pc, i);
    }
    jump(uc, first, 1);
    jump(uc, second, 2);
    REQUIRE(links(uc) == 1);
    // A moving target or a cross-domain candidate must not evict a link.
    for (unsigned i = 0; i < 24; ++i) {
        jump(uc, third, 3);
        jump(uc, second, 2);
    }
    for (unsigned i = 0; i < 16; ++i) jump(uc, outside, 4);
    jump(uc, second, 2);
    REQUIRE(links(uc) == 1);
    for (unsigned i = 0; i < 7; ++i) jump(uc, third, 3);
    REQUIRE(links(uc) == 1);
    jump(uc, third, 3);
    REQUIRE(links(uc) == 1u + enabled);
    if (branch == 0xd63f0020) REQUIRE(get(uc, UC_ARM64_REG_X30) == CODE + 4);

    // Invalidating the former destination must leave the new incoming edge intact.
    OK(uc_ctl_remove_cache(uc, second, second + 8));
    block(uc, second, 12);
    uint64_t before[X1_METRICS_COUNT], after[X1_METRICS_COUNT];
    iuwp_x1_flow(uc, before);
    for (unsigned i = 0; i < 16; ++i) {
        jump(uc, first, 1);
        jump(uc, third, 3);
    }
    iuwp_x1_flow(uc, after);
    if (profile) {
        REQUIRE(after[X1_M_way0] - before[X1_M_way0] == 16);
        REQUIRE(after[X1_M_way1] - before[X1_M_way1] == 16u * enabled);
        REQUIRE(after[X1_M_unlinked] == before[X1_M_unlinked]);
    }
    *budget = 0x7ffe0000;
    put(uc, R0, 0);
    OK(uc_emu_start(uc, CODE, end, 0, 0));
    REQUIRE(stops == 1 && !get(uc, R0) && get(uc, UC_ARM64_REG_PC) == third);
    *budget = 0;

    OK(uc_ctl_remove_cache(uc, third, third + 8));
    block(uc, third, 13);
    jump(uc, third, 13);
    OK(uc_mem_protect(uc, third, page, UC_PROT_READ));
    REQUIRE(uc_emu_start(uc, CODE, end, 0, 0) == UC_ERR_FETCH_PROT);
    for (unsigned i = 0; i < 16; ++i) jump(uc, second, 12);
    jump(uc, first, 1);
    OK(uc_close(uc));
}

static void check_collision(void) {
    // These two indirect sites share a vote bucket. Their outgoing edges
    // also point into the same incoming lists before the first promotion.
    const uint64_t alias = CODE + (1u << 13) + 4;
    const uint32_t branch = 0xd61f0020;
    REQUIRE(!_putenv_s("IUWP_X1_HOT_LINKS", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_DISPATCH", "0"));
    uc_engine *uc = open_engine(page, &branch, sizeof branch);
    uint32_t *budget = iuwp_attach_budget(uc, 0, CODE, outside, true);
    iuwp_bind_poll(uc, reset_budget, budget);
    iuwp_enable_identity_ram(uc);
    OK(uc_mem_write(uc, alias, &branch, sizeof branch));
    for (unsigned i = 1; i <= 3; ++i) {
        uint64_t pc = CODE + i * page;
        OK(uc_mem_map(uc, pc, page, UC_PROT_ALL));
        block(uc, pc, i);
    }
    jump(uc, first, 1);
    jump(uc, second, 2);
    jump_from(uc, alias, first, 1);
    jump_from(uc, alias, second, 2);
    REQUIRE(links(uc) == 2);
    for (unsigned i = 0; i < 16; ++i) {
        jump(uc, third, 3);
        jump_from(uc, alias, third, 3);
    }
    REQUIRE(links(uc) == 2);
    for (unsigned i = 0; i < 8; ++i) jump(uc, third, 3);
    REQUIRE(links(uc) == 3);
    OK(uc_ctl_remove_cache(uc, second, second + 8));
    block(uc, second, 22);
    jump(uc, third, 3);
    jump_from(uc, alias, second, 22);
    REQUIRE(links(uc) == 4);
    OK(uc_close(uc));
}

int main(void) {
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    REQUIRE(!_putenv_s("IUWP_REGION_CACHE", ""));
    const uint32_t branches[] = {0xd61f0020, 0xd63f0020, 0xd65f0020}; // BR, BLR, RET X1
    for (unsigned b = 0; b < 3; ++b)
        for (unsigned mask = 0; mask < 8; ++mask)
            exercise(branches[b], mask & 1, mask & 2, mask & 4);
    check_collision();
    puts("24 hot link cases plus a colliding site and shared incoming edge check passed");
    return 0;
}
