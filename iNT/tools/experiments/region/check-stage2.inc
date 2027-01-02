// SPDX-License-Identifier: GPL-3.0-only
// Exercise the actual scheduler, links, TLB and instruction invalidation.
static void hot_edge(bool taken, bool profile) {
    uint32_t code[] = {
        0xb40000c0,                         // CBZ X0,taken
        0xd28000a2, 0x91000442, 0xb5000100, // X2 = 5 + 1, CBNZ X0,done
        0x14000007, 0x00000000,
        0xd2800122, 0xd1000442, 0xb4000060, // X2 = 9 - 1, CBZ X0,done
        0x00000000, 0x00000000,
        0x14000001, 0xd503201f, 0x14000001,
    };
    uint64_t end = CODE + sizeof code, tail = CODE + (taken ? 24 : 4);
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    Result r = {0};
    Poll p = { iuwp_attach_budget(uc, 0, CODE, CODE + PAGE, true), &r };
    iuwp_bind_poll(uc, stop, &p);
    uint64_t c[X1_METRICS_COUNT];
    put(uc, R0, !taken);
    for (unsigned i = 0; i < X1_THRESHOLD + 12; ++i) {
        *p.budget = 0;
        put(uc, R2, 0);
        OK(uc_emu_start(uc, CODE, end, 0, 0));
        REQUIRE(get(uc, R2) == (taken ? 8 : 6));
        if (profile && i == X1_THRESHOLD - 2) {
            flow(uc, c);
            REQUIRE(!c[X1_M_promote] && !c[X1_M_hot_tail]);
        }
    }
    if (profile) {
        flow(uc, c);
        REQUIRE(c[X1_M_promote] == 1 && c[X1_M_hot_compile] == 1);
        REQUIRE(c[taken ? X1_M_hot_taken : X1_M_hot_fall] == 12);
        REQUIRE(c[X1_M_hot_tail] == 36 && c[X1_M_hot_constant] == 12 &&
                c[X1_M_hot_elide] == 12);
    }
    // Stop on entry to the original successor, before its first write.
    put(uc, R2, 99);
    *p.budget = 0x7ffd;
    OK(uc_emu_start(uc, CODE, end, 0, 0));
    REQUIRE(r.polls == 1 && r.poll.pc == tail && r.poll.x[2] == 99);
    *p.budget = 0;
    OK(uc_emu_start(uc, r.poll.pc, end, 0, 0));
    REQUIRE(get(uc, R2) == (taken ? 8 : 6));
    if (profile) {
        flow(uc, c);
        REQUIRE(c[X1_M_tier_poll] == 1);
    }
    put(uc, R0, taken);
    OK(uc_emu_start(uc, CODE, end, 0, 0));
    REQUIRE(get(uc, R2) == (taken ? 6 : 8));
    // A hot hint survives, but the changed instruction must be decoded again.
    put(uc, R0, !taken);
    uint32_t replacement = 0xd2800162; // MOV X2,#11
    OK(uc_mem_write(uc, tail, &replacement, 4));
    OK(uc_ctl_remove_cache(uc, tail, tail + 4));
    OK(uc_emu_start(uc, CODE, end, 0, 0));
    REQUIRE(get(uc, R2) == (taken ? 10 : 12));
    put(uc, R2, 0);
    OK(uc_emu_start(uc, CODE, tail + 4, 0, 0));
    REQUIRE(get(uc, R2) == 11 && get(uc, UC_ARM64_REG_PC) == tail + 4);
    OK(uc_close(uc));
}

// Test a secondary, non-constant exit. It must observe the preceding
// zero-extension even when it leaves the predicted path.
static void hot_split(unsigned kind, bool profile) {
    const uint32_t heads[] = {0x35000105, 0xb7f80105, 0x54000101};
    const uint32_t code[] = {
        heads[kind],                        // CBNZ W5, TBNZ X5,#63 or B.NE
        0x2a0303e2, 0x91001c44, 0xb7f80066, // MOV W2,W3, ADD X4,X2,#7, TBNZ X6,#63
        0xd2800027, 0x14000005, 0xd2800047, 0x14000003,
        0xd2800067, 0x14000001, 0x14000001, 0xd503201f, 0x14000001
    };
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    for (unsigned i = 0; i < X1_THRESHOLD + 10; ++i) {
        bool cold = i == X1_THRESHOLD + 5;
        put(uc, R2, 0);
        put(uc, R0 + 3, UINT64_C(0xabab0000ffffffff));
        put(uc, R0 + 4, 0);
        put(uc, R0 + 5, cold ? UINT64_MAX : 0);
        put(uc, R0 + 6, i % 2 ? INT64_MIN : 0);
        put(uc, UC_ARM64_REG_NZCV, cold ? 0 : 0x40000000);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        REQUIRE(get(uc, R2) == (cold ? 0 : UINT32_MAX));
        REQUIRE(get(uc, R0 + 4) == (cold ? 0 : UINT64_C(0x100000006)));
        REQUIRE(get(uc, R0 + 7) == (cold ? 3 : 1 + i % 2));
    }
    if (profile) {
        uint64_t c[X1_METRICS_COUNT];
        flow(uc, c);
        REQUIRE(c[X1_M_hot_fall] >= 9 && c[X1_M_hot_tail] >= 27);
    }
    OK(uc_close(uc));
}

