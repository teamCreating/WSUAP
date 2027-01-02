// SPDX-License-Identifier: GPL-3.0-only
static void check_cached_body(bool changed)
{
    REQUIRE(!_putenv_s("IUWP_X1_PREWARM", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_PACK_REPORT", "1"));
    // Same address, first word and exit for both programs. Checking only
    // the index and first-word tag would execute the wrong ADD.
    uint32_t words[] = {0x91001402, 0x91000c42, 0x14000002, 0, 0x91000442};
    if (changed) words[1] = 0x91002842;
    uc_engine *uc = open_engine(PAGE, words, sizeof words);
    iuwp_enable_identity_ram(uc);
    for (unsigned i = 0; i < 5; ++i) {
        put(uc, R0, 23 + i);
        OK(uc_emu_start(uc, CODE, CODE + sizeof words, 0, 0));
        REQUIRE(get(uc, R2) == (changed ? 39 : 32) + i);
    }
    // Re-translate after invalidation. Previously warmed code must lose
    // eligibility even when the replacement has the same length.
    words[1] = 0x91000842;
    OK(uc_mem_write(uc, CODE + 4, &words[1], 4));
    OK(uc_ctl_remove_cache(uc, CODE, CODE + 12));
    put(uc, R0, 0);
    OK(uc_emu_start(uc, CODE, CODE + sizeof words, 0, 0));
    REQUIRE(get(uc, R2) == 8);
    OK(uc_close(uc));
}

static void check_simd_copy(unsigned shape, unsigned mode, bool profile)
{
    const uint32_t load[] = {0x3dc00000, 0xad400400, 0x4c402000};
    const uint32_t store[] = {0x3d800020, 0xad000420, 0x4c002020};
    uint32_t code[4] = {load[shape], store[shape], 0x14000001};
    unsigned size = 16u << shape, words = 3;
    if (mode == 4 || mode == 5) {
        // A branch or EOR V0.16B,V0.16B,V0.16B must prevent forwarding.
        code[1] = mode == 4 ? 0x14000001 : 0x6e201c00;
        code[2] = store[shape];
        code[3] = 0x14000001;
        ++words;
    }
    struct CopyState {
        uint8_t bytes[64], vectors[64];
        Snapshot exit;
        uc_err error;
    } results[2] = {0};
    uint64_t src = DATA + 3, dst = DATA + 161;
    if (mode == 1) src = DATA + PAGE - 7;
    if (mode == 2) dst = DATA + PAGE - 7;
    if (mode == 3) dst = src + 5;
    if (mode == 6) dst = DATA + PAGE * 2;
    if (mode == 7) src = DATA + PAGE * 2;
    for (unsigned on = 0; on < 2; ++on) {
        REQUIRE(!_putenv_s("IUWP_X1_COPY", on ? "1" : "0"));
        uc_engine *uc = open_cpu_fixture(PAGE, code, words*4, true, true);
        OK(uc_mem_map(uc, DATA + PAGE, PAGE, UC_PROT_READ | UC_PROT_WRITE));
        iuwp_enable_identity_ram(uc);
        uint32_t *budget = iuwp_attach_budget(uc, 0, CODE, CODE + PAGE, true);
        struct CopyState *state = &results[on];
        for (unsigned pass = 0; pass < 3; ++pass) {
            uint8_t bytes[64];
            for (unsigned i = 0; i < size; ++i) bytes[i] = i * 13 + 1 + pass;
            if (mode != 7) OK(uc_mem_write(uc, src, bytes, size));
            put(uc, R0, src);
            put(uc, R1, dst);
            state->error = uc_emu_start(uc, CODE, CODE + words*4, 0, 0);
            snapshot(uc, *budget, &state->exit);
            REQUIRE(state->error == (mode == 6 ? UC_ERR_WRITE_UNMAPPED :
                                     mode == 7 ? UC_ERR_READ_UNMAPPED : UC_ERR_OK));
            if (mode >= 6) REQUIRE(state->exit.pc == CODE + (mode == 6 ? 4 : 0));
            if (mode != 6) OK(uc_mem_read(uc, dst, state->bytes, size));
            for (unsigned i = 0; i < size/16; ++i)
                OK(uc_reg_read(uc, UC_ARM64_REG_Q0 + i, state->vectors + i*16));
            if (mode < 5) REQUIRE(!memcmp(bytes, state->bytes, size));
            if (mode == 5) REQUIRE(!memcmp(state->bytes, (uint8_t[16]){0}, 16));
            if (mode >= 6) break;
        }
        if (profile) {
            uint64_t c[X1_METRICS_COUNT];
            flow(uc, c);
            bool eligible = on && mode < 4 && mode != 2;
            REQUIRE(eligible ? c[X1_M_copy_bytes] >= 2 * size : !c[X1_M_copy_bytes]);
        }
        OK(uc_close(uc));
    }
    REQUIRE(!memcmp(results, results+1, sizeof results[0]));
}

static void check_poll_case(unsigned seed, bool profile)
{
    const uint32_t code[] = {
        0x91000442, 0xf1000400, 0x54ffffc1, 0x14000001 // ADD, SUBS, B.NE, B end
    };
    Result results[2] = {0};
    for (unsigned on = 0; on < 2; ++on) {
        REQUIRE(!_putenv_s("IUWP_X1_POLL", on ? "1" : "0"));
        uc_engine *uc = open_engine(PAGE, code, sizeof code);
        iuwp_enable_identity_ram(uc);
        Result *r = &results[on];
        Poll p = {iuwp_attach_budget(uc, seed, CODE, CODE + PAGE, true), r};
        iuwp_bind_poll(uc, stop, &p);
        put(uc, R0, 16);
        put(uc, R2, 0);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        if (r->polls) {
            *p.budget = 0;
            OK(uc_emu_start(uc, r->poll.pc, CODE + sizeof code, 0, 0));
        }
        snapshot(uc, *p.budget, &r->exit);
        REQUIRE(r->exit.x[2] == 16);
        if (profile) {
            uint64_t c[X1_METRICS_COUNT];
            flow(uc, c);
            REQUIRE(c[X1_M_compact_poll] == (on ? c[X1_M_blocks] : 0));
            REQUIRE(c[X1_M_blocks] >= 16);
        }
        OK(uc_close(uc));
    }
    REQUIRE(!memcmp(results, results+1, sizeof results[0]));
}

static void check_roadmap3(void)
{
    const uint32_t seeds[] = {0, 0x7fff, 0x7ffe, 0x7ffc, 0x7ff9, 0x7fcf,
                              0x7fff0000, 0x7ffe0000, 0x7ff00000, 0x7fff7fff};
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    for (unsigned profile = 0; profile < 2; ++profile) {
        REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
        REQUIRE(!_putenv_s("IUWP_X1_POLL", "0"));
        for (unsigned shape = 0; shape < 3; ++shape)
            for (unsigned mode = 0; mode < 8; ++mode)
                check_simd_copy(shape, mode, profile);
        REQUIRE(!_putenv_s("IUWP_X1_COPY", "0"));
        for (unsigned i = 0; i < sizeof seeds/sizeof *seeds; ++i)
            check_poll_case(seeds[i], profile);
    }
    puts("48 SIMD and 20 scheduler comparisons passed");
}
