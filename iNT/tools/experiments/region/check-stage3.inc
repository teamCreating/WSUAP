// SPDX-License-Identifier: GPL-3.0-only
static void replace_input(uc_engine *uc, uint64_t pc, uint32_t size, void *data) {
    (void)size;
    REQUIRE(pc == CODE + 4);
    put(uc, R0, 100);
    *(uint32_t *)data = 0;
}

static void carry_guards(bool profile) {
    // CBZ X0, taken. Both arms consume the value checked in RBX.
    const uint32_t code[] = {
        0xb4000060, 0x91001402, 0x14000003, 0x91001c02,
        0x14000001, 0xd503201f, 0x14000001
    };
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    for (unsigned i = 0; i < 40; ++i) {
        uint64_t v = i % 2 ? (UINT64_C(1) << 32) + i : 0;
        put(uc, R0, v);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        REQUIRE(get(uc, R2) == v + (v ? 5 : 7));
    }
    if (profile) {
        uint64_t c[X1_METRICS_COUNT];
        flow(uc, c);
        REQUIRE(c[X1_M_carry_skip] >= 36);
    }
    // A poll can replace even a correctly carried value.
    uint32_t *budget = iuwp_attach_budget(uc, 0x7ffe, CODE, CODE + PAGE, true);
    iuwp_bind_poll(uc, replace_input, budget);
    put(uc, R0, 1);
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    REQUIRE(get(uc, R2) == 105);
    OK(uc_close(uc));
}

static void check_stage3(void) {
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    REQUIRE(!_putenv_s("IUWP_X1_STAGE3", "1"));
    const unsigned seeds[] = {0, 0x7ffe, 0x7ffc, 0x7ff8, 0x7ff7, 0x7ffe0000, 0x7ffd0000};
    unsigned n = 0;
    for (unsigned profile = 0; profile < 2; ++profile) {
        REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
        carry_guards(profile);
        message_targets(profile, true);
        for (unsigned mode = 0; mode < 5; ++mode)
            for (unsigned i = 0; i < sizeof seeds / sizeof *seeds; ++i) {
                stage2_case(2, mode, seeds[i], profile);
                ++n;
            }
        REQUIRE(!_putenv_s("IUWP_REGION_STATS", "1"));
        dispatch(2, 0, 16, true, NULL);
        dispatch(4, 0, 16, false, NULL);
        stop_in_modifier();
        REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    }
    printf("%u joined ARC checks plus carry, callback and dispatch invalidation passed\n", n);
}
