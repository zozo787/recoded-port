/*
 * The nine VRAM banks (A-I) and where VRAMCNT maps them.
 *
 * A bank the CPU can reach (LCDC, BG, OBJ) lives at that address in
 * kh_ds_space, where the game reads and writes it; the others, given to the 3D
 * engine (texture images and palettes) or to extended palettes, have no CPU
 * address and wait in `storage`, where the renderers read them by slot
 * (kh_vram_slot). When VRAMCNT changes, the banks that move are copied; an
 * address no bank covers reads as zero.
 *
 * VRAMCNT_A-G (0x04000240-0x04000246) and VRAMCNT_H-I (0x04000248-0x04000249)
 * are written through the trapped I/O page; io.c calls kh_vram_remap().
 */
#include "host.h"

enum { A, B, C, D, E, F, G, H, I, BANKS };

static const kh_u32 bank_size[BANKS] = {
    0x20000, 0x20000, 0x20000, 0x20000, 0x10000, 0x4000, 0x4000, 0x8000, 0x4000,
};
static const kh_u32 lcdc[BANKS] = {
    0x06800000, 0x06820000, 0x06840000, 0x06860000, 0x06880000,
    0x06890000, 0x06894000, 0x06898000, 0x068A0000,
};
static const kh_u16 cnt_reg[BANKS] = {0x240, 0x241, 0x242, 0x243, 0x244, 0x245, 0x246, 0x248, 0x249};

#define VRAM 0x06000000u
#define VRAM_SIZE 0x00A00000u
#define PIECE 0x4000u /* the smallest bank: what two banks can share of the addresses */

static kh_u8 storage[0xA4000] __attribute__((aligned(16))); /* every bank, one after the other */
static kh_u32 bank_offset[BANKS];
static kh_u32 mapped_at[BANKS];         /* DS address each bank is at, 0 if none */
static kh_u8 owner[VRAM_SIZE / PIECE];  /* bank + 1 seen at each piece of the addresses */
static int overlap;                     /* two banks were given the same addresses: the last one is seen */
static kh_u8 slot_bank[5][8];           /* kind -> slot -> bank + 1 */

/* Counts the times a bank was given back to the 3D engine: only then can its
   textures have changed, since the CPU has to take the bank to write to it. */
static volatile kh_u32 texture_loads;

kh_u32 kh_vram_texture_loads(void)
{
    return texture_loads;
}

void kh_vram_init(void)
{
    kh_u32 total = 0;
    for (int b = 0; b < BANKS; b++) {
        bank_offset[b] = total;
        total += bank_size[b];
    }
}

/* What is seen of a bank at its addresses goes back to its storage. */
static void keep(int bank)
{
    for (kh_u32 at = 0; at < bank_size[bank]; at += PIECE)
        if (owner[(mapped_at[bank] - VRAM + at) / PIECE] == bank + 1)
            kh_memcpy(storage + bank_offset[bank] + at, (void *)KH_HW(mapped_at[bank] + at), PIECE);
}

const kh_u8 *kh_vram_bank(int bank)
{
    if (!mapped_at[bank])
        return storage + bank_offset[bank];
    if (!overlap)
        return (const kh_u8 *)KH_HW(mapped_at[bank]);
    keep(bank);
    return storage + bank_offset[bank];
}

/* Whether memory is still as in its copy, which is brought up to date. Both are
   aligned to 8 bytes, as is the size. */
int kh_kept(void *copy, const void *from, kh_u32 size)
{
    kh_u64 *kept = copy;
    const kh_u64 *now = from;
    int same = 1;
    for (kh_u32 i = 0; i < size / 8; i += 32) {
        kh_u64 other = 0;
        for (kh_u32 k = i; k < i + 32 && k < size / 8; k++)
            other |= kept[k] ^ now[k];
        if (!other)
            continue;
        same = 0;
        for (kh_u32 k = i; k < i + 32 && k < size / 8; k++)
            kept[k] = now[k];
    }
    return same;
}

/* The same for a part of VRAM; where there is no bank it reads as zero, which
   takes no look. The copy is all zero at first. */
int kh_vram_kept(kh_u32 address, kh_u32 size, kh_u8 *copy)
{
    static kh_u8 looked_at[VRAM_SIZE / PIECE];
    int same = 1;
    for (kh_u32 at = 0; at < size; at += PIECE) {
        kh_u32 piece = (address - VRAM + at) / PIECE;
        if (owner[piece] || looked_at[piece])
            same &= kh_kept(copy + at, (const void *)KH_HW(address + at), PIECE);
        looked_at[piece] = owner[piece];
    }
    return same;
}

const kh_u8 *kh_vram_slot(int kind, int slot)
{
    if (slot < 0 || slot >= 8 || !slot_bank[kind][slot])
        return 0;
    /* Bank F/G slots are 16 KB; the slot index already names which. */
    return storage + bank_offset[slot_bank[kind][slot] - 1];
}

static void leave(int bank)
{
    keep(bank);
    for (kh_u32 at = 0; at < bank_size[bank]; at += PIECE) {
        kh_u8 *seen = &owner[(mapped_at[bank] - VRAM + at) / PIECE];
        if (*seen == bank + 1) {
            kh_memset((void *)KH_HW(mapped_at[bank] + at), 0, PIECE);
            *seen = 0;
        }
    }
    mapped_at[bank] = 0;
}

static void arrive(int bank, kh_u32 address)
{
    kh_memcpy((void *)KH_HW(address), storage + bank_offset[bank], bank_size[bank]);
    kh_memset(owner + (address - VRAM) / PIECE, bank + 1, bank_size[bank] / PIECE);
    mapped_at[bank] = address;
}