static void linked_return(bool profile) {
    // A plain short return already has two link slots. Even a hot site
    // should keep them, without promoting or invoking the fused PIC.
    const uint32_t code[] = {0xb5000060, 0xd2800022, 0xd65f03c0, 0x14000001};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    put(uc, R0, 0);
    put(uc, UC_ARM64_REG_X30, CODE + 12);
    for (unsigned i = 0; i < X1_THRESHOLD + 10; ++i) {
        put(uc, R2, 0);
        OK(uc_emu_start(uc, CODE, CODE + sizeof code, 0, 0));
        REQUIRE(get(uc, R2) == 1);
    }
    if (profile) {
        uint64_t c[X1_METRICS_COUNT];
        flow(uc, c);
        REQUIRE(!c[X1_M_promote] && !c[X1_M_returns]);
    }
    OK(uc_close(uc));
}

static void predicted_return(bool profile) {
    const uint32_t code[] = {0x37000090, 0xaa1003e0, 0xd2800001, 0xd65f03c0,
                             0x14000001, 0x14000001, 0xd503201f, 0x14000001};
    uc_engine *uc = open_engine(PAGE, code, sizeof code);
    iuwp_enable_identity_ram(uc);
    uint64_t end = CODE + sizeof code, page = CODE + PAGE;
    put(uc, R0 + 16, 0x4242);
    put(uc, UC_ARM64_REG_X30, page);
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint32_t target[] = {0xd2800024 | (pass << 6),
                             0x14000000 | (0x3ffffff & ((end - page - 4) >> 2))};
        OK(uc_mem_map(uc, page, PAGE, UC_PROT_ALL));
        OK(uc_mem_write(uc, page, target, sizeof target));
        for (unsigned i = 0; i < 6; ++i) {
            put(uc, R0 + 4, 0);
            OK(uc_emu_start(uc, CODE, end, 0, 0));
            REQUIRE(get(uc, R0 + 4) == 1 + 2 * pass);
        }
        OK(uc_mem_unmap(uc, page, PAGE));
        REQUIRE(uc_emu_start(uc, CODE, end, 0, 0) == UC_ERR_FETCH_UNMAPPED);
    }
    if (profile) {
        uint64_t c[X1_METRICS_COUNT];
        flow(uc, c);
        REQUIRE(c[X1_M_predicted] && c[X1_M_predicted] < c[X1_M_returns]);
    }
    OK(uc_close(uc));
}

static void message_targets(bool profile, bool direct) {
    uint32_t code[24] = {0};
    dispatch_code(code, 0, 16);
    for (unsigned i = 0; i < 4; ++i) {
        code[12 + 2*i] = 0xd2800002 | ((1 + i) << 5);
        code[13 + 2*i] = 0x14000000 | (20 - (13 + 2*i));
    }
    code[20] = 0x14000002;
    code[22] = 0x14000002;
    uc_engine *uc = open_cpu_fixture(PAGE, code, sizeof code, true, true);
    iuwp_enable_identity_ram(uc);
    uint64_t end = CODE + sizeof code, c[X1_METRICS_COUNT];
    for (unsigned pass = 0; pass < 8; ++pass) {
        if (pass == 4) {
            uint32_t word = 0xd2800122; // MOV X2,#9
            OK(uc_mem_write(uc, CODE + 64, &word, 4));
            OK(uc_ctl_remove_cache(uc, CODE + 64, CODE + 68));
        }
        if (pass == 6) OK(uc_ctl_flush_tlb(uc));
        for (unsigned i = 0; i < 4; ++i) {
            // Replace only the method pointer, without changing the class or selector.
            uint64_t entry[] = { CODE + 48 + i * 8, 0x123456 };
            OK(uc_mem_write(uc, DATA, entry, sizeof entry));
            put(uc, R1, entry[1]);
            put(uc, R0 + 10, DATA);
            put(uc, R0 + 13, DATA);
            put(uc, R0 + 16, 0x321);
            OK(uc_emu_start(uc, CODE, end, 0, 0));
            REQUIRE(get(uc, R2) == (pass >= 4 && i == 2 ? 9 : 1 + i));
        }
    }
    if (profile) {
        flow(uc, c);
        if (direct) {
            if (c[X1_M_dispatch_miss] >= c[X1_M_dispatch_probe])
                fprintf(stderr, "dispatch probes=%llu misses=%llu\n",
                        c[X1_M_dispatch_probe], c[X1_M_dispatch_miss]);
            REQUIRE(c[X1_M_dispatch_probe] && c[X1_M_dispatch_miss] &&
                    c[X1_M_dispatch_miss] < c[X1_M_dispatch_probe]);
        } else {
            REQUIRE(c[X1_M_messages] && c[X1_M_message_hit] &&
                    c[X1_M_message_hit] < c[X1_M_messages]);
        }
    }
    OK(uc_close(uc));
}

