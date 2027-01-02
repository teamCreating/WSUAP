/* SPDX-License-Identifier: GPL-2.0-or-later
 * Emitted counters live in the per-CPU negative area. Count a site when
 * executed, never when translated. Do not persist instrumented code. */
static void x1_metric(TCGContext *s, unsigned metric, int increment)
{
    if (!s->uc->x1_profile || s->native_out || s->native_in || !s->iuwp_entry_poll)
        return;
    intptr_t off = (intptr_t)offsetof(ArchCPU, neg.x1_flow) -
                   (intptr_t)offsetof(ArchCPU, env) + metric * 8;
    bool small = increment >= -128 && increment <= 127;
    tcg_out_modrm_offset(s, (small ? OPC_ARITH_EvIb : OPC_ARITH_EvIz) | P_REXW,
                         ARITH_ADD, TCG_AREG0, off);
    if (small) tcg_out8(s, increment);
    else tcg_out32(s, increment);
}

static void x1_gpr_access(TCGContext *s, int base, intptr_t disp, unsigned metric)
{
    if (s->uc->x1_profile && s->iuwp_entry_poll && !s->native_out && !s->native_in &&
        base == TCG_AREG0 && (uintptr_t)(disp - offsetof(CPUARMState, xregs)) < 32 * 8) {
        /* A reload or spill can separate a compare from its consumer. */
        tcg_out8(s, 0x9c);
        x1_metric(s, metric, 1);
        tcg_out8(s, 0x9d);
    }
}
