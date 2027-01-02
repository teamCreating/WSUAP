// SPDX-License-Identifier: GPL-3.0-only
#include "../../../tests/unicorn_pair_fixture.h"

extern void iuwp_enable_identity_ram(uc_engine *);
enum { PAGE = 16384, STEPS = 1 << 21 };
static void poll_budget(uc_engine *uc, uint64_t pc, uint32_t size, void *opaque) {
    (void)uc; (void)pc; (void)size;
    // A 256-block scheduler slice with both counter halves enabled.
    *(uint32_t *)opaque = 0x7f000000;
}

static void trial(unsigned mode, unsigned round, unsigned on) {
    static const uint32_t words[][4] = {
        {0x3dc00000, 0x3d800020, 0xf1000442, 0x54ffffa1}, // LDR/STR Q
        {0xad400400, 0xad000420, 0xf1000442, 0x54ffffa1}, // LDP/STP Q
        {0x4c402000, 0x4c002020, 0xf1000442, 0x54ffffa1}, // LD1/ST1 4Q
        {0xf1000442, 0x54ffffe1}                          // SUBS/B.NE
    };
    REQUIRE(!_putenv_s("IUWP_X1_COPY", mode < 3 && on ? "1" : "0"));
    REQUIRE(!_putenv_s("IUWP_X1_POLL", mode == 3 && on ? "1" : "0"));
    unsigned n = mode < 3 ? 16 : 8;
    uc_engine *uc = open_cpu_fixture(PAGE, words[mode], n, true, true);
    iuwp_enable_identity_ram(uc);
    uint32_t *budget = iuwp_attach_budget(uc, 0x7f000000, CODE, CODE + PAGE, true);
    iuwp_bind_poll(uc, poll_budget, budget);
    uint8_t input[64], output[64];
    for (unsigned i = 0; i < sizeof input; ++i) input[i] = round + i;
    OK(uc_mem_write(uc, DATA, input, sizeof input));
    put(uc, R0, DATA);
    put(uc, R1, DATA + 128);
    put(uc, R2, 4096);
    OK(uc_emu_start(uc, CODE, CODE + n, 0, 0));
    put(uc, R2, STEPS);
    *budget = 0x7f000000;
    uint64_t start = cycles();
    OK(uc_emu_start(uc, CODE, CODE + n, 0, 0));
    uint64_t elapsed = cycles() - start;
    REQUIRE(!get(uc, R2));
    if (mode < 3) {
        OK(uc_mem_read(uc, DATA + 128, output, sizeof output));
        REQUIRE(!memcmp(input, output, 16u << mode));
    }
    printf("%s,%u,%u,%u,%llu\n", ((const char *[]){"Q16","Q32","Q64","Poll"})[mode],
           round, on, STEPS, (unsigned long long)elapsed);
    OK(uc_close(uc));
}

/* A fresh process per sample includes the first use of Windows data
 * protection. Time setup only, before decoding any guest instructions. */
static void startup(void) {
    const uint32_t nop = 0xd503201f;
    uc_engine *uc = open_cpu_fixture(PAGE, &nop, sizeof nop, true, true);
    LARGE_INTEGER a, b, frequency;
    REQUIRE(QueryPerformanceFrequency(&frequency));
    REQUIRE(QueryPerformanceCounter(&a));
    iuwp_enable_identity_ram(uc);
    REQUIRE(QueryPerformanceCounter(&b));
    printf("%.6f\n", (b.QuadPart - a.QuadPart) * 1000.0 / frequency.QuadPart);
    OK(uc_close(uc));
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "startup")) {
        startup();
        return 0;
    }
    REQUIRE(argc == 1);
    const char *off[] = {"IUWP_X1_PROFILE", "IUWP_X1_STAGE2", "IUWP_X1_STAGE3",
        "IUWP_X1_ROADMAP3", "IUWP_X1_CARRY", "IUWP_X1_ARC_LINK", "IUWP_X1_DISPATCH",
        "IUWP_X1_FASTMEM", "IUWP_X1_REGISTERS", "IUWP_X1_PREWARM", "IUWP_X1_PIC",
        "IUWP_X1_ARC", "IUWP_X1_HOT", "IUWP_X1_METADATA", "IUWP_X1_WINDOW_FIRST"};
    for (unsigned i = 0; i < sizeof off / sizeof *off; ++i) REQUIRE(!_putenv_s(off[i], "0"));
    puts("feature,round,enabled,iterations,thread_cycles");
    for (unsigned k = 0; k < 4; ++k)
        for (unsigned r = 0; r < 12; ++r)
            for (unsigned i = 0; i < 2; ++i) trial(k, r + 1, (r & 1) ^ i);
}