// Compare flags, all touched registers, exceptions and poll state, including
// the resumed execution. A faulting iteration cannot publish part of a result.
static void stage2_case(unsigned kind, unsigned mode, unsigned seed, bool profile) {
    uint32_t meta[] = {
        0xf9400023, 0x6b0d015f, 0x54000123, // warm load, CMP W10,W13, B.LO end
        0xf86b782e, 0x93c92929, 0xca4e4d29, 0xca0e0129, // indexed load, ROR, EOR, EOR
        0x9100056b, 0xeb0c017f, 0x54ffff01, // next index, CMP, B.NE guard
        0x14000001
    };
    uint32_t witness[] = {
        0x37000090, 0xaa1003e0, 0xd2800001, 0xd65f03c0, 0x14000001
    };
    uint32_t arc[] = {
        0xf90000a9, 0xf94000a2, 0xab110043, 0x540000e4, // STR, LDR, ADDS, B.MI end
        0xaa0203e6, 0xc8a67d03, 0xeb0200df, 0x54000040, // MOV, CAS, CMP, B.EQ ret
        0x14000002, 0xd65f03c0
    };
    uint32_t *code = kind == 0 ? meta : kind == 1 ? witness : arc;
    unsigned bytes = kind == 0 ? sizeof meta : kind == 1 ? sizeof witness : sizeof arc;
    uint32_t conflict[1 + sizeof meta / sizeof *meta];
    if (mode == 6) {
        conflict[0] = meta[0];
        memcpy(conflict + 1, meta, sizeof meta);
        conflict[1] = 0xf94000a3; // LDR X3,[X5] displaces [X1] before the guard
        code = conflict;
        bytes = sizeof conflict;
    }
    if (mode == 3) {
        meta[4] ^= 9u << 10; // different rotate distance
        meta[5] ^= 7u << 10;
        witness[2] = 0xd2800041; // different status
        arc[9] = 0xd503201f; // no return
    }
    if (mode == 5) {
        // The result of the indexed load aliases the base. Reject the
        // specialization even though this particular walk has one element.
        meta[3] = 0xf86b7821;
        meta[5] = 0xca414d29;
        meta[6] = 0xca010129;
    }
    FieldResult results[2] = {0};
    for (unsigned active = 0; active <= 1; ++active) {
        Result *r = &results[active].cpu;
        uc_engine *uc = open_cpu_fixture(PAGE, code, bytes, true, true);
        if (active) iuwp_enable_identity_ram(uc);
        uint64_t data[8] = {7, UINT64_MAX, INT64_MIN, 151, 67};
        OK(uc_mem_write(uc, DATA, data, sizeof data));
        uint64_t end = CODE + bytes;
        put(uc, UC_ARM64_REG_X30, end);
        put(uc, R1, DATA);
        put(uc, R0 + 5, DATA);
        if (mode == 6) {
            uint64_t alias = DATA + (UINT64_C(1) << 30);
            OK(uc_mem_map(uc, alias, PAGE, UC_PROT_READ));
            put(uc, R0 + 5, alias);
        }
        put(uc, R0 + 8, DATA + (mode == 2 ? 8 : 0));
        put(uc, R0 + 9, kind == 2 ? 7 : UINT64_MAX - 6);
        put(uc, R0 + 10, mode == 1 ? 2 : 7);
        unsigned index = mode == 2 ? PAGE / 8 : 0;
        put(uc, R0 + 11, index);
        put(uc, R0 + 12, index + (mode == 5 ? 1 : 5));
        put(uc, R0 + 13, 5);
        put(uc, R0 + 16, mode == 1 ? 3 : mode == 2 ? 0 : 0x1234);
        put(uc, R0 + 17, mode == 1 ? -8 : -2);
        if (mode == 4) end = CODE + (kind == 0 ? 20 : kind == 1 ? 8 : 36);
        Poll p = {iuwp_attach_budget(uc, seed, CODE, CODE + PAGE, true), r};
        iuwp_bind_poll(uc, stop, &p);
        r->error = uc_emu_start(uc, CODE, end, 0, 0);
        if (r->polls) {
            REQUIRE(r->error == UC_ERR_OK);
            *p.budget = 0;
            r->error = uc_emu_start(uc, r->poll.pc, end, 0, 0);
        }
        REQUIRE(r->error == (kind == 0 && mode == 2 ? UC_ERR_READ_UNMAPPED : UC_ERR_OK));
        snapshot(uc, *p.budget, &r->exit);
        OK(uc_mem_read(uc, DATA, results[active].words, sizeof data));
        if (kind == 2 && profile && active && getenv("IUWP_X1_STAGE3")) {
            uint64_t c[X1_METRICS_COUNT];
            flow(uc, c);
            if (!mode && !seed) REQUIRE(c[X1_M_arc_link] == 1);
            if (!mode && seed == 0x7ff7) {
                REQUIRE(c[X1_M_arc_link_poll] == 1 && !c[X1_M_arc_link]);
                REQUIRE(r->polls == 1 && r->poll.pc == CODE + 36);
            }
            if (mode) REQUIRE(!c[X1_M_arc_link] && !c[X1_M_arc_link_poll]);
        }
        if (profile && active && !seed) {
            uint64_t c[X1_METRICS_COUNT];
            flow(uc, c);
            if (!mode && !kind) {
                // Code and data may evict each other from the direct TLB.
                REQUIRE(c[X1_M_metadata] && c[X1_M_metadata] + c[X1_M_metadata_retry] == 5);
            }
            if (!mode && kind == 1) REQUIRE(c[X1_M_witness] == 1);
            if (!mode && kind == 2) REQUIRE(c[X1_M_arc_equal] && c[X1_M_arc_return]);
            if (mode == 4 || mode == 1)
                REQUIRE(!c[X1_M_arc_return] && !c[X1_M_metadata] && !c[X1_M_witness]);
            if (mode == 2 && !kind) REQUIRE(c[X1_M_metadata_retry]);
            if (mode == 5) REQUIRE(!c[X1_M_metadata] && !c[X1_M_metadata_retry]);
            if (mode == 6) REQUIRE(c[X1_M_metadata_victim] && c[X1_M_metadata] == 5);
        }
        if (mode == 6 && !seed) {
            // Enter the previously translated guard without either warm
            // load. A stale victim entry would hide this guest fault.
            OK(uc_mem_unmap(uc, DATA, PAGE));
            put(uc, R0 + 11, 0);
            put(uc, R0 + 12, 1);
            REQUIRE(uc_emu_start(uc, CODE + 8, end, 0, 0) == UC_ERR_READ_UNMAPPED);
            REQUIRE(get(uc, UC_ARM64_REG_PC) == CODE + 16 && !get(uc, R0 + 11));
        }
        OK(uc_close(uc));
    }
    if (memcmp(results, results + 1, sizeof(FieldResult))) {
        fprintf(stderr, "stage2 kind=%u mode=%u seed=%x profile=%u\n", kind, mode, seed, profile);
        for (unsigned i = 0; i < 2; ++i) {
            Result *r = &results[i].cpu;
            fprintf(stderr, "pc=%llx budget=%x poll=%llx:%x flags=%llx acc=%llx\n",
                    r->exit.pc, r->exit.budget, r->poll.pc, r->poll.budget,
                    r->exit.flags, r->exit.x[9]);
        }
        exit(1);
    }
}

