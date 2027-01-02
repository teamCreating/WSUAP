// SPDX-License-Identifier: GPL-3.0-only
// Verify each copy against the same engine with forwarding disabled.
#include "../../../tests/unicorn_pair_fixture.h"
#include "x1-flow.h"

extern void iuwp_enable_identity_ram(uc_engine *);
extern void iuwp_x1_flow(uc_engine *, uint64_t *);

enum { PAGE = 16384 };
enum Scenario { NORMAL, SLOW_LOAD, SLOW_STORE, OVERLAP, LOAD_FAULT, STORE_FAULT,
                SHUFFLE, VECTOR_OP, POST_INDEX, SCENARIOS };
typedef struct {
    uint64_t pc, source, dest;
    uint32_t budget;
    uc_err error;
    uint8_t vectors[4][16], bytes[64];
} Result;

static void compare_run(unsigned width, unsigned groups, enum Scenario mode,
                        bool reverse, bool profile)
{
    const unsigned regs[] = {31, 7, 0, 19};
    unsigned n = width / 16, size = width * groups;
    uint32_t code[10];
    unsigned words = 0;
    bool post = mode == POST_INDEX;
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass && mode == VECTOR_OP)
            code[words++] = 0x6e3f1fff; // EOR V31.16B,V31.16B,V31.16B
        for (unsigned j = 0; j < groups; ++j) {
            unsigned i = pass && reverse ? groups - 1 - j : j;
            unsigned a = regs[i*n], b = regs[i*n + (n == 2)];
            if (pass && mode == SHUFFLE && !i) a = 20;
            if (n == 1) {
                uint32_t op = post ? 0x3cc10400 : 0x3dc00000 | (i << 10);
                code[words++] = (op ^ (pass << 22)) | (pass << 5) | a;
            } else {
                uint32_t op = post ? 0xacc10000 : 0xad400000 | (i*2 << 15);
                code[words++] = (op ^ (pass << 22)) | (pass << 5) | (b << 10) | a;
            }
        }
    }
    code[words++] = 0x14000001; // B end
    uint64_t src = DATA + 3, dst = DATA + 1029;
    if (mode == SLOW_LOAD) src = DATA + PAGE - (groups - 1)*width - 7;
    if (mode == SLOW_STORE) dst = DATA + PAGE - 5;
    if (mode == OVERLAP) dst = src + 9;
    if (mode == LOAD_FAULT) src = DATA + 2*PAGE - (groups - 1)*width;
    if (mode == STORE_FAULT) dst = DATA + 2*PAGE - (groups - 1)*width;
    bool fault = mode == LOAD_FAULT || mode == STORE_FAULT;
    Result result[2][3] = {0};
    for (unsigned on = 0; on < 2; ++on) {
        REQUIRE(!_putenv_s("IUWP_X1_COPY", on ? "1" : "0"));
        uc_engine *uc = open_cpu_fixture(PAGE, code, words*4, true, true);
        OK(uc_mem_map(uc, DATA + PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE));
        iuwp_enable_identity_ram(uc);
        uint32_t *budget = iuwp_attach_budget(uc, 0, CODE, CODE + PAGE, true);
        for (unsigned round = 0; round < (fault ? 1u : 3u); ++round) {
            Result *r = &result[on][round];
            uint8_t input[64], poison[64];
            for (unsigned i = 0; i < size; ++i) input[i] = (uint8_t)(i*31 + 29*round);
            memset(poison, 0x5a, sizeof poison);
            unsigned readable = mode == LOAD_FAULT ? size - width : size;
            unsigned writable = mode == STORE_FAULT ? size - width : size;
            if (writable) OK(uc_mem_write(uc, dst, poison, writable));
            if (readable) OK(uc_mem_write(uc, src, input, readable));
            put(uc, R0, src);
            put(uc, R1, dst);
            r->error = uc_emu_start(uc, CODE, CODE + words*4, 0, 0);
            r->budget = *budget;
            r->pc = get(uc, UC_ARM64_REG_PC);
            r->source = get(uc, R0);
            r->dest = get(uc, R1);
            for (unsigned i = 0; i < 4; ++i)
                OK(uc_reg_read(uc, UC_ARM64_REG_Q0 + regs[i], r->vectors[i]));
            if (writable) OK(uc_mem_read(uc, dst, r->bytes, writable));
            REQUIRE(r->error == (mode == LOAD_FAULT ? UC_ERR_READ_UNMAPPED :
                                 mode == STORE_FAULT ? UC_ERR_WRITE_UNMAPPED : UC_ERR_OK));
            if (fault) {
                unsigned op = mode == LOAD_FAULT ? groups-1 : groups + (reverse ? 0 : groups-1);
                REQUIRE(r->pc == CODE + 4*op);
            } else if (mode != SHUFFLE && mode != VECTOR_OP) {
                REQUIRE(!memcmp(input, r->bytes, size));
                REQUIRE(r->source == src + (post ? size : 0));
                REQUIRE(r->dest == dst + (post ? size : 0));
            }
        }
        if (profile) {
            uint64_t flow[X1_METRICS_COUNT];
            iuwp_x1_flow(uc, flow);
            if (!on || mode == VECTOR_OP) REQUIRE(!flow[X1_M_copy_bytes]);
            if (on && !fault && mode != VECTOR_OP && mode != SHUFFLE && mode != SLOW_STORE)
                REQUIRE(flow[X1_M_copy_bytes] >= 2 * size);
        }
        OK(uc_close(uc));
    }
    REQUIRE(!memcmp(result, result + 1, sizeof *result));
}

int main(void)
{
    const char *off[] = {"IUWP_X1_ROADMAP3", "IUWP_X1_STAGE2", "IUWP_X1_STAGE3",
                         "IUWP_X1_REGISTERS", "IUWP_X1_FASTMEM", "IUWP_X1_PREWARM",
                         "IUWP_X1_POLL", "IUWP_REGION_CACHE"};
    for (unsigned i = 0; i < sizeof off/sizeof *off; ++i) REQUIRE(!_putenv_s(off[i], ""));
    unsigned count = 0;
    for (unsigned profile = 0; profile < 2; ++profile) {
        REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
        for (unsigned width = 16; width <= 32; width += 16)
            for (unsigned groups = 1; groups <= 64/width; ++groups)
                for (unsigned mode = 0; mode < SCENARIOS; ++mode)
                    for (unsigned rev = 0; rev <= (groups > 1 && mode != POST_INDEX); ++rev) {
                        compare_run(width, groups, mode, rev, profile);
                        ++count;
                    }
    }
    printf("%u SIMD sequences matched with P7 off and on\n", count);
}