static int share_addresses(const kh_u32 *at)
{
    for (int b = 0; b < BANKS; b++)
        for (int c = 0; c < b; c++)
            if (at[b] && at[c] && at[b] < at[c] + bank_size[c] && at[c] < at[b] + bank_size[b])
                return 1;
    return 0;
}

/* Every bank to its new address, 0 for none. */
static void move_banks(const kh_u32 *to)
{
    int all = overlap; /* then what each one shows depends on the others */
    overlap = share_addresses(to);
    all |= overlap;
    for (int b = 0; b < BANKS; b++)
        if (mapped_at[b] && (all || mapped_at[b] != to[b]))
            leave(b);
    for (int b = 0; b < BANKS; b++)
        if (to[b] && !mapped_at[b])
            arrive(b, to[b]);
}

void kh_vram_remap(void)
{
    kh_u32 to[BANKS];
    kh_memset(to, 0, sizeof to);
    kh_u8 before[2][8];
    kh_memcpy(before, slot_bank, sizeof before);
    kh_memset(slot_bank, 0, sizeof slot_bank);
    for (int b = 0; b < BANKS; b++) {
        kh_u8 cnt = KH_REG8(KH_IO_PAGE + cnt_reg[b]);
        if (!(cnt & 0x80))
            continue;
        int mst = cnt & 7, ofs = (cnt >> 3) & 3;
        kh_u8 id = (kh_u8)(b + 1);
        switch (b) {
        case A: case B: case C: case D:
            if (mst == 0)
                to[b] = lcdc[b];
            else if (mst == 1)
                to[b] = 0x06000000 + 0x20000u * (kh_u32)ofs;
            else if (mst == 2 && b <= B)
                to[b] = 0x06400000 + 0x20000u * (kh_u32)(ofs & 1);
            else if (mst == 3)
                slot_bank[KH_TEX_IMAGE][ofs] = id;
            else if (mst == 4 && b == C)
                to[b] = 0x06200000;
            else if (mst == 4 && b == D)
                to[b] = 0x06600000;
            break;
        case E:
            if (mst == 0)
                to[b] = lcdc[b];
            else if (mst == 1)
                to[b] = 0x06000000;
            else if (mst == 2)
                to[b] = 0x06400000;
            else if (mst == 3) /* texture palette slots 0-3 (16 KB each) */
                for (int s = 0; s < 4; s++)
                    slot_bank[KH_TEX_PALETTE][s] = id; /* offset by slot below */
            else if (mst == 4)
                for (int s = 0; s < 4; s++)
                    slot_bank[KH_BG_EXT_MAIN][s] = id;
            break;
        case F: case G: {
            kh_u32 off = 0x4000u * (kh_u32)(ofs & 1) + 0x10000u * (kh_u32)(ofs >> 1);
            if (mst == 0)
                to[b] = lcdc[b];
            else if (mst == 1)
                to[b] = 0x06000000 + off;
            else if (mst == 2)
                to[b] = 0x06400000 + off;
            else if (mst == 3)
                slot_bank[KH_TEX_PALETTE][(ofs & 1) + (ofs >> 1) * 4] = id;
            else if (mst == 4)
                slot_bank[KH_BG_EXT_MAIN][(ofs & 1) * 2] = slot_bank[KH_BG_EXT_MAIN][(ofs & 1) * 2 + 1] = id;
            else if (mst == 5)
                slot_bank[KH_OBJ_EXT][0] = id;
            break;
        }
        case H:
            if (mst == 0)
                to[b] = lcdc[b];
            else if (mst == 1)
                to[b] = 0x06200000;
            else if (mst == 2)
                for (int s = 0; s < 4; s++)
                    slot_bank[KH_BG_EXT_SUB][s] = id;
            break;
        case I:
            if (mst == 0)
                to[b] = lcdc[b];
            else if (mst == 1)
                to[b] = 0x06208000;
            else if (mst == 2)
                to[b] = 0x06600000;
            else if (mst == 3)
                slot_bank[KH_OBJ_EXT][1] = id;
            break;
        }
    }
    move_banks(to);
    for (int i = 0; i < 16; i++)
        if (slot_bank[i / 8][i % 8] && !before[i / 8][i % 8]) {
            texture_loads++;
            break;
        }
    if (kh_trace("vram")) {
        kh_log("[vram]");
        for (int b = 0; b < BANKS; b++)
            kh_log(" %c=%02x", 'A' + b, KH_REG8(KH_IO_PAGE + cnt_reg[b]));
        kh_log("\n");
    }
}

/* A palette slot: texture palette slots are 16 KB (bank E holds four),
   extended BG palette slots 8 KB (E and H four, F and G two), the extended
   OBJ palette 8 KB at the start of its bank. */
const kh_u8 *kh_vram_palette_slot(int kind, int slot)
{
    const kh_u8 *base = kh_vram_slot(kind, slot);
    if (!base)
        return 0;
    int bank = 0;
    while (bank < BANKS - 1 && storage + bank_offset[bank] != base)
        bank++;
    if (kind == KH_TEX_PALETTE)
        return bank == E ? base + 0x4000u * (kh_u32)(slot & 3) : base;
    if (kind == KH_BG_EXT_MAIN || kind == KH_BG_EXT_SUB)
        return base + 0x2000u * (kh_u32)(bank == F || bank == G ? slot & 1 : slot & 3);
    return base;
}
