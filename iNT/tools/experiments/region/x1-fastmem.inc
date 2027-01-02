/* SPDX-License-Identifier: GPL-2.0-or-later
 * L0 and L1 are also the normal TLB scratch registers. A miss continues
 * with the original guest operand and normal permission checks. */
static tcg_insn_unit *x1_fast_address(TCGContext *s, TCGReg addr, unsigned mask,
                                     unsigned kind)
{
    X1Window *w = &s->uc->x1_window;
    if (!w->base || w->disabled || s->native_out || s->native_in ||
        !s->iuwp_entry_poll || tcg_uc_has_hookmem(s) || s->uc->snapshot_level ||
        HOOK_EXISTS(s->uc, UC_HOOK_MEM_FETCH)) return NULL;

    TCGReg index = TCG_REG_L0, base = TCG_REG_L1;
    /* Rotate misalignment into high bits. A single unsigned bound then
     * excludes unaligned, tagged and out-of-window addresses. */
    unsigned shift = mask ? 32 - __builtin_clz(mask) : 0;
    if (shift >= X1_PAGE_SHIFT) return NULL;
    tcg_out_mov(s, TCG_TYPE_I64, index, addr);
    if (shift) tcg_out_shifti(s, SHIFT_ROR + P_REXW, index, shift);
    tcg_out_shifti(s, SHIFT_SHR + P_REXW, index, X1_PAGE_SHIFT - shift);
    tgen_arithi(s, ARITH_CMP + P_REXW, index, X1_PAGES, 1);
    tcg_out8(s, OPC_JCC_short + JCC_JAE);
    tcg_insn_unit *outside = s->code_ptr;
    tcg_out8(s, 0);
    tcg_out_movi(s, TCG_TYPE_PTR, base, (uintptr_t)w->base);
    tcg_out_modrm_sib_offset(s, 0x80, ARITH_CMP, base, index, 0, -X1_PAGES);
    tcg_out8(s, 1); /* CMP byte [base + page - X1_PAGES], 1 */
    tcg_out8(s, OPC_JCC_short + JCC_JNE);
    tcg_insn_unit *cold = s->code_ptr;
    tcg_out8(s, 0);
    x1_metric(s, X1_M_load_fast + kind, 1);
    tcg_out8(s, OPC_JMP_long);
    tcg_insn_unit *done = s->code_ptr;
    tcg_out32(s, 0);
    *cold = s->code_ptr - cold - 1;
    *outside = s->code_ptr - outside - 1;
    return done;
}

/* Keep the hot TLB hit byte-for-byte intact. A conflict miss can still
 * use an already validated window page without evicting another hot slot.
 * Resume at the original memory instruction, with no second budget charge. */
static void x1_cold_address(TCGContext *s, TCGLabelQemuLdst *l, unsigned kind)
{
    if (s->uc->x1_window_first) return;
    /* Q transfers share a single helper ABI, so both directions have
     * is_ld set. The descriptor preserves the actual direction. */
    if (l->iuwp_qmem & IUWP_Q_STORE) kind = 1;
    tcg_insn_unit *hit = x1_fast_address(s, l->addrlo_reg, l->x1_span_mask, kind);
    if (hit) tcg_patch32(hit, l->x1_resume - hit - 4);
}
