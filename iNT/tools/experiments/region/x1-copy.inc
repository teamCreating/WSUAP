/* SPDX-License-Identifier: GPL-2.0-or-later
 * Forward complete A64 vector transfers within one straight-line TB.
 * The low 15 bits are the original A64 transfer descriptor. The private
 * upper bits name the first host lane, the lanes still live after this
 * instruction and their guest registers for recovery on a slow access. */
enum {
    X1_Q_COPY = 1u << 15, X1_Q_BASE = 16, X1_Q_LIVE = 18,
    X1_Q_WIDE = 1u << 22, X1_Q_REGS = 23,
    X1_Q_LANES = 4
};

static void x1_mark_copy(TCGContext *s, TCGOp *load)
{
    unsigned src = load->args[2], n = iuwp_q_count(src);
    if ((src & (IUWP_Q_STORE | X1_Q_COPY)) || !n || n > X1_Q_LANES ||
        !s->iuwp_entry_poll || s->native_in || s->native_out || tcg_uc_has_hookmem(s))
        return;

    /* Recognise a run of independent loads followed by their matching
     * stores. Preserve the original transfer order and address checks.
     * Do not mark a partial run when one of the consumers is missing. */
    TCGOp *ops[2 * X1_Q_LANES];
    unsigned base[2 * X1_Q_LANES], lanes = 0, count = 0, pending = 0;
    uint32_t seen = 0;
    uint64_t regs = 0;
    bool storing = false;
    for (TCGOp *p = load; p; p = QTAILQ_NEXT(p, link)) {
        switch (p->opc) {
        case INDEX_op_insn_start:
        case INDEX_op_mov_i64:
        case INDEX_op_movi_i64:
        case INDEX_op_add_i64:
        case INDEX_op_sub_i64:
        case INDEX_op_and_i64:
            continue;
        case INDEX_op_iuwp_qmem:
            break;
        default:
            return; /* Includes labels, calls and intervening vector ops. */
        }

        unsigned d = p->args[2];
        if ((d & X1_Q_COPY) || iuwp_q_count(d) != n) return;
        unsigned first = lanes;
        if (!(d & IUWP_Q_STORE)) {
            if (storing || lanes + n > X1_Q_LANES) return;
            for (unsigned i = 0; i < n; ++i) {
                unsigned reg = iuwp_q_reg(d, i);
                if (seen & (1u << reg)) return;
                seen |= 1u << reg;
                regs |= (uint64_t)reg << (X1_Q_REGS + 5 * lanes);
                ++lanes;
            }
            pending |= 1u << first;
        } else {
            storing = true;
            for (first = 0; first < lanes; first += n) {
                if (!(pending & (1u << first))) continue;
                unsigned i = 0;
                while (i < n && iuwp_q_reg(d, i) ==
                       ((regs >> (X1_Q_REGS + 5 * (first + i))) & 31)) ++i;
                if (i == n) break;
            }
            if (first == lanes) return;
            pending &= ~(1u << first);
        }
        base[count] = first;
        ops[count++] = p;
        if (pending) continue;

        /* One matched 32-byte pair can stay in a single YMM. Keep
         * independent pairs in XMM lanes to avoid repeated extracts. */
        if (have_avx2 && n == 2 && count == 2) regs |= X1_Q_WIDE;
        unsigned live = 0;
        for (unsigned k = 0; k < count; ++k) {
            /* Each lane is loaded once and consumed once. */
            live ^= ((1u << n) - 1) << base[k];
            ops[k]->args[2] |= regs | (live << X1_Q_LIVE) |
                               (base[k] << X1_Q_BASE) | X1_Q_COPY;
        }
        return;
    }
}

/* XMM0..3 and their upper halves are volatile on Win64. */
static void x1_lane(TCGContext *s, int opc, int lane, int base, int index, int ofs)
{
    if (have_avx1)
        tcg_out_vex_modrm_sib_offset(s, opc, TCG_REG_XMM0 + lane, 0, base, index, 0, ofs);
    else
        tcg_out_modrm_sib_offset(s, opc, TCG_REG_XMM0 + lane, base, index, 0, ofs);
}

static int x1_q_offset(uint64_t d, unsigned lane)
{
    unsigned reg = (d >> (X1_Q_REGS + 5 * lane)) & 31;
    return offsetof(CPUARMState, vfp.zregs[reg].d[0]);
}

static bool x1_wide_copy(uint64_t d)
{
    return (d & X1_Q_WIDE) != 0;
}

/* Guest Q slots are separate 128-bit portions of larger Z registers.
 * Only memory operands are contiguous. Never overwrite adjacent Z state. */
enum {
    X1_VINSERTI128 = 0x38 | P_EXT3A | P_DATA16 | P_VEXL,
    X1_VEXTRACTI128 = 0x39 | P_EXT3A | P_DATA16 | P_VEXL
};

static void x1_emit_copy(TCGContext *s, uint64_t d, TCGReg addr)
{
    unsigned first = (d >> X1_Q_BASE) & 3, n = iuwp_q_count(d);
    bool wide = x1_wide_copy(d);
    for (unsigned i = 0; i < n; i += wide ? 2 : 1) {
        unsigned lane = first + i;
        int width = wide ? P_VEXL : 0;
        if (d & IUWP_Q_STORE) {
            x1_lane(s, OPC_MOVDQU_WxVx | width, lane, TCG_REG_L1, addr, i * 16);
        } else {
            x1_lane(s, OPC_MOVDQU_VxWx | width, lane, TCG_REG_L1, addr, i * 16);
            x1_lane(s, OPC_MOVDQU_WxVx, lane, TCG_AREG0, -1, x1_q_offset(d, lane));
            if (wide) {
                tcg_out_vex_modrm_offset(s, X1_VEXTRACTI128, TCG_REG_XMM0 + lane,
                                         0, TCG_AREG0, x1_q_offset(d, lane + 1));
                tcg_out8(s, 1);
            }
        }
    }
}

static void x1_restore_copy(TCGContext *s, uint64_t d)
{
    /* A load or a store helper can clobber ALL forwarded registers.
     * Reload only those that still have a consumer after the call. */
    bool wide = x1_wide_copy(d);
    unsigned live = (d >> X1_Q_LIVE) & 15;
    for (unsigned i = 0; i < X1_Q_LANES; i += wide ? 2 : 1) {
        if (!(live & (1u << i))) continue;
        x1_lane(s, OPC_MOVDQU_VxWx, i, TCG_AREG0, -1, x1_q_offset(d, i));
        if (wide) {
            tcg_out_vex_modrm_offset(s, X1_VINSERTI128, TCG_REG_XMM0 + i,
                                     TCG_REG_XMM0 + i, TCG_AREG0, x1_q_offset(d, i + 1));
            tcg_out8(s, 1);
        }
    }
}
