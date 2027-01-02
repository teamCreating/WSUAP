// SPDX-License-Identifier: GPL-3.0-only
// Compare builds with this same program. One sample per shape per process.
#include "../../../tests/unicorn_pair_fixture.h"

extern void iuwp_enable_identity_ram(uc_engine *);
enum { PAGE = 16384, STEPS = 1 << 22, BURST = 64 };

static void poll_budget(uc_engine *uc, uint64_t pc, uint32_t size, void *opaque)
{
    (void)uc; (void)pc; (void)size;
    *(uint32_t *)opaque = 0x7f000000;
}

static uint32_t back(unsigned words)
{
    return 0x54000001 | ((-words & 0x7ffff) << 5); // B.NE
}

static void sample(const char *name, const uint32_t *ops, unsigned count, unsigned width,
                   bool stream, bool skew)
{
    uint32_t code[16];
    unsigned n = count;
    memcpy(code, ops, n*4);
    if (stream) {
        code[n++] = 0xf1000463; // SUBS X3,X3,#1
        code[n] = back(n);
        ++n;
        code[n++] = 0xaa0403e0; // MOV X0,X4
        code[n++] = 0xaa0503e1; // MOV X1,X5
        code[n++] = 0xd2800003 | (BURST << 5); // MOV X3,#BURST
    }
    code[n++] = 0xf1000442; // SUBS X2,X2,#1
    code[n] = back(n);
    ++n;
    uc_engine *uc = open_cpu_fixture(PAGE, code, n*4, true, true);
    iuwp_enable_identity_ram(uc);
    uint32_t *budget = iuwp_attach_budget(uc, 0, CODE, CODE + PAGE, true);
    iuwp_bind_poll(uc, poll_budget, budget);
    uint64_t src = DATA + (skew ? 3 : 0), dst = DATA + 6144 + (skew ? 7 : 0);
    unsigned reps = stream ? BURST : 1, size = width * reps;
    uint8_t input[64 * BURST], output[64 * BURST];
    REQUIRE(size <= sizeof input);
    for (unsigned i = 0; i < size; ++i) input[i] = (uint8_t)(37*i + (i >> 8));
    OK(uc_mem_write(uc, src, input, size));
    put(uc, R0 + 4, src);
    put(uc, R0 + 5, dst);
    put(uc, R0, src);
    put(uc, R1, dst);
    put(uc, R0 + 3, reps);
    put(uc, R2, 8192/reps);
    OK(uc_emu_start(uc, CODE, CODE + n*4, 0, 0));
    memset(output, 0, size);
    OK(uc_mem_write(uc, dst, output, size));
    put(uc, R2, STEPS/reps);
    *budget = 0x7f000000;
    LARGE_INTEGER a, b, freq;
    REQUIRE(QueryPerformanceFrequency(&freq) && QueryPerformanceCounter(&a));
    uint64_t start = cycles();
    OK(uc_emu_start(uc, CODE, CODE + n*4, 0, 0));
    uint64_t elapsed = cycles() - start;
    REQUIRE(QueryPerformanceCounter(&b));
    REQUIRE(!get(uc, R2) && get(uc, R0) == src && get(uc, R1) == dst);
    OK(uc_mem_read(uc, dst, output, size));
    REQUIRE(!memcmp(input, output, size));
    printf("%s,%u,%u,%llu,%.6f\n", name, width, STEPS, (unsigned long long)elapsed,
           (b.QuadPart - a.QuadPart)*1e9/freq.QuadPart/STEPS);
    OK(uc_close(uc));
}

int main(void)
{
    const uint32_t q16[] = {0x3dc00000, 0x3d800020};
    const uint32_t q32[] = {0xad400400, 0xad000420};
    const uint32_t q64[] = {0x4c402000, 0x4c002020};
    // LDP/STP Q0,Q1 post-index by 32. The second pair uses Q2,Q3.
    const uint32_t copy32[] = {0xacc10400, 0xac810420};
    const uint32_t copy64[] = {0xacc10400, 0xacc10c02, 0xac810420, 0xac810c22};
    // LDR/STR Q0..Q3 post-index by 16.
    const uint32_t singles[] = {0x3cc10400, 0x3cc10401, 0x3cc10402, 0x3cc10403,
                                0x3c810420, 0x3c810421, 0x3c810422, 0x3c810423};
    puts("shape,bytes,iterations,thread_cycles,ns_per_copy");
    sample("Q16", q16, 2, 16, false, false);
    sample("Q32", q32, 2, 32, false, false);
    sample("Q64", q64, 2, 64, false, false);
    sample("stream32", copy32, 2, 32, true, false);
    sample("skew32", copy32, 2, 32, true, true);
    sample("stream2x32", copy64, 4, 64, true, false);
    sample("skew2x32", copy64, 4, 64, true, true);
    sample("stream4x16", singles, 8, 64, true, false);
    return 0;
}
