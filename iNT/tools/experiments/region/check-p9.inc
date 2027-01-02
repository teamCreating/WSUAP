// SPDX-License-Identifier: GPL-3.0-only
// Called in fresh processes by pack_check.py. Each command uses a private pack.
extern uint64_t iuwp_conditional_sites(void);

static void check_p9_many(unsigned count)
{
    enum { LIMIT = 1536 };
    uint32_t code[2 * LIMIT];
    for (unsigned i = 0; i < LIMIT; ++i) {
        code[2*i] = 0x91000442;     // ADD X2, X2, #1
        code[2*i+1] = 0x14000001;   // B next
    }
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    put(uc, R2, 11);
    OK(uc_emu_start(uc, CODE, CODE + 8*count, 0, 0));
    REQUIRE(get(uc, R2) == count + 11);
    OK(uc_close(uc));
}

// Time only first translation and traversal. Run all 1,536 short blocks
// exactly once, with one conditional fall-through per two direct edges.
static void bench_p9_replay(void)
{
    enum { GROUPS = 512 };
    uint32_t code[GROUPS][7];
    for (unsigned i = 0; i < GROUPS; ++i) {
        code[i][0] = code[i][3] = code[i][5] = 0x91000442; // ADD X2, X2, #1
        code[i][1] = 0xf100001f;                          // CMP X0, #0
        code[i][2] = 0x54000041;                          // B.NE +8
        code[i][4] = code[i][6] = 0x14000001;             // B next
    }
    uc_engine *uc = open_engine(PAGE, code[0], sizeof code);
    iuwp_enable_identity_ram(uc);
    put(uc, R0, 0);
    put(uc, R2, 0);
    uint64_t start = cycles();
    OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
    uint64_t elapsed = cycles() - start;
    REQUIRE(get(uc, R2) == 3 * GROUPS);
    OK(uc_close(uc));
    printf("%u %llu\n", GROUPS, (unsigned long long)elapsed);
}

static void check_p9_collision(void)
{
    const uint32_t code[] = {0x91000442, 0x14000001};
    const uint32_t other[] = {0x91000c42, 0x14000001};
    // Deliberately find two PCs mapping to the same initial probe.
    uint64_t mul = UINT64_C(0x9e3779b97f4a7c15);
    uint64_t bucket = ((CODE >> 2) * mul) >> (64 - 19);
    uint64_t pc = CODE + PAGE;
    for (; pc < CODE + (1u << 24); pc += 4)
        if (((pc >> 2) * mul) >> (64 - 19) == bucket && pc % PAGE < PAGE - 8) break;
    REQUIRE(pc < CODE + (1u << 24));
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    OK(uc_mem_map(uc, pc & ~(uint64_t)(PAGE - 1), PAGE, UC_PROT_ALL));
    OK(uc_mem_write(uc, pc, other, sizeof other));
    iuwp_enable_identity_ram(uc);
    put(uc, R2, 0);
    OK(uc_emu_start(uc, CODE, CODE + 8, 0, 0));
    REQUIRE(get(uc, R2) == 1);
    OK(uc_emu_start(uc, pc, pc + 8, 0, 0));
    REQUIRE(get(uc, R2) == 4);
    OK(uc_close(uc));
}

