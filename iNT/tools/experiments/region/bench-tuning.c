// SPDX-License-Identifier: GPL-3.0-only
// Local mechanism checks. Link this same fixture against both archives.
// The actual IPA launches decide whether the complete change is useful.
#include "../../../tests/unicorn_pair_fixture.h"
#include "x1-flow.h"

extern void iuwp_enable_identity_ram(uc_engine *);
extern void iuwp_x1_flow(uc_engine *, uint64_t *);

enum { page = 16384, steps = 1 << 20 };
static const uint32_t linked[] = {
    0xb5000060, 0xd2800022, 0xd65f03c0, // CBNZ X0,done / MOV X2,#1 / RET
    0xf10004e7, 0x54ffff81              // SUBS X7,X7,#1 / B.NE start
};
static const uint32_t arc[] = {
    0xf90000a9, 0xf94000a2, 0xab110043, 0x54000124, // STR, LDR, ADDS, B.MI end
    0xaa0203e6, 0xc8a67d03, 0xeb0200df, 0x54000040, // MOV, CAS, CMP, B.EQ ret
    0x14000004, 0xd65f03c0, 0xf10004e7, 0x54fffea1
};
static const uint32_t witness[] = {
    0x37000090, 0xaa1003e0, 0xd2800001, 0xd65f03c0, // TBNZ, MOV, MOVZ, RET
    0xf10004e7, 0x54ffff61
};
static const uint32_t walk[] = {
    0xf9400023, 0xf94000a3, 0xd280000b, // prime [X1] once, then [X5] each iteration
    0x6b0d015f, 0x54000143,             // CMP W10,W13 / B.LO end
    0xf86b782e, 0x93c92929, 0xca4e4d29, 0xca0e0129,
    0x9100056b, 0xeb0c017f, 0x54ffff01, // one indexed load per metadata walk
    0xf10004e7, 0x54fffe81              // next iteration starts at LDR X3,[X5]
};
enum Pattern { LINKED, ARC, WITNESS, ADJACENT, CONFLICT };
static const struct { const char *name; const uint32_t *words; size_t size; } patterns[] = {
    {"linked", linked, sizeof linked}, {"arc", arc, sizeof arc},
    {"witness", witness, sizeof witness}, {"adjacent", walk, sizeof walk},
    {"conflict", walk, sizeof walk}
};

static uint64_t run(uc_engine *uc, unsigned kind, unsigned n) {
    put(uc, R0 + 7, n);
    uint64_t start = cycles();
    OK(uc_emu_start(uc, CODE, CODE + patterns[kind].size, 0, 0));
    uint64_t elapsed = cycles() - start;
    REQUIRE(!get(uc, R0 + 7));
    if (kind == LINKED) REQUIRE(get(uc, R2) == 1);
    if (kind == ARC) {
        uint64_t result;
        OK(uc_mem_read(uc, DATA, &result, sizeof result));
        REQUIRE(result == 8 && get(uc, R0 + 6) == 7);
    }
    if (kind == WITNESS) REQUIRE(get(uc, R0) == 2 && get(uc, R1) == 0);
    if (kind >= ADJACENT) REQUIRE(get(uc, R0 + 14) == 151 && get(uc, R0 + 11) == 1);
    return elapsed;
}

static void trial(unsigned kind, bool profile) {
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
    uc_engine *uc = open_cpu_fixture(page, patterns[kind].words, patterns[kind].size, true, true);
    iuwp_enable_identity_ram(uc);
    put(uc, UC_ARM64_REG_X30, CODE + patterns[kind].size - 8);
    put(uc, R0 + 16, 2);
    if (kind == ARC) {
        put(uc, R0 + 5, DATA);
        put(uc, R0 + 8, DATA);
        put(uc, R0 + 9, 7);
        put(uc, R0 + 17, 1);
    } else if (kind >= ADJACENT) {
        uint64_t first = DATA + page, value = 151;
        uint64_t second = first + (kind == CONFLICT ? UINT64_C(1) << 30 : page);
        OK(uc_mem_map(uc, first, page, UC_PROT_READ | UC_PROT_WRITE));
        OK(uc_mem_map(uc, second, page, UC_PROT_READ | UC_PROT_WRITE));
        OK(uc_mem_write(uc, first, &value, sizeof value));
        put(uc, R1, first);
        put(uc, R0 + 5, second);
        put(uc, R0 + 12, 1);
    }
    run(uc, kind, 4096);
    if (profile) {
        // The additional counter is appended so the old archive fills the prefix.
        uint64_t c[X1_METRICS_COUNT] = {0};
        iuwp_x1_flow(uc, c);
        if (kind == ARC) REQUIRE(c[X1_M_arc_equal]);
        if (kind == WITNESS) REQUIRE(c[X1_M_witness] && c[X1_M_predicted]);
        if (kind >= ADJACENT)
            REQUIRE(c[X1_M_metadata] + c[X1_M_metadata_retry] + c[X1_M_tier_poll] == 4096);
        printf("%s,%llu,%llu,%llu,%llu,%llu,%llu,", patterns[kind].name, c[X1_M_promote],
               c[X1_M_arc_equal], c[X1_M_predicted], c[X1_M_metadata], c[X1_M_metadata_retry],
               c[X1_M_metadata_victim]);
    } else printf("%u,%llu\n", steps, run(uc, kind, steps));
    OK(uc_close(uc));
}

int main(void) {
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    REQUIRE(!_putenv_s("IUWP_REGION_CACHE", ""));
    REQUIRE(!_putenv_s("IUWP_X1_FASTMEM", "0"));
    REQUIRE(!_putenv_s("IUWP_X1_REGISTERS", "0"));
    REQUIRE(!_putenv_s("IUWP_X1_STAGE2", "1"));
    for (unsigned i = 0; i <= CONFLICT; ++i) {
        trial(i, true);
        trial(i, false);
    }
}
