/*
 * An ARMv5TE interpreter, for the game's hand-written ARM code that has no
 * C counterpart (the MobiClip decoder, movie.c).
 *
 * It runs ARM-state code from host memory, with host pointers as addresses:
 * the shell is a 32-bit process, so every pointer the game's C code passes
 * is a 32-bit address the interpreted code can use as is, and the code is
 * the overlay image the game loaded from the ROM (kh_ds_space). The routines
 * it runs are self-contained: no calls out, no system registers, no Thumb.
 *
 * Covered: data processing with every shifter form and the flags, MUL, MLA
 * and the long multiplies, SMULxy / SMLAxy / SMULWy / SMLAWy, QADD family,
 * CLZ, single and halfword / signed transfers (LDRD / STRD included),
 * LDM / STM, B, BL, BX, BLX (register), PLD (ignored). Anything else stops
 * with a report.
 */
#include "host.h"

#define RETURN_MAGIC 0xFFFFFFF0u

typedef struct {
    kh_u32 r[16];
    int n, z, c, v;
} Arm;

static kh_u32 stack_area[64 * 1024 / 4];

static kh_u32 ror32(kh_u32 v, unsigned s)
{
    s &= 31;
    return s ? (v >> s) | (v << (32 - s)) : v;
}

static __attribute__((noreturn)) void undefined(Arm *a, kh_u32 at, kh_u32 op)
{
    kh_fatal("ARM interpreter: unsupported instruction %08x at %08x (lr %08x)", op, at, a->r[14]);
}

/* Operand 2 of a data-processing instruction; *carry gets the shifter's carry. */
static kh_u32 shifter(Arm *a, kh_u32 op, int *carry)
{
    if (op & (1u << 25)) {
        unsigned rot = (op >> 7) & 0x1E;
        kh_u32 v = ror32(op & 0xFF, rot);
        *carry = rot ? (int)(v >> 31) : a->c;
        return v;
    }
    kh_u32 v = a->r[op & 15];
    unsigned type = (op >> 5) & 3;
    unsigned amount;
    if (op & 0x10) { /* shift by register */
        if ((op & 15) == 15)
            v += 4;
        amount = a->r[(op >> 8) & 15] & 0xFF;
        if (amount == 0) {
            *carry = a->c;
            return v;
        }
        switch (type) {
        case 0:
            if (amount < 32) {
                *carry = (int)((v >> (32 - amount)) & 1);
                return v << amount;
            }
            *carry = amount == 32 ? (int)(v & 1) : 0;
            return 0;
        case 1:
            if (amount < 32) {
                *carry = (int)((v >> (amount - 1)) & 1);
                return v >> amount;
            }
            *carry = amount == 32 ? (int)(v >> 31) : 0;
            return 0;
        case 2:
            if (amount < 32) {
                *carry = (int)((v >> (amount - 1)) & 1);
                return (kh_u32)((kh_s32)v >> amount);
            }
            *carry = (int)(v >> 31);
            return (kh_u32)((kh_s32)v >> 31);
        default:
            if ((amount & 31) == 0) {
                *carry = (int)(v >> 31);
                return v;
            }
            v = ror32(v, amount);
            *carry = (int)(v >> 31);
            return v;
        }
    }
    amount = (op >> 7) & 31;
    switch (type) {
    case 0:
        if (amount == 0) {
            *carry = a->c;
            return v;
        }
        *carry = (int)((v >> (32 - amount)) & 1);
        return v << amount;
    case 1:
        if (amount == 0) {
            *carry = (int)(v >> 31);
            return 0;
        }
        *carry = (int)((v >> (amount - 1)) & 1);
        return v >> amount;
    case 2:
        if (amount == 0) {
            *carry = (int)(v >> 31);
            return (kh_u32)((kh_s32)v >> 31);
        }
        *carry = (int)((v >> (amount - 1)) & 1);
        return (kh_u32)((kh_s32)v >> amount);
    default:
        if (amount == 0) { /* RRX */
            *carry = (int)(v & 1);
            return (kh_u32)a->c << 31 | v >> 1;
        }
        *carry = (int)((v >> (amount - 1)) & 1);
        return ror32(v, amount);
    }
}

static int condition(const Arm *a, unsigned cond)
{
    switch (cond) {
    case 0: return a->z;
    case 1: return !a->z;
    case 2: return a->c;
    case 3: return !a->c;
    case 4: return a->n;
    case 5: return !a->n;
    case 6: return a->v;
    case 7: return !a->v;
    case 8: return a->c && !a->z;
    case 9: return !a->c || a->z;
    case 10: return a->n == a->v;
    case 11: return a->n != a->v;
    case 12: return !a->z && a->n == a->v;
    case 13: return a->z || a->n != a->v;
    default: return 1;
    }
}

