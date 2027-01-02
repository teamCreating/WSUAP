/* SPDX-License-Identifier: GPL-2.0-or-later
 * Forward a complete A64 vector transfer within one straight-line TB.
 * Bit 15 is private to x64 emission and removed before calling the MMU.
 */
enum { X1_Q_COPY = 1u << 15 };

static void x1_mark_copy(TCGContext *s, TCGOp *load)
{
    unsigned src = load->args[2], n = iuwp_q_count(src);
    if ((src & IUWP_Q_STORE) || !n || n > 4 || !s->iuwp_entry_poll ||
        s->native_in || s->native_out || tcg_uc_has_hookmem(s)) return;
    /* A repeated destination has last-write semantics. Do not preserve
     * both versions as independent lanes. */
    for (unsigned i = 0; i < n; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (iuwp_q_reg(src, i) == iuwp_q_reg(src, j)) return;

    for (TCGOp *p = QTAILQ_NEXT(load, link); p; p = QTAILQ_NEXT(p, link)) {
        switch (p->opc) {
        case INDEX_op_insn_start:
        case INDEX_op_mov_i64:
        case INDEX_op_movi_i64:
        case INDEX_op_add_i64:
        case INDEX_op_sub_i64:
        case INDEX_op_and_i64:
            /* Only scalar address arithmetic and writeback may intervene.
             * Labels, helper calls and all vector operations end the proof. */
            continue;
        case INDEX_op_iuwp_qmem: {
            unsigned dst = p->args[2];
            if (!(dst & IUWP_Q_STORE) || iuwp_q_count(dst) != n) return;
            for (unsigned i = 0; i < n; ++i)
                if (iuwp_q_reg(src, i) != iuwp_q_reg(dst, i)) return;
            load->args[2] |= X1_Q_COPY;
            p->args[2] |= X1_Q_COPY;
            return;
        }
        default:
            return;
        }
    }
}

/* Both operations are call-clobbering. XMM0..3 are volatile on Win64.
 * Preserve the original per-transfer TLB checks and load writebacks. */
static void x1_lane(TCGContext *s, int opc, int lane, int base, int index, int ofs)
{
    if (have_avx1)
        tcg_out_vex_modrm_sib_offset(s, opc, TCG_REG_XMM0 + lane, 0, base, index, 0, ofs);
    else
        tcg_out_modrm_sib_offset(s, opc, TCG_REG_XMM0 + lane, base, index, 0, ofs);
}

static void x1_restore_copy(TCGContext *s, unsigned desc)
{
    for (unsigned i = 0; i < iuwp_q_count(desc); ++i) {
        unsigned reg = iuwp_q_reg(desc, i);
        x1_lane(s, OPC_MOVDQU_VxWx, i, TCG_AREG0, -1,
                offsetof(CPUARMState, vfp.zregs[reg].d[0]));
    }
}