static void check_stage2(void) {
    REQUIRE(!_putenv_s("IUWP_X1_STAGE2", "1"));
    REQUIRE(!_putenv_s("IUWP_X1_PROFILE", "1"));
    REQUIRE(!_putenv_s("IUWP_REGION_STATS", ""));
    unsigned n = check_fields();
    dispatch(2, 0, 16, true, NULL);
    dispatch(4, 0, 16, false, NULL);
    stop_in_modifier();
    const unsigned seeds[] = {0, 0x7ffe, 0x7ffc, 0x7ff7, 0x7ffe0000, 0x7ffd0000};
    for (unsigned profile = 0; profile <= 1; ++profile) {
        REQUIRE(!_putenv_s("IUWP_X1_PROFILE", profile ? "1" : "0"));
        hot_edge(false, profile);
        hot_edge(true, profile);
        for (unsigned kind = 0; kind < 3; ++kind) hot_split(kind, profile);
        message_targets(profile, false);
        linked_return(profile);
        predicted_return(profile);
        for (unsigned kind = 0; kind < 3; ++kind)
            for (unsigned mode = 0; mode < (kind == 0 ? 7u : 5u); ++mode)
                for (unsigned i = 0; i < sizeof seeds / sizeof *seeds; ++i) {
                    stage2_case(kind, mode, seeds[i], profile);
                    ++n;
                }
    }
    printf("%u stage two differential cases plus hot edges and message invalidation passed\n", n);
}