static void set_nz(Arm *a, kh_u32 v)
{
    a->n = (int)(v >> 31);
    a->z = v == 0;
}

static kh_u32 add_flags(Arm *a, kh_u32 x, kh_u32 y, int carry_in, int s)
{
    kh_u64 wide = (kh_u64)x + y + (kh_u32)carry_in;
    kh_u32 r = (kh_u32)wide;
    if (s) {
        set_nz(a, r);
        a->c = (int)(wide >> 32);
        a->v = (int)((~(x ^ y) & (x ^ r)) >> 31);
    }
    return r;
}

static kh_s32 saturate(kh_s64 v)
{
    if (v > 0x7FFFFFFF)
        return 0x7FFFFFFF;
    if (v < -0x7FFFFFFFLL - 1)
        return (kh_s32)0x80000000u;
    return (kh_s32)v;
}

#define RD8(p) (*(volatile kh_u8 *)(unsigned long)(p))
#define RD16(p) (*(volatile kh_u16 *)(unsigned long)(p))
#define RD32(p) (*(volatile kh_u32 *)(unsigned long)(p))

static kh_u32 load32(kh_u32 addr)
{
    /* An unaligned word load rotates on ARMv5. */
    kh_u32 v = RD32(addr & ~3u);
    return ror32(v, (addr & 3) * 8);
}