static void check_p9_edges(bool alternate)
{
    // For each condition, exercise both edges and then traverse both links again.
    const uint32_t branches[] = {
        0xb4000040, 0xb5000040, 0x36000040, 0x37000040, 0x54000040, 0x54000041
    };
    uint32_t code[8][4] = {0};
    for (unsigned i = 0; i < 6; ++i) {
        code[i][0] = i < 4 ? 0x91000842 : 0xf100001f; // ADD X2, X2, #2 or CMP X0, #0
        code[i][1] = branches[i] ^ (alternate ? (i < 4 ? 1u << 24 : 1u) : 0);
        code[i][2] = 0x91000442; // ADD X2, X2, #1 on fall-through
        code[i][3] = 0x91001042; // ADD X2, X2, #4 on both paths
    }
    code[6][0] = 0x91000442;  // ADD
    code[6][1] = 0xf1000400;  // SUBS X0, X0, #1
    code[6][2] = 0x54ffffc1;  // B.NE -8
    code[6][3] = 0xd503201f;
    code[7][0] = 0x92401c02;  // AND X2, X0, #255
    code[7][1] = 0x94000002;  // BL +8
    code[7][2] = 0xd4200000;
    code[7][3] = 0x91000442;
    uc_engine *uc = open_engine(PAGE, &code[0][0], sizeof code);
    iuwp_enable_identity_ram(uc);
    uint64_t before = iuwp_conditional_sites();
    for (unsigned i = 0; i < 6; ++i) {
        uint64_t pc = CODE + 16*i;
        for (unsigned j = 0; j < 8; ++j) {
            put(uc, R0, j & 1);
            put(uc, R2, 0);
            OK(uc_emu_start(uc, pc, pc + 16, 0, 0));
            bool taken = ((i ^ j ^ alternate) & 1) == 0;
            REQUIRE(get(uc, R2) == 4u + (i < 4 ? 2 : 0) + !taken);
            if (i >= 4) REQUIRE(!!(get(uc, UC_ARM64_REG_NZCV) & (1u << 30)) == !(j & 1));
        }
    }
    uint64_t loop = CODE + 6*16;
    Result r = {0};
    Poll poll = {iuwp_attach_budget(uc, 0x7ff9, CODE, CODE + PAGE, true), &r};
    iuwp_bind_poll(uc, stop, &poll);
    put(uc, R0, 19);
    put(uc, R2, 0);
    OK(uc_emu_start(uc, loop, loop + 16, 0, 0));
    REQUIRE(r.polls == 1 && r.poll.pc == loop && r.poll.x[2] == 2);
    *poll.budget = 0;
    OK(uc_emu_start(uc, r.poll.pc, loop + 16, 0, 0));
    REQUIRE(get(uc, R2) == 19 && !get(uc, R0));
    put(uc, R0, 0xabc);
    OK(uc_emu_start(uc, loop + 16, loop + 32, 0, 0));
    REQUIRE(get(uc, R2) == 0xbd && get(uc, UC_ARM64_REG_LR) == loop + 24);
    REQUIRE(iuwp_conditional_sites() - before == 7);
    OK(uc_close(uc));
}

static void p9_watch(uc_engine *uc, uint64_t pc, uint32_t size, void *opaque)
{
    (void)uc;
    REQUIRE(pc == CODE + 4 && size == 4);
    ++*(unsigned *)opaque;
}

static void check_p9_guard(const char *mode)
{
    // The same bytes as the body fixture. A word-for-word match cannot
    // override a new exit, observation hook or execute permission change.
    const uint32_t words[] = {0x91001402, 0x91000c42, 0x14000002, 0, 0x91000442};
    uc_engine *uc = open_engine(PAGE, words, sizeof words);
    iuwp_enable_identity_ram(uc);
    uint64_t end = CODE + sizeof words;
    unsigned seen = 0;
    uc_hook hook;
    if (!strcmp(mode, "stop")) {
        end = CODE + 4;
    } else if (!strcmp(mode, "exits")) {
        uint64_t exits[] = {CODE + 4, end};
        OK(uc_ctl_exits_enable(uc));
        OK(uc_ctl_set_exits(uc, exits, 2));
    } else if (!strcmp(mode, "hook")) {
        OK(uc_hook_add(uc, &hook, UC_HOOK_CODE, (void *)p9_watch, &seen, CODE+4, CODE+4));
    } else {
        REQUIRE(!strcmp(mode, "nx"));
        OK(uc_mem_protect(uc, CODE, PAGE, UC_PROT_READ | UC_PROT_WRITE));
    }
    put(uc, R0, 23);
    put(uc, R2, 7);
    uc_err error = uc_emu_start(uc, CODE, end, 0, 0);
    if (!strcmp(mode, "nx")) {
        REQUIRE(error == UC_ERR_FETCH_PROT && get(uc, R2) == 7);
    } else if (!strcmp(mode, "hook")) {
        REQUIRE(error == UC_ERR_OK && seen == 1 && get(uc, R2) == 32);
    } else {
        REQUIRE(error == UC_ERR_OK && get(uc, R2) == 28 && get(uc, UC_ARM64_REG_PC) == CODE + 4);
    }
    OK(uc_close(uc));
}

static void check_p9(const char *name)
{
    REQUIRE(!_putenv_s("IUWP_X1_PREWARM", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_PACK_REPORT", "1"));
    if (!strcmp(name, "many")) check_p9_many(1536);
    else if (!strcmp(name, "few")) check_p9_many(256);
    else if (!strcmp(name, "collision")) check_p9_collision();
    else if (!strcmp(name, "replay")) bench_p9_replay();
    else if (!strncmp(name, "guard-", 6)) check_p9_guard(name + 6);
    else {
        bool alternate = !strcmp(name, "edges-alt");
        bool compact = !strcmp(name, "edges-poll");
        REQUIRE(alternate || compact || !strcmp(name, "edges"));
        if (compact) REQUIRE(!_putenv_s("IUWP_X1_POLL", "1"));
        check_p9_edges(alternate);
    }
}
