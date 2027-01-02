/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shared x64 exit for indirect sites after the two patchable guards.
 * Probe only the primary slot in the CPU's own jump cache. The normal
 * helper owns the other way, refill, page lookup and unusual CPU states.
 * There is no new lifetime for a translation or a cached method address.
 */
void *x1_dispatch_miss(CPUArchState *);

static void x1_emit_dispatch(TCGContext *s)
{
    const int env = TCG_AREG0, pc = TCG_REG_RDX, tb = TCG_REG_RAX;
    const int hash = TCG_REG_R8, work = TCG_REG_R9;
    const intptr_t cpu = (intptr_t)offsetof(ArchCPU, parent_obj) -
                         (intptr_t)offsetof(ArchCPU, env);
    tcg_insn_unit *miss[10];
    unsigned n = 0;
#define X1_MISS_IF(cc) do { \
    tcg_out_opc(s, OPC_JCC_long + (cc), 0, 0, 0); \
    if (n == ARRAY_SIZE(miss)) tcg_abort(); \
    miss[n++] = s->code_ptr; \
    tcg_out32(s, 0); \
} while (0)
    s->lookup.dispatch = s->code_ptr;
#ifndef CONFIG_DEBUG_TCG
    /* Match tb_jmp_cache_hash_func. This path runs with no live temps. */
    tcg_out_ld(s, TCG_TYPE_I64, pc, env, offsetof(CPUARMState, pc));
    tcg_out_mov(s, TCG_TYPE_I64, hash, pc);
    tcg_out_shifti(s, SHIFT_SHR + P_REXW, hash, 2);
    tcg_out_mov(s, TCG_TYPE_I64, work, hash);
    tcg_out_shifti(s, SHIFT_SHR + P_REXW, work, TB_JMP_CACHE_BITS);
    tgen_arithr(s, ARITH_XOR, hash, work);
    tcg_out_shifti(s, SHIFT_SHR + P_REXW, work, TB_JMP_CACHE_BITS);
    tgen_arithr(s, ARITH_XOR, hash, work);
    tgen_arithi(s, ARITH_AND, hash, TB_JMP_CACHE_SIZE - 1, 0);
    tcg_out_modrm_sib_offset(s, OPC_MOVL_GvEv + P_REXW, tb, env, hash, 3,
                             cpu + offsetof(CPUState, tb_jmp_cache));
    tcg_out_cmp(s, tb, 0, 1, P_REXW);
    X1_MISS_IF(JCC_JE);
    tcg_out_modrm_offset(s, OPC_CMP_GvEv + P_REXW, pc, tb, offsetof(TranslationBlock, pc));
    X1_MISS_IF(JCC_JNE);
    tcg_out_modrm_offset(s, OPC_ARITH_EvIb + P_REXW, ARITH_CMP, tb,
                         offsetof(TranslationBlock, cs_base));
    tcg_out8(s, 0);
    X1_MISS_IF(JCC_JNE);

    /* Mirror iuwp_a64_tb_flags and arm_tb_btype_flags. Branches on
     * BTI-capable CPUs can arrive with a nonzero dynamic BTYPE. */
    tcg_out_ld(s, TCG_TYPE_I32, work, env, offsetof(CPUARMState, hflags));
    tcg_out_mov(s, TCG_TYPE_I32, hash, work);
    tgen_arithi(s, ARITH_AND, hash, R_TBFLAG_ANY_AARCH64_STATE_MASK |
                R_TBFLAG_ANY_SS_ACTIVE_MASK, 0);
    tgen_arithi(s, ARITH_CMP, hash, R_TBFLAG_ANY_AARCH64_STATE_MASK, 1);
    X1_MISS_IF(JCC_JNE);
    tcg_out_ld(s, TCG_TYPE_I32, hash, env, (intptr_t)offsetof(ArchCPU, isar.id_aa64pfr1)
                                           - (intptr_t)offsetof(ArchCPU, env));
    tgen_arithi(s, ARITH_AND, hash, R_ID_AA64PFR1_BT_MASK, 1);
    tcg_out_opc(s, OPC_JCC_long + JCC_JE, 0, 0, 0);
    tcg_insn_unit *plain = s->code_ptr;
    tcg_out32(s, 0);
    tcg_out_ld(s, TCG_TYPE_I32, hash, env, offsetof(CPUARMState, btype));
    tcg_out_shifti(s, SHIFT_SHL, hash, R_TBFLAG_A64_BTYPE_SHIFT);
    tgen_arithi(s, ARITH_AND, hash, R_TBFLAG_A64_BTYPE_MASK, 0);
    tgen_arithi(s, ARITH_AND, work, ~R_TBFLAG_A64_BTYPE_MASK, 0);
    tgen_arithr(s, ARITH_OR, work, hash);
    tcg_patch32(plain, s->code_ptr - (plain + 4));
    tcg_out_modrm_offset(s, OPC_CMP_GvEv, work, tb, offsetof(TranslationBlock, flags));
    X1_MISS_IF(JCC_JNE);

    tcg_out_ld(s, TCG_TYPE_I32, work, tb, offsetof(TranslationBlock, trace_vcpu_dstate));
    tcg_out_modrm_offset(s, OPC_CMP_GvEv + (sizeof(((CPUState *)0)->trace_dstate[0]) == 8
                         ? P_REXW : 0), work, env, cpu + offsetof(CPUState, trace_dstate));
    X1_MISS_IF(JCC_JNE);
    tcg_out_ld(s, TCG_TYPE_I32, work, env, cpu + offsetof(CPUState, cluster_index));
    tcg_out_shifti(s, SHIFT_SHL, work, CF_CLUSTER_SHIFT);
    if (curr_cflags() & ~CF_CLUSTER_MASK)
        tgen_arithi(s, ARITH_OR, work, curr_cflags() & ~CF_CLUSTER_MASK, 0);
    tcg_out_ld(s, TCG_TYPE_I32, hash, tb, offsetof(TranslationBlock, cflags));
    tgen_arithi(s, ARITH_AND, hash, CF_HASH_MASK | CF_INVALID | CF_NOCACHE, 0);
    tgen_arithr(s, ARITH_CMP, hash, work);
    X1_MISS_IF(JCC_JNE);
    tcg_out_modrm_offset(s, OPC_GRP5, EXT5_JMPN_Ev, tb, offsetof(TranslationBlock, tc.ptr));
#endif
    for (unsigned i = 0; i < n; ++i)
        tcg_patch32(miss[i], s->code_ptr - (miss[i] + 4));
#undef X1_MISS_IF
    tcg_out_mov(s, TCG_TYPE_PTR, tcg_target_call_iarg_regs[0], env);
    tcg_out_call(s, (tcg_insn_unit *)x1_dispatch_miss);
    tcg_out_modrm(s, OPC_GRP5, EXT5_JMPN_Ev, TCG_REG_RAX);
}