static void run(Arm *a, kh_u32 pc)
{
    for (;;) {
        if (pc == RETURN_MAGIC)
            return;
        kh_u32 op = RD32(pc);
        kh_u32 next = pc + 4;
        a->r[15] = pc + 8;
        unsigned cond = op >> 28;
        if (cond == 15) {
            if ((op & 0x0D70F000u) == 0x0550F000u) { /* PLD */
                pc = next;
                continue;
            }
            undefined(a, pc, op);
        }
        if (!condition(a, cond)) {
            pc = next;
            continue;
        }
        switch ((op >> 25) & 7) {
        case 0:
        case 1: {
            if ((op & 0x0E000090u) == 0x00000090u) {
                /* multiplies, halfword and signed transfers */
                unsigned sh = (op >> 5) & 3;
                if (sh == 0) {
                    if ((op & 0x0F800000u) == 0) { /* MUL, MLA */
                        unsigned rd = (op >> 16) & 15;
                        kh_u32 r = a->r[op & 15] * a->r[(op >> 8) & 15];
                        if (op & (1u << 21))
                            r += a->r[(op >> 12) & 15];
                        a->r[rd] = r;
                        if (op & (1u << 20))
                            set_nz(a, r);
                    } else if ((op & 0x0F800000u) == 0x00800000u) { /* long multiplies */
                        unsigned hi = (op >> 16) & 15, lo = (op >> 12) & 15;
                        kh_u64 r;
                        if (op & (1u << 22))
                            r = (kh_u64)((kh_s64)(kh_s32)a->r[op & 15] * (kh_s32)a->r[(op >> 8) & 15]);
                        else
                            r = (kh_u64)a->r[op & 15] * a->r[(op >> 8) & 15];
                        if (op & (1u << 21))
                            r += (kh_u64)a->r[hi] << 32 | a->r[lo];
                        a->r[lo] = (kh_u32)r;
                        a->r[hi] = (kh_u32)(r >> 32);
                        if (op & (1u << 20)) {
                            a->n = (int)(r >> 63);
                            a->z = r == 0;
                        }
                    } else {
                        undefined(a, pc, op); /* SWP */
                    }
                    break;
                }
                int p = (op >> 24) & 1, u = (op >> 23) & 1, w = (op >> 21) & 1, l = (op >> 20) & 1;
                unsigned rn = (op >> 16) & 15, rd = (op >> 12) & 15;
                kh_u32 offset = (op & (1u << 22)) ? ((op >> 4) & 0xF0) | (op & 15) : a->r[op & 15];
                kh_u32 base = a->r[rn];
                kh_u32 addr = p ? (u ? base + offset : base - offset) : base;
                if (l) {
                    kh_u32 v;
                    if (sh == 1)
                        v = RD16(addr & ~1u);
                    else if (sh == 2)
                        v = (kh_u32)(kh_s32)(kh_s8)RD8(addr);
                    else
                        v = (kh_u32)(kh_s32)(kh_s16)RD16(addr & ~1u);
                    if (!p || w)
                        a->r[rn] = u ? base + offset : base - offset;
                    a->r[rd] = v;
                    if (rd == 15)
                        next = v & ~1u;
                } else if (sh == 1) {
                    *(volatile kh_u16 *)(unsigned long)(addr & ~1u) = (kh_u16)a->r[rd];
                    if (!p || w)
                        a->r[rn] = u ? base + offset : base - offset;
                } else { /* LDRD (sh 2), STRD (sh 3) */
                    if (sh == 2) {
                        a->r[rd] = RD32(addr & ~3u);
                        a->r[rd + 1] = RD32((addr & ~3u) + 4);
                    } else {
                        RD32(addr & ~3u) = a->r[rd];
                        RD32((addr & ~3u) + 4) = a->r[rd + 1];
                    }
                    if (!p || w)
                        a->r[rn] = u ? base + offset : base - offset;
                }
                break;
            }
            if ((op & 0x0F900000u) == 0x01000000u) {
                /* miscellaneous: BX, BLX, CLZ, saturating and halfword multiplies */
                if ((op & 0x0FFFFFF0u) == 0x012FFF10u) { /* BX */
                    next = a->r[op & 15];
                    if (next & 1)
                        undefined(a, pc, op);
                } else if ((op & 0x0FFFFFF0u) == 0x012FFF30u) { /* BLX register */
                    kh_u32 target = a->r[op & 15];
                    a->r[14] = next;
                    next = target;
                } else if ((op & 0x0FFF0FF0u) == 0x016F0F10u) { /* CLZ */
                    kh_u32 v = a->r[op & 15];
                    a->r[(op >> 12) & 15] = v ? (kh_u32)__builtin_clz(v) : 32;
                } else if ((op & 0x0F9000F0u) == 0x01000050u) { /* QADD, QSUB, QDADD, QDSUB */
                    kh_s64 x = (kh_s32)a->r[op & 15], y = (kh_s32)a->r[(op >> 16) & 15];
                    unsigned kind = (op >> 21) & 3;
                    if (kind & 2)
                        y = saturate(y * 2);
                    a->r[(op >> 12) & 15] = (kh_u32)saturate(kind & 1 ? x - y : x + y);
                } else if ((op & 0x0F900090u) == 0x01000080u) { /* SMLAxy, SMLAWy, SMULWy, SMLALxy, SMULxy */
                    unsigned kind = (op >> 21) & 3;
                    kh_s32 rm = (kh_s32)a->r[op & 15], rs = (kh_s32)a->r[(op >> 8) & 15];
                    kh_s32 y = (kh_s16)(op & (1u << 6) ? rs >> 16 : rs);
                    kh_s32 x = (kh_s16)(op & (1u << 5) ? rm >> 16 : rm);
                    unsigned rd = (op >> 16) & 15, rn = (op >> 12) & 15;
                    if (kind == 0)
                        a->r[rd] = (kh_u32)(x * y) + a->r[rn];
                    else if (kind == 1) {
                        kh_u32 r = (kh_u32)(((kh_s64)rm * y) >> 16);
                        if (!(op & (1u << 5)))
                            r += a->r[rn];
                        a->r[rd] = r;
                    } else if (kind == 2) {
                        kh_s64 acc = (kh_s64)((kh_u64)a->r[rd] << 32 | a->r[rn]) + (kh_s64)x * y;
                        a->r[rn] = (kh_u32)acc;
                        a->r[rd] = (kh_u32)((kh_u64)acc >> 32);
                    } else
                        a->r[rd] = (kh_u32)(x * y);
                } else {
                    undefined(a, pc, op); /* MRS, MSR */
                }
                break;
            }
            /* data processing */
            int carry;
            kh_u32 op2 = shifter(a, op, &carry);
            unsigned rn = (op >> 16) & 15, rd = (op >> 12) & 15, opc = (op >> 21) & 15;
            int s = (op >> 20) & 1;
            kh_u32 x = a->r[rn];
            if (rn == 15 && !(op & (1u << 25)) && (op & 0x10))
                x += 4;
            kh_u32 r;
            switch (opc) {
            case 0: r = x & op2; break;
            case 1: r = x ^ op2; break;
            case 2: r = add_flags(a, x, ~op2, 1, s); break;
            case 3: r = add_flags(a, op2, ~x, 1, s); break;
            case 4: r = add_flags(a, x, op2, 0, s); break;
            case 5: r = add_flags(a, x, op2, a->c, s); break;
            case 6: r = add_flags(a, x, ~op2, a->c, s); break;
            case 7: r = add_flags(a, op2, ~x, a->c, s); break;
            case 8: r = x & op2; break;
            case 9: r = x ^ op2; break;
            case 10: r = add_flags(a, x, ~op2, 1, 1); break;
            case 11: r = add_flags(a, x, op2, 0, 1); break;
            case 12: r = x | op2; break;
            case 13: r = op2; break;
            case 14: r = x & ~op2; break;
            default: r = ~op2; break;
            }
            if (s && (opc < 2 || (opc >= 8 && opc <= 9) || opc >= 12)) {
                set_nz(a, r);
                a->c = carry;
            }
            if (opc < 8 || opc >= 12) {
                if (rd == 15) {
                    if (s)
                        undefined(a, pc, op); /* would restore the CPSR */
                    next = r;
                } else
                    a->r[rd] = r;
            }
            break;
        }
        case 2:
        case 3: { /* LDR, STR, LDRB, STRB */
            if ((op & (1u << 25)) && (op & 0x10))
                undefined(a, pc, op);
            int p = (op >> 24) & 1, u = (op >> 23) & 1, b = (op >> 22) & 1, w = (op >> 21) & 1,
                l = (op >> 20) & 1;
            unsigned rn = (op >> 16) & 15, rd = (op >> 12) & 15;
            kh_u32 offset;
            if (op & (1u << 25)) {
                int carry;
                offset = shifter(a, op & ~(1u << 25) & ~0x10u, &carry);
            } else
                offset = op & 0xFFF;
            kh_u32 base = a->r[rn];
            kh_u32 addr = p ? (u ? base + offset : base - offset) : base;
            if (l) {
                kh_u32 v = b ? RD8(addr) : load32(addr);
                if (!p || w)
                    a->r[rn] = u ? base + offset : base - offset;
                if (rd == 15)
                    next = v & ~1u;
                else
                    a->r[rd] = v;
            } else {
                kh_u32 v = rd == 15 ? pc + 12 : a->r[rd];
                if (b)
                    *(volatile kh_u8 *)(unsigned long)addr = (kh_u8)v;
                else
                    RD32(addr & ~3u) = v;
                if (!p || w)
                    a->r[rn] = u ? base + offset : base - offset;
            }
            break;
        }
        case 4: { /* LDM, STM */
            int p = (op >> 24) & 1, u = (op >> 23) & 1, w = (op >> 21) & 1, l = (op >> 20) & 1;
            unsigned rn = (op >> 16) & 15;
            kh_u32 list = op & 0xFFFF;
            if (op & (1u << 22))
                undefined(a, pc, op); /* user bank / SPSR */
            int count = __builtin_popcount(list);
            kh_u32 base = a->r[rn];
            kh_u32 start = u ? base + (p ? 4 : 0) : base - 4 * (kh_u32)count + (p ? 0 : 4);
            kh_u32 end = u ? base + 4 * (kh_u32)count : base - 4 * (kh_u32)count;
            kh_u32 addr = start & ~3u;
            if (l) {
                if (w)
                    a->r[rn] = end;
                for (int i = 0; i < 16; i++)
                    if (list >> i & 1) {
                        kh_u32 v = RD32(addr);
                        addr += 4;
                        if (i == 15)
                            next = v & ~1u;
                        else
                            a->r[i] = v;
                    }
            } else {
                for (int i = 0; i < 16; i++)
                    if (list >> i & 1) {
                        RD32(addr) = i == 15 ? pc + 12 : a->r[i];
                        addr += 4;
                    }
                if (w)
                    a->r[rn] = end;
            }
            break;
        }
        case 5: { /* B, BL */
            kh_u32 offset = (kh_u32)((kh_s32)(op << 8) >> 6);
            if (op & (1u << 24))
                a->r[14] = next;
            next = pc + 8 + offset;
            break;
        }
        default:
            undefined(a, pc, op);
        }
        pc = next;
    }
}

/* Call ARM code at `entry` (a host address) with up to four arguments;
   returns r0. */
kh_u32 kh_arm_call(kh_u32 entry, kh_u32 a0, kh_u32 a1, kh_u32 a2, kh_u32 a3)
{
    static int depth;
    Arm a;
    kh_memset(&a, 0, sizeof a);
    if (depth++)
        kh_fatal("ARM interpreter: nested call to %08x", entry);
    a.r[0] = a0;
    a.r[1] = a1;
    a.r[2] = a2;
    a.r[3] = a3;
    a.r[13] = (kh_u32)(unsigned long)(stack_area + sizeof stack_area / sizeof stack_area[0]);
    a.r[14] = RETURN_MAGIC;
    run(&a, entry);
    depth--;
    return a.r[0];
}
