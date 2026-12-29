/*
 * The two 2D engines, drawn from the game's display registers, VRAM, palettes
 * and OAM as they stand when the LCD starts a frame (line 0, after the
 * game's VBlank work).
 *
 * The engines read BG and OBJ data where vram.c maps the banks (main BG
 * 0x06000000, sub BG 0x06200000, main OBJ 0x06400000, sub OBJ 0x06600000) and
 * extended palettes from the banks that hold them.
 *
 * The 3D layer (main BG0 with DISPCNT bit 3) comes from gx3d.c.
 *
 * Frames are written as PNG files when KH_SHOT_EVERY=n is set: every nth
 * frame, into KH_SHOT_DIR (default "."), as shot_NNNNNN.png, top screen
 * above bottom screen, from frame KH_SHOT_FROM on. KH_EXIT_FRAME=n ends the
 * program after frame n.
 */
#include "host.h"
#include "raster.h"
#include "crisp.h"

#define W 256
#define H 192

typedef struct {
    int main;
    kh_u32 io, bg_vram, obj_vram, pal, oam;
} Engine;

static const Engine engines[2] = {
    {1, 0x04000000, 0x06000000, 0x06400000, 0x05000000, 0x07000000},
    {0, 0x04001000, 0x06200000, 0x06600000, 0x05000400, 0x07000400},
};

static kh_u16 screen[2][H][W]; /* [main, sub] BGR555 */
/* The main engine's screen where the 3D layer is drawn larger than the DS
   does (kh_gx_scale): the 2D layers' pixels become squares. */
static kh_u32 large[H * KH_MAX_SCALE * KH_WIDTH * KH_MAX_SCALE];
static int large_width = W; /* in pixels of the DS */
static int scales[2] = {1, 1}; /* above 1: the picture is in `large` */
static int fine;               /* `large` holds 0x00BBGGRR (kh_gx_fine), else BGR555 in 16 bits */

static inline const kh_u8 *mem8(kh_u32 a)
{
    return (const kh_u8 *)kh_host_addr(a);
}
static inline kh_u16 rd16(kh_u32 a)
{
    return *(const kh_u16 *)kh_host_addr(a);
}
static inline kh_u32 rd32(kh_u32 a)
{
    return *(const kh_u32 *)kh_host_addr(a);
}

/* One line of a layer: colour with bit 15 set where the layer is opaque. */
#define OPAQUE 0x8000

typedef struct {
    kh_u16 color[W];
    kh_u8 prio[W];
    kh_u8 semi[W];
    kh_u8 window[W];
} ObjLine;

/* --- Backgrounds -------------------------------------------------------- */

/* The 256 colours a tile's palette number names, 0 when no bank holds them. */
static const kh_u16 *colors_256(const Engine *e, kh_u32 dispcnt, int bg, kh_u32 cnt, int palnum)
{
    if (dispcnt & (1u << 30)) {
        int slot = bg;
        if (bg < 2 && (cnt & 0x2000))
            slot += 2;
        const kh_u8 *ext = kh_vram_palette_slot(e->main ? KH_BG_EXT_MAIN : KH_BG_EXT_SUB, slot);
        return ext ? (const kh_u16 *)(ext + (kh_u32)palnum * 512) : 0;
    }
    return (const kh_u16 *)mem8(e->pal);
}

static void text_line(const Engine *e, kh_u32 dispcnt, int bg, int y, kh_u16 *out)
{
    kh_u16 cnt = rd16(e->io + 8 + bg * 2);
    kh_u32 charbase = e->bg_vram + ((cnt >> 2) & 15) * 0x4000;
    kh_u32 mapbase = e->bg_vram + ((cnt >> 8) & 31) * 0x800;
    if (e->main) {
        charbase += ((dispcnt >> 24) & 7) * 0x10000;
        mapbase += ((dispcnt >> 27) & 7) * 0x10000;
    }
    int wide = (cnt >> 14) & 1, tall = (cnt >> 15) & 1;
    int w = 256 << wide, h = 256 << tall;
    int hofs = rd16(e->io + 0x10 + bg * 4) & 0x1FF;
    int vofs = rd16(e->io + 0x12 + bg * 4) & 0x1FF;
    int py = (y + vofs) & (h - 1);
    kh_u32 row = mapbase + (kh_u32)((py >> 8) << wide) * 0x800 + (kh_u32)((py & 255) >> 3) * 64;
    for (int x = 0; x < W;) {
        /* The rest of a tile, or of the line. */
        int px = (x + hofs) & (w - 1);
        kh_u16 entry = rd16(row + (kh_u32)(px >> 8) * 0x800 + (kh_u32)((px & 255) >> 3) * 2);
        int ty = entry & 0x800 ? 7 - (py & 7) : py & 7;
        int turn = entry & 0x400 ? 7 : 0;
        kh_u32 tile = entry & 0x3FF;
        int tx = px & 7;
        if (cnt & 0x80) {
            const kh_u8 *dots = mem8(charbase + tile * 64 + (kh_u32)ty * 8);
            const kh_u16 *colors = colors_256(e, dispcnt, bg, cnt, entry >> 12);
            for (; tx < 8 && x < W; tx++, x++) {
                int index = dots[tx ^ turn];
                out[x] = index && colors ? colors[index] | OPAQUE : 0;
            }
        } else {
            const kh_u8 *dots = mem8(charbase + tile * 32 + (kh_u32)ty * 4);
            const kh_u16 *colors = (const kh_u16 *)mem8(e->pal) + (entry >> 12) * 16;
            for (; tx < 8 && x < W; tx++, x++) {
                int at = tx ^ turn, b = dots[at / 2], index = at & 1 ? b >> 4 : b & 15;
                out[x] = index ? colors[index] | OPAQUE : 0;
            }
        }
    }
}

/* Affine reference point of BG2 or BG3 for line y (registers latched at
   the start of the frame). */
static void affine_params(const Engine *e, int bg, int y, kh_s32 *pa, kh_s32 *pc, kh_s32 *rx, kh_s32 *ry)
{
    kh_u32 base = e->io + 0x20 + (kh_u32)(bg - 2) * 0x10;
    *pa = (kh_s16)rd16(base);
    kh_s32 pb = (kh_s16)rd16(base + 2);
    *pc = (kh_s16)rd16(base + 4);
    kh_s32 pd = (kh_s16)rd16(base + 6);
    kh_s32 x0 = (kh_s32)(rd32(base + 8) << 4) >> 4;
    kh_s32 y0 = (kh_s32)(rd32(base + 12) << 4) >> 4;
    *rx = x0 + pb * y;
    *ry = y0 + pd * y;
}

/* kind: 0 affine (8-bit map), 1 extended 16-bit map, 2 256-colour bitmap,
   3 direct-colour bitmap. */
static void affine_line(const Engine *e, kh_u32 dispcnt, int bg, int kind, int y, kh_u16 *out)
{
    kh_u16 cnt = rd16(e->io + 8 + bg * 2);
    int size = (cnt >> 14) & 3;
    int w, h;
    if (kind <= 1) {
        w = h = 128 << size;
    } else {
        static const int bw[4] = {128, 256, 512, 512}, bh[4] = {128, 256, 256, 512};
        w = bw[size];
        h = bh[size];
    }
    int wrap = (cnt >> 13) & 1;
    kh_u32 charbase = e->bg_vram + ((cnt >> 2) & 15) * 0x4000;
    kh_u32 mapbase = e->bg_vram + ((cnt >> 8) & 31) * 0x800;
    kh_u32 bitmap = e->bg_vram + ((cnt >> 8) & 31) * 0x4000;
    if (e->main) {
        charbase += ((dispcnt >> 24) & 7) * 0x10000;
        mapbase += ((dispcnt >> 27) & 7) * 0x10000;
    }
    kh_s32 pa, pc, rx, ry;
    affine_params(e, bg, y, &pa, &pc, &rx, &ry);
    for (int x = 0; x < W; x++, rx += pa, ry += pc) {
        int px = rx >> 8, py = ry >> 8;
        if (wrap) {
            px &= w - 1;
            py &= h - 1;
        } else if (px < 0 || py < 0 || px >= w || py >= h) {
            out[x] = 0;
            continue;
        }
        switch (kind) {
        case 0: {
            kh_u32 tile = *mem8(mapbase + (kh_u32)(py >> 3) * (kh_u32)(w >> 3) + (kh_u32)(px >> 3));
            int index = *mem8(charbase + tile * 64 + (kh_u32)(py & 7) * 8 + (kh_u32)(px & 7));
            out[x] = index ? (rd16(e->pal + (kh_u32)index * 2) | OPAQUE) : 0;
            break;
        }
        case 1: {
            kh_u16 entry = rd16(mapbase + ((kh_u32)(py >> 3) * (kh_u32)(w >> 3) + (kh_u32)(px >> 3)) * 2);
            int tx = px & 7, ty = py & 7;
            if (entry & 0x400)
                tx = 7 - tx;
            if (entry & 0x800)
                ty = 7 - ty;
            int index = *mem8(charbase + (entry & 0x3FFu) * 64 + (kh_u32)ty * 8 + (kh_u32)tx);
            const kh_u16 *colors = index ? colors_256(e, dispcnt, bg, cnt, entry >> 12) : 0;
            out[x] = colors ? colors[index] | OPAQUE : 0;
            break;
        }
        case 2: {
            int index = *mem8(bitmap + (kh_u32)py * (kh_u32)w + (kh_u32)px);
            out[x] = index ? (rd16(e->pal + (kh_u32)index * 2) | OPAQUE) : 0;
            break;
        }
        default: {
            kh_u16 c = rd16(bitmap + ((kh_u32)py * (kh_u32)w + (kh_u32)px) * 2);
            out[x] = c & 0x8000 ? c : 0;
            break;
        }
        }
    }
}

/* Layer kind for BGn in a mode: -1 off, 0 text, 1 affine, 2 extended. */
static int bg_kind(int mode, int bg)
{
    static const signed char kinds[8][4] = {
        {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 1, 1}, {0, 0, 0, 2},
        {0, 0, 1, 2}, {0, 0, 2, 2}, {-1, -1, -1, -1}, {-1, -1, -1, -1},
    };
    return kinds[mode][bg];
}

static void bg_line(const Engine *e, kh_u32 dispcnt, int bg, int y, kh_u16 *out)
{
    int kind = bg_kind(dispcnt & 7, bg);
    if (kind == 0) {
        text_line(e, dispcnt, bg, y, out);
    } else if (kind == 1) {
        affine_line(e, dispcnt, bg, 0, y, out);
    } else if (kind == 2) {
        kh_u16 cnt = rd16(e->io + 8 + bg * 2);
        affine_line(e, dispcnt, bg, !(cnt & 0x80) ? 1 : (cnt & 4) ? 3 : 2, y, out);
    } else {
        kh_memset(out, 0, W * 2);
    }
}

/* --- Objects ------------------------------------------------------------- */

static void obj_line(const Engine *e, kh_u32 dispcnt, int y, ObjLine *o)
{
    static const kh_u8 dims[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}},
        {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
        {{8, 16}, {8, 32}, {16, 32}, {32, 64}},
    };
    for (int x = 0; x < W; x++) {
        o->color[x] = 0;
        o->prio[x] = 4;
        o->semi[x] = 0;
        o->window[x] = 0;
    }
    for (int i = 0; i < 128; i++) {
        kh_u32 a = e->oam + (kh_u32)i * 8;
        kh_u16 a0 = rd16(a), a1 = rd16(a + 2), a2 = rd16(a + 4);
        int affine = (a0 >> 8) & 1;
        if (!affine && (a0 & 0x200))
            continue;
        int shape = a0 >> 14;
        if (shape == 3)
            continue;
        int w = dims[shape][a1 >> 14][0], h = dims[shape][a1 >> 14][1];
        int bw = w, bh = h;
        if (affine && (a0 & 0x200)) {
            bw *= 2;
            bh *= 2;
        }
        int oy = a0 & 0xFF, ox = a1 & 0x1FF;
        if (ox >= 256)
            ox -= 512;
        int row = (y - oy) & 0xFF;
        if (row >= bh)
            continue;
        int mode = (a0 >> 10) & 3;
        int prio = (a2 >> 10) & 3;
        int depth8 = (a0 >> 13) & 1;
        kh_u32 tile = a2 & 0x3FF;
        int palnum = a2 >> 12;
        kh_s32 pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (affine) {
            kh_u32 p = e->oam + ((a1 >> 9) & 31) * 32u;
            pa = (kh_s16)rd16(p + 6);
            pb = (kh_s16)rd16(p + 14);
            pc = (kh_s16)rd16(p + 22);
            pd = (kh_s16)rd16(p + 30);
        }
        for (int sx = 0; sx < bw; sx++) {
            int x = ox + sx;
            if (x < 0 || x >= W)
                continue;
            int tx, ty;
            if (affine) {
                int dx = sx - bw / 2, dy = row - bh / 2;
                tx = ((pa * dx + pb * dy) >> 8) + w / 2;
                ty = ((pc * dx + pd * dy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h)
                    continue;
            } else {
                tx = a1 & 0x1000 ? w - 1 - sx : sx;
                ty = a1 & 0x2000 ? h - 1 - row : row;
            }
            kh_u16 color = 0;
            if (mode == 3) { /* bitmap object */
                kh_u32 addr;
                if (dispcnt & 0x40) {
                    addr = e->obj_vram + tile * (128u << ((dispcnt >> 22) & 1))
                           + ((kh_u32)ty * (kh_u32)w + (kh_u32)tx) * 2;
                } else if (dispcnt & 0x20) {
                    addr = e->obj_vram + (((tile >> 5) * 8 + (kh_u32)ty) * 256 + (tile & 31) * 8 + (kh_u32)tx) * 2;
                } else {
                    addr = e->obj_vram + (((tile >> 4) * 8 + (kh_u32)ty) * 128 + (tile & 15) * 8 + (kh_u32)tx) * 2;
                }
                kh_u16 c = rd16(addr);
                if (!(c & 0x8000) || !palnum)
                    continue;
                color = c | OPAQUE;
            } else {
                kh_u32 addr;
                kh_u32 bytes = depth8 ? 64 : 32;
                if (dispcnt & 0x10) { /* 1D mapping */
                    addr = e->obj_vram + tile * (32u << ((dispcnt >> 20) & 3))
                           + ((kh_u32)(ty >> 3) * (kh_u32)(w >> 3) + (kh_u32)(tx >> 3)) * bytes;
                } else { /* 2D: 32 tiles of 32 bytes a row */
                    addr = e->obj_vram + tile * 32 + (kh_u32)(ty >> 3) * 1024 + (kh_u32)(tx >> 3) * bytes;
                }
                int index;
                if (depth8) {
                    index = *mem8(addr + (kh_u32)(ty & 7) * 8 + (kh_u32)(tx & 7));
                } else {
                    int b = *mem8(addr + (kh_u32)(ty & 7) * 4 + (kh_u32)(tx & 7) / 2);
                    index = tx & 1 ? b >> 4 : b & 15;
                }
                if (!index)
                    continue;
                if (!depth8)
                    color = rd16(e->pal + 0x200 + (kh_u32)(palnum * 16 + index) * 2);
                else if (dispcnt & (1u << 31)) {
                    const kh_u8 *ext = kh_vram_palette_slot(KH_OBJ_EXT, e->main ? 0 : 1);
                    color = ext ? *(const kh_u16 *)(ext + (kh_u32)(palnum * 256 + index) * 2) : 0;
                }
                else
                    color = rd16(e->pal + 0x200 + (kh_u32)index * 2);
                color |= OPAQUE;
            }
            if (mode == 2) {
                o->window[x] = 1;
                continue;
            }
            if (prio < o->prio[x]) {
                o->color[x] = color;
                o->prio[x] = (kh_u8)prio;
                o->semi[x] = mode == 1;
            }
        }
    }
}

/* --- Composition ----------------------------------------------------------- */

static int in_range(int v, int lo, int hi)
{
    return lo <= hi ? v >= lo && v < hi : v >= lo || v < hi;
}

static kh_u32 blend(kh_u32 a, kh_u32 b, int eva, int evb, int fine)
{
    if (fine) {
        kh_u32 out = 0;
        for (int s = 0; s < 24; s += 8) {
            kh_u32 c = ((a >> s & 255) * (kh_u32)eva + (b >> s & 255) * (kh_u32)evb) >> 4;
            out |= (c > 255 ? 255 : c) << s;
        }
        return out;
    }
    kh_u16 out = 0;
    for (int s = 0; s < 15; s += 5) {
        int c = (((a >> s) & 31) * eva + ((b >> s) & 31) * evb) >> 4;
        out |= (kh_u16)((c > 31 ? 31 : c) << s);
    }
    return out;
}

static kh_u32 brightness(kh_u32 a, int mode, int ev, int fine)
{
    if (fine) {
        kh_u32 out = 0;
        for (int s = 0; s < 24; s += 8) {
            int c = (int)(a >> s & 255);
            c = mode == 2 ? c + (((255 - c) * ev) >> 4) : c - ((c * ev) >> 4);
            out |= (kh_u32)c << s;
        }
        return out;
    }
    kh_u16 out = 0;
    for (int s = 0; s < 15; s += 5) {
        int c = (a >> s) & 31;
        c = mode == 2 ? c + (((31 - c) * ev) >> 4) : c - ((c * ev) >> 4);
        out |= (kh_u16)(c << s);
    }
    return out;
}

/* The colour effects between the two frontmost layers of a pixel. */
typedef struct {
    int bldcnt, effect, eva, evb, evy, is3d, fine;
} Mixer;

static inline kh_u32 mix(const Mixer *m, const int ids[2], const kh_u32 cols[2], int alpha, int allowed, int semi)
{
    int first = (m->bldcnt >> ids[0]) & 1, second = (m->bldcnt >> (8 + ids[1])) & 1;
    if (ids[0] == 4 && semi && second)
        return blend(cols[0], cols[1], m->eva, m->evb, m->fine);
    if (ids[0] == 0 && m->is3d && alpha < 31 && second) {
        int a = alpha + 1;
        return blend(cols[0], cols[1], a / 2, 16 - a / 2, m->fine);
    }
    if (allowed && first) {
        if (m->effect == 1 && second)
            return blend(cols[0], cols[1], m->eva, m->evb, m->fine);
        if (m->effect >= 2)
            return brightness(cols[0], m->effect, m->evy, m->fine);
    }
    return cols[0];
}

/* What the 2D layers have at a pixel of the DS where the 3D is drawn larger:
   the two frontmost ones and how many are in front of the 3D. */
typedef struct {
    kh_u32 cols[2], flat; /* flat: without the 3D */
    kh_u8 ids[2], before, plain, allowed, semi;
} Spot;

/* With a pixel of the 3D. In front of the rest, opaque and without effect
   (plain), it is taken as it is. */
static inline kh_u32 over(const Mixer *m, const Spot *p, kh_u32 color, int alpha)
{
    if (!alpha || p->before == 2)
        return p->flat;
    if (p->plain && alpha == 31)
        return color;
    int two[2] = {p->before ? p->ids[0] : 0, p->before ? 0 : p->ids[0]};
    kh_u32 pair[2] = {p->before ? p->cols[0] : color, p->before ? color : p->cols[0]};
    return mix(m, two, pair, alpha, p->allowed, p->semi);
}

#define ROOM_X (KH_WIDTH + 4)
static Spot spots[H][KH_WIDTH];
static kh_u32 fronts[H + 4][ROOM_X]; /* the layers in front of the 3D as crisp.h looks at them, 0 where there are none */

static unsigned front_at(const void *unused, int x, int y)
{
    (void)unused;
    return fronts[y + 2][x + 2];
}

/* The 3D and the layers together at an enlarged pixel that slanted lines cross,
   at (i, k) of its scale x scale ones: of the layers' spot here or of the
   neighbour's beyond the line. Where the pixels are only cut in four, one that
   a line crosses mixes the two sides. */
static kh_u32 over_cut(const Mixer *m, int scale, int x, int y, int i, int k, int cuts, kh_u32 color, int alpha)
{
    int points = scale == 2 ? 2 : 1, all = points * points; /* looked at in a pixel */
    int red = 0, green = 0, blue = 0;
    for (int n = 0; n < all; n++) {
        float p = (k + (n % points + 0.5f) / points) / scale, q = (i + (n / points + 0.5f) / points) / scale;
        const Spot *from = &spots[y][x];
        for (int c = 0; c < 4; c++) {
            int cut = cuts >> c * 4 & 15;
            if (kh_beyond(cut, c & 1 ? p : 1 - p, c & 2 ? q : 1 - q)) {
                int nx = cut & KH_CUT_BELOW ? x : x + (c & 1 ? 1 : -1);
                int ny = cut & KH_CUT_BELOW ? y + (c & 2 ? 1 : -1) : y;
                if (nx >= 0 && nx < large_width && ny >= 0 && ny < H)
                    from = &spots[ny][nx];
                break;
            }
        }
        kh_u32 one = over(m, from, color, alpha);
        if (all == 1)
            return one;
        one = m->fine ? one : fine_color(one);
        red += (int)(one & 255);
        green += (int)(one >> 8 & 255);
        blue += (int)(one >> 16 & 255);
    }
    red /= all, green /= all, blue /= all;
    return m->fine ? (kh_u32)(red | green << 8 | blue << 16) : (kh_u32)(red >> 3 | green >> 3 << 5 | blue >> 3 << 10);
}

/* A line of the 3D, scrolled to the side as the DS does it: only what its screen
   would hold, and nothing beside it. */
static void scrolled(int fine_colors, kh_u32 scale, int width, int aside, kh_u32 line, kh_u32 *colors, kh_u8 *alphas)
{
    const kh_u32 each = fine_colors ? 4 : 2;
    const int side = (width - W) / 2;
    int from = aside > 0 ? aside : 0, to = aside < 0 ? W + aside : W; /* of the 3D's own columns */
    kh_memset(alphas, 0, (kh_u32)width * scale);
    if (to <= from)
        return;
    const kh_u32 count = (kh_u32)(to - from) * scale;
    const kh_u32 source = line + (kh_u32)(side + from) * scale, target = (kh_u32)(side + from - aside) * scale;
    kh_memcpy((kh_u8 *)colors + target * each, (const kh_u8 *)kh_gx_color() + source * each, count * each);
    kh_memcpy(alphas + target, kh_gx_alpha() + source, count);
}

/* The 3D drawn larger and the spots together, into large; crisp: the texts and
   pictures in front of it without steps along their slanted lines. Most of a
   picture is the 3D alone, copied as it is, up to 16 pixels of the DS at once. */
static int all_opaque(const kh_u8 *alpha, int count) /* a multiple of 4 */
{
    while (count > 0) {
        if (*(const kh_u32 *)alpha != 0x1F1F1F1F)
            return 0;
        alpha += 4;
        count -= 4;
    }
    return 1;
}

/* aside: how far the 3D layer is scrolled, as BG0HOFS says. same: the spots are
   those of the last time. */
static void mix_large(const Mixer *m, int scale, int crisp, int aside, int same)
{
    static kh_u16 all_cuts[H][KH_WIDTH];
    static kh_u8 all_easy[H][KH_WIDTH + 1]; /* how many from here on, 16 at most, show the 3D alone where it is opaque */
    static kh_u32 colors[KH_WIDTH * KH_MAX_SCALE];
    static kh_u8 alphas[KH_WIDTH * KH_MAX_SCALE];
    const kh_u32 *fine3d = aside ? colors : kh_gx_color();
    const kh_u16 *color3d = (const kh_u16 *)fine3d;
    const kh_u8 *alpha3d = aside ? alphas : kh_gx_alpha();
    const kh_u32 opaque = scale == 4 ? 0x1F1F1F1F : 0x1F1F;
    const int width = large_width;
    if (crisp)
        for (int y = 0; y < H + 4; y++) /* the borders go on outside */
            for (int x = 0; x < width + 4; x++)
                if (y < 2 || y >= H + 2 || x < 2 || x >= width + 2)
                    fronts[y][x] = fronts[y < 2 ? 2 : y >= H + 2 ? H + 1 : y][x < 2 ? 2 : x >= width + 2 ? width + 1 : x];
    for (int y = 0; y < H; y++) {
        kh_u16 *cuts = all_cuts[y];
        kh_u8 *easy = all_easy[y];
        if (!same)
            kh_memset(cuts, 0, sizeof all_cuts[0]);
        for (int x = 0; crisp && x < width; x++) {
            const kh_u32 *f = &fronts[y + 2][x + 2];
            if ((f[0] != f[1] || f[0] != f[-1]) && (f[0] != f[ROOM_X] || f[0] != f[-ROOM_X]))
                for (int i = 0; i < 4; i++)
                    cuts[x] |= (kh_u16)(kh_cut(front_at, 0, x, y, i & 1 ? 1 : -1, i & 2 ? 1 : -1) << i * 4);
        }
        easy[width] = 0;
        for (int x = width - 1; x >= 0 && !same; x--)
            easy[x] = !spots[y][x].plain || cuts[x] ? 0 : easy[x + 1] < 16 ? easy[x + 1] + 1 : 16;
        for (int i = 0; i < scale; i++) {
            kh_u32 at = (kh_u32)((y * scale + i) * width * scale);
            const kh_u32 line = aside ? at : 0; /* where the 3D's pixels begin */
            if (aside)
                scrolled(m->fine, (kh_u32)scale, width, aside, line, colors, alphas);
            for (int x = 0; x < width; x++, at += (kh_u32)scale) {
                int many = easy[x] & ~1;
                if (many >= 4 && all_opaque(alpha3d + at - line, many * scale)) {
                    if (m->fine)
                        kh_memcpy(large + at, fine3d + at - line, (kh_u32)(many * scale) * 4);
                    else
                        kh_memcpy((kh_u16 *)large + at, color3d + at - line, (kh_u32)(many * scale) * 2);
                    x += many - 1;
                    at += (kh_u32)((many - 1) * scale);
                    continue;
                }
                const Spot *here = &spots[y][x];
                if (here->plain && !cuts[x]
                    && (scale == 4 ? *(const kh_u32 *)(alpha3d + at - line) : *(const kh_u16 *)(alpha3d + at - line)) == opaque) {
                    for (int k = 0; k < scale; k++)
                        if (m->fine)
                            large[at + (kh_u32)k] = fine3d[at - line + (kh_u32)k];
                        else
                            ((kh_u16 *)large)[at + (kh_u32)k] = color3d[at - line + (kh_u32)k];
                    continue;
                }
                for (int k = 0; k < scale; k++) {
                    kh_u32 n = at + (kh_u32)k, from = n - line, color = m->fine ? fine3d[from] : color3d[from];
                    color = cuts[x] ? over_cut(m, scale, x, y, i, k, cuts[x], color, alpha3d[from]) : over(m, here, color, alpha3d[from]);
                    if (m->fine)
                        large[n] = color;
                    else
                        ((kh_u16 *)large)[n] = (kh_u16)color;
                }
            }
        }
    }
}

/* For a picture of 16:9, where the 3D has more to the left and right of the DS's
   screen: what stood at a border of that screen goes to the picture's
   (kh_spread) and the rest keeps its place in the middle: what is said is where
   the one who says it is. What goes together is what touches, or nearly, as
   the words of a line. A thing from one border to the other is made longer. */
static void spread(const Mixer *m, kh_u16 backdrop)
{
    enum { NEAR = 3, WORD = 10, MOST = H * (W / (NEAR + 2) + 1) }; /* a piece and the room after it: there are never more */
    static struct {
        kh_u8 y, from, to;
        kh_u16 of;
    } runs[MOST]; /* pieces of a line in front of the 3D; of: another of the same thing, itself for the first */
    static struct {
        int from, to, low, by;
    } things[MOST];
    static Spot line[H][W];
    int count = 0, starts[H + 1];
    kh_u32 back = m->fine ? fine_color(backdrop) : backdrop;
    for (int y = 0; y < H; y++) {
        starts[y] = count;
        kh_memcpy(line[y], &spots[y][KH_SIDE], sizeof line[y]);
        for (int x = 0; x < W; x++)
            if (line[y][x].before) {
                if (count > starts[y] && x - runs[count - 1].to <= NEAR) {
                    runs[count - 1].to = (kh_u8)x;
                } else {
                    runs[count].y = (kh_u8)y;
                    runs[count].from = runs[count].to = (kh_u8)x;
                    runs[count].of = (kh_u16)count;
                    count++;
                }
            }
        for (int i = starts[y]; i < count; i++)
            for (int k = starts[y < NEAR ? 0 : y - NEAR]; k < i; k++)
                if (k >= starts[y] ? runs[i].from - runs[k].to <= WORD
                                   : runs[k].from <= runs[i].to + NEAR && runs[i].from <= runs[k].to + NEAR) {
                    int a = i, b = k;
                    while (runs[a].of != a)
                        a = runs[a].of;
                    while (runs[b].of != b)
                        b = runs[b].of;
                    runs[a > b ? a : b].of = (kh_u16)(a > b ? b : a);
                }
    }
    for (int i = 0; i < count; i++) {
        things[i].from = W, things[i].to = 0, things[i].low = 0;
        while (runs[i].of != runs[runs[i].of].of)
            runs[i].of = runs[runs[i].of].of;
        int k = runs[i].of;
        if (runs[i].from < things[k].from)
            things[k].from = runs[i].from;
        if (runs[i].to > things[k].to)
            things[k].to = runs[i].to;
        things[k].low = runs[i].y;
    }
    /* The commands, Sora's face, the names in a fight: one of them is at the
       bottom, in a corner. Without them there is only what is said. */
    int playing = 0;
    for (int i = 0; i < count; i++) {
        int left = things[i].from, right = W - 1 - things[i].to, least = left < right ? left : right;
        int hold = least > 24 || W - left - right > 128 ? 0 : least < 12 ? 12 : 24 - least;
        things[i].by = kh_spread(things[i].from, things[i].to) * hold / 12;
        playing |= least <= 4 && hold && things[i].low >= H * 3 / 4;
    }
    for (int i = 0; i < count && !playing; i++)
        things[i].by = 0;
    for (int y = 0; y < H; y++) {
        Spot *to = spots[y];
        for (int x = 0; x < W; x++) { /* without what is in front */
            Spot p = line[y][x];
            if (p.before) {
                int second = p.before == 1;
                p.cols[0] = second ? p.cols[1] : back;
                p.ids[0] = second ? p.ids[1] : 5;
                p.cols[1] = back;
                p.ids[1] = 5;
                p.before = 0;
                p.semi = 0;
                p.plain = !(p.allowed && (m->bldcnt & 1) && m->effect);
                int ids[2] = {p.ids[0], p.ids[1]};
                p.flat = mix(m, ids, p.cols, 31, p.allowed, 0);
            }
            to[KH_SIDE + x] = p;
        }
        for (int x = 0; x < KH_SIDE; x++) {
            to[x] = to[KH_SIDE];
            to[KH_SIDE + W + x] = to[KH_SIDE + W - 1];
        }
    }
    for (int i = 0; i < count; i++) {
        const Spot *from = line[runs[i].y];
        Spot *to = spots[runs[i].y] + KH_SIDE;
        int k = runs[i].of, whole = things[k].from <= 2 && W - 1 - things[k].to <= 2;
        for (int x = runs[i].from; x <= runs[i].to; x++)
            if (from[x].before)
                to[x + (whole ? 0 : things[k].by)] = from[x];
        for (int x = 1; whole && x <= KH_SIDE + 2; x++) {
            if (runs[i].from <= 2 && runs[i].from - x >= -KH_SIDE)
                to[runs[i].from - x] = from[runs[i].from];
            if (runs[i].to >= W - 3 && runs[i].to + x < W + KH_SIDE)
                to[runs[i].to + x] = from[runs[i].to];
        }
    }
}

static int top_engine(void);

/* Whether all that an engine's 2D layers are made of is as it was the last time:
   it is, most of the time, on the lower screen and in front of the 3D, and to
   look is much quicker than to draw them again. shape: how they are to be. */
static kh_u64 kept_shape[2]; /* 0: what was drawn since is something else */

static int unchanged(int which, kh_u32 dispcnt, kh_u32 shape)
{
    static struct {
        kh_u64 io[14], pal[128], oam[128];
        kh_u8 ext[5][0x2000];
    } kept[2];
    static kh_u8 bg[2][0x80000] __attribute__((aligned(8))), obj[2][0x40000] __attribute__((aligned(8)));
    static const kh_u32 bg_size[2] = {0x80000, 0x20000}, obj_size[2] = {0x40000, 0x20000};
    const Engine *e = &engines[which];
    kh_u64 io[14], now = (kh_u64)shape << 32 | 1; /* never 0 */
    kh_memcpy(io, mem8(e->io), sizeof io);
    io[0] = dispcnt; /* without DISPSTAT and VCOUNT, which run */
    for (int slot = 0; slot < 5; slot++) {
        const kh_u8 *ext = !(dispcnt >> (slot < 4 ? 30 : 31) & 1) ? 0
                           : slot < 4 ? kh_vram_palette_slot(which ? KH_BG_EXT_SUB : KH_BG_EXT_MAIN, slot) : kh_vram_palette_slot(KH_OBJ_EXT, which);
        now |= (kh_u64)(ext != 0) << (slot + 1);
        if (ext && !kh_kept(kept[which].ext[slot], ext, sizeof kept[0].ext[0]))
            now |= 1u << 16; /* for this once */
    }
    int same = kept_shape[which] == now;
    kept_shape[which] = now & ~(kh_u64)(1u << 16);
    same &= kh_kept(kept[which].io, io, sizeof io);
    same &= kh_kept(kept[which].pal, mem8(e->pal), sizeof kept[0].pal);
    same &= kh_kept(kept[which].oam, mem8(e->oam), sizeof kept[0].oam);
    same &= kh_vram_kept(e->bg_vram, bg_size[which], bg[which]);
    same &= kh_vram_kept(e->obj_vram, obj_size[which], obj[which]);
    return same;
}

static void draw_engine(int which)
{
    const Engine *e = &engines[which];
    kh_u32 dispcnt = rd32(e->io);
    kh_u16 (*out)[W] = screen[which];
    scales[which] = 1;
    int display = (dispcnt >> 16) & 3;
    if (!e->main && display > 1)
        display = 1;
    if (display != 1)
        kept_shape[which] = 0;
    if (display == 0) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                out[y][x] = 0x7FFF;
        return;
    }
    if (display == 2) {
        const kh_u16 *bank = (const kh_u16 *)kh_vram_bank((int)((dispcnt >> 18) & 3));
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                out[y][x] = bank ? bank[y * W + x] & 0x7FFF : 0;
        return;
    }
    if (display == 3) {
        kh_memset(out, 0, sizeof screen[0]);
        return;
    }
    kh_u16 cnt[4];
    for (int bg = 0; bg < 4; bg++)
        cnt[bg] = rd16(e->io + 8 + bg * 2);
    kh_u16 backdrop = rd16(e->pal) & 0x7FFF;
    kh_u16 bldcnt = rd16(e->io + 0x50), bldalpha = rd16(e->io + 0x52), bldy = rd16(e->io + 0x54);
    int effect = (bldcnt >> 6) & 3;
    int eva = bldalpha & 31, evb = (bldalpha >> 8) & 31, evy = bldy & 31;
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    if (evy > 16) evy = 16;
    int windows = (dispcnt >> 13) & 7;
    kh_u16 winh[2] = {rd16(e->io + 0x40), rd16(e->io + 0x42)};
    kh_u16 winv[2] = {rd16(e->io + 0x44), rd16(e->io + 0x46)};
    kh_u16 winin = rd16(e->io + 0x48), winout = rd16(e->io + 0x4A);
    static kh_u16 layer[4][W];
    int is3d = e->main && (dispcnt & 8) && (dispcnt & 0x100);
    int scale = is3d ? scales[which] = kh_gx_scale() : 1;
    int deep = is3d && kh_gx_fine(), crisp = is3d && scale > 1 && kh_gx_crisp();
    int side = is3d && scale > 1 ? (kh_gx_width() - W) / 2 : 0;
    int aside = is3d ? rd16(e->io + 0x10) & 0x1FF : 0; /* the 3D layer scrolls too, but only to the side */
    if (aside > 255)
        aside -= 512;
    if (is3d)
        fine = deep, large_width = W + 2 * side;
    const kh_u16 *color3d = kh_gx_color();
    const kh_u8 *alpha3d = kh_gx_alpha();
    static ObjLine obj;
    int order[4], shown = 0; /* the backgrounds, from the front to the back */
    for (int p = 0; p < 4; p++)
        for (int bg = 0; bg < 4; bg++)
            if ((cnt[bg] & 3) == p && (dispcnt >> (8 + bg) & 1))
                order[shown++] = bg;
    const Mixer m = {bldcnt, effect, eva, evb, evy, is3d, deep};
    /* Where nothing is seen in perspective, as in the dialogues, there is no more
       to show than on the DS; and the lower screen is never wide. */
    int narrow = side && (top_engine() || !kh_gx_scenic());
    if (is3d && scale == 1)
        kept_shape[which] = 0;
    int same = is3d && scale == 1 ? 0 : unchanged(which, dispcnt, (kh_u32)(scale | deep << 4 | crisp << 5 | is3d << 6 | narrow << 7 | side << 8));
    if (same && !is3d)
        return;
    for (int y = 0; y < H && !same; y++) {
        for (int bg = 0; bg < 4; bg++) {
            int on = (dispcnt >> (8 + bg)) & 1;
            if (on && !(bg == 0 && e->main && (dispcnt & 8)))
                bg_line(e, dispcnt, bg, y, layer[bg]);
            else
                kh_memset(layer[bg], 0, sizeof layer[bg]);
        }
        if (dispcnt & 0x1000)
            obj_line(e, dispcnt, y, &obj);
        else
            kh_memset(&obj, 0, sizeof obj), kh_memset(obj.prio, 4, sizeof obj.prio);
        for (int x = 0; x < W; x++) {
            int mask = 0x3F;
            if (windows) {
                if ((windows & 1) && in_range(x, winh[0] >> 8, winh[0] & 0xFF)
                    && in_range(y, winv[0] >> 8, winv[0] & 0xFF))
                    mask = winin & 0x3F;
                else if ((windows & 2) && in_range(x, winh[1] >> 8, winh[1] & 0xFF)
                         && in_range(y, winv[1] >> 8, winv[1] & 0xFF))
                    mask = (winin >> 8) & 0x3F;
                else if ((windows & 4) && obj.window[x])
                    mask = (winout >> 8) & 0x3F;
                else
                    mask = winout & 0x3F;
            }
            /* The two frontmost 2D layers, ids 0-3 BG, 4 OBJ, 5 backdrop, and
               how many are in front of the 3D one. */
            int ids[2] = {5, 5};
            kh_u32 cols[2] = {backdrop, backdrop};
            int found = 0, before = 2;
            int object = (mask & 0x10) && (obj.color[x] & OPAQUE) ? obj.prio[x] : 4;
            for (int i = 0; i <= shown && found < 2; i++) {
                int bg = i < shown ? order[i] : -1;
                if (object < 4 && (bg < 0 || object <= (cnt[bg] & 3))) {
                    object = 4;
                    ids[found] = 4;
                    cols[found++] = obj.color[x] & 0x7FFF;
                    if (found == 2)
                        break;
                }
                if (bg < 0 || !(mask >> bg & 1))
                    continue;
                if (bg == 0 && is3d) {
                    before = found;
                } else if (layer[bg][x] & OPAQUE) {
                    ids[found] = bg;
                    cols[found++] = layer[bg][x] & 0x7FFF;
                }
            }
            if (deep) {
                cols[0] = fine_color(cols[0]);
                cols[1] = fine_color(cols[1]);
            }
            kh_u32 flat = mix(&m, ids, cols, 31, (mask & 0x20) != 0, obj.semi[x]);
            if (!is3d) {
                out[y][x] = (kh_u16)flat;
                continue;
            }
            Spot spot = {{cols[0], cols[1]}, flat, {(kh_u8)ids[0], (kh_u8)ids[1]}, (kh_u8)before,
                         !before && !((mask & 0x20) && (bldcnt & 1) && effect), (mask & 0x20) != 0, obj.semi[x]};
            if (scale == 1) {
                int from = x + aside, at = y * W + from, inside = from >= 0 && from < W;
                out[y][x] = (kh_u16)over(&m, &spot, inside ? color3d[at] : 0, inside ? alpha3d[at] : 0);
                continue;
            }
            spots[y][x + side] = spot;
        }
    }
    if (side && !narrow && !same)
        spread(&m, backdrop);
    if (crisp && !same)
        for (int y = 0; y < H; y++)
            for (int x = 0; x < large_width; x++) {
                const Spot *p = &spots[y][x];
                fronts[y + 2][x + 2] = !p->before ? 0 : (deep ? p->cols[0] : fine_color(p->cols[0])) | (p->semi ? 2u : 1u) << 24;
            }
    if (scale > 1)
        mix_large(&m, scale, crisp && !same, aside, same);
    if (narrow) {
        int row = W * scale, whole = large_width * scale, skip = side * scale;
        for (int y = 0; y < H * scale; y++)
            for (int x = 0; x < row; x++)
                if (deep)
                    large[y * row + x] = large[y * whole + skip + x];
                else
                    ((kh_u16 *)large)[y * row + x] = ((const kh_u16 *)large)[y * whole + skip + x];
        large_width = W;
    }
    kh_u16 master = rd16(e->io + 0x6C);
    int mmode = (master >> 14) & 3, factor = master & 31;
    if (factor > 16)
        factor = 16;
    if ((mmode == 1 || mmode == 2) && factor) {
        kh_u16 *all = scale > 1 ? (kh_u16 *)large : out[0];
        for (int i = 0; i < H * (scale > 1 ? large_width : W) * scale * scale; i++)
            if (deep)
                large[i] = brightness(large[i], mmode == 1 ? 2 : 3, factor, 1);
            else
                all[i] = (kh_u16)brightness(all[i], mmode == 1 ? 2 : 3, factor, 0);
    }
}

/* --- PNG -------------------------------------------------------------------- */

static kh_u32 crc_table[256];

static kh_u32 crc32(kh_u32 crc, const kh_u8 *p, kh_u32 n)
{
    if (!crc_table[1])
        for (kh_u32 i = 0; i < 256; i++) {
            kh_u32 c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* A picture of both screens, s times as large as the DS's each way. */
#define ROW(s) (1 + across * (s) * 3)
#define RAW(s) (ROW(s) * H * (s) * 2)
/* zlib header, stored blocks of at most 65535 bytes, Adler-32. */
#define BLOCKS(s) ((RAW(s) + 65534) / 65535)
#define ZLEN(s) (2 + RAW(s) + BLOCKS(s) * 5 + 4)

enum { across = KH_WIDTH }; /* room for the widest */
static kh_u8 png[8 + 25 + 12 + ZLEN(KH_MAX_SCALE) + 12];

static void put32(kh_u8 *p, kh_u32 v)
{
    p[0] = (kh_u8)(v >> 24);
    p[1] = (kh_u8)(v >> 16);
    p[2] = (kh_u8)(v >> 8);
    p[3] = (kh_u8)v;
}

/* The engine on the top screen (POWCNT). */
static int top_engine(void)
{
    return (KH_REG16(0x04000304) >> 15) & 1 ? 0 : 1;
}

static kh_u32 encode_png(void)
{
    static kh_u8 raw[RAW(KH_MAX_SCALE)];
    const int across = scales[0] > 1 ? large_width : W;
    int top = top_engine();
    int scale = scales[0]; /* the other engine's is 1 */
    const int w = across * scale, margin = (across - W) / 2 * scale, h = H * scale, row_size = ROW(scale);
    const kh_u32 raw_size = (kh_u32)RAW(scale), zlen = (kh_u32)ZLEN(scale);
    for (int s = 0; s < 2; s++) {
        int which = s ? top ^ 1 : top;
        for (int y = 0; y < h; y++) {
            kh_u8 *row = raw + (s * h + y) * row_size;
            row[0] = 0;
            for (int x = 0; x < w; x++) {
                kh_u32 c = scales[which] == 1 ? x < margin || x >= w - margin ? 0 : fine_color(screen[which][y / scale][(x - margin) / scale])
                           : fine ? large[y * w + x] : fine_color(((const kh_u16 *)large)[y * w + x]);
                row[1 + x * 3] = (kh_u8)c;
                row[2 + x * 3] = (kh_u8)(c >> 8);
                row[3 + x * 3] = (kh_u8)(c >> 16);
            }
        }
    }
    static const kh_u8 sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    kh_u8 *p = png;
    kh_memcpy(p, sig, 8);
    p += 8;
    put32(p, 13);
    kh_memcpy(p + 4, "IHDR", 4);
    put32(p + 8, (kh_u32)w);
    put32(p + 12, (kh_u32)h * 2);
    p[16] = 8; p[17] = 2; p[18] = 0; p[19] = 0; p[20] = 0;
    put32(p + 21, crc32(0, p + 4, 17));
    p += 25;
    put32(p, zlen);
    kh_memcpy(p + 4, "IDAT", 4);
    kh_u8 *z = p + 8;
    z[0] = 0x78;
    z[1] = 0x01;
    kh_u8 *q = z + 2;
    kh_u32 a = 1, b = 0;
    for (kh_u32 off = 0; off < raw_size;) {
        kh_u32 n = raw_size - off > 65535 ? 65535 : raw_size - off;
        q[0] = off + n == raw_size;
        q[1] = (kh_u8)n;
        q[2] = (kh_u8)(n >> 8);
        q[3] = (kh_u8)~n;
        q[4] = (kh_u8)(~n >> 8);
        kh_memcpy(q + 5, raw + off, n);
        for (kh_u32 i = 0; i < n; i++) {
            a = (a + raw[off + i]) % 65521;
            b = (b + a) % 65521;
        }
        q += 5 + n;
        off += n;
    }
    put32(q, b << 16 | a);
    put32(z + zlen, crc32(0, p + 4, 4 + zlen));
    p += 12 + zlen;
    put32(p, 0);
    kh_memcpy(p + 4, "IEND", 4);
    put32(p + 8, crc32(0, p + 4, 4));
    return (kh_u32)(p + 12 - png);
}

/* --- Frames ------------------------------------------------------------------ */

static kh_u32 parse(const char *s)
{
    kh_u32 v = 0;
    while (s && *s >= '0' && *s <= '9')
        v = v * 10 + (kh_u32)(*s++ - '0');
    return v;
}

static int configured;
static kh_u32 shot_every, exit_frame;
static kh_u32 shot_from;
static const char *shot_dir;

static void configure(void)
{
    configured = 1;
    shot_every = parse(kh_getenv("KH_SHOT_EVERY"));
    shot_from = parse(kh_getenv("KH_SHOT_FROM"));
    exit_frame = parse(kh_getenv("KH_EXIT_FRAME"));
    shot_dir = kh_getenv("KH_SHOT_DIR");
    if (!shot_dir)
        shot_dir = ".";
}

/* Read the KH_SHOT_* and KH_EXIT_FRAME again (checkpoint.c). */
void kh_video_reset(void)
{
    configured = 0;
}

void kh_video_draw(void)
{
    draw_engine(0);
    draw_engine(1);
}

int kh_video_write_png(const char *path)
{
    kh_video_draw();
    kh_u32 size = encode_png();
    int fd = kh_file_open(path, 1);
    if (fd < 0)
        return -1;
    int r = kh_file_write(fd, 0, png, size);
    kh_file_close(fd);
    return r;
}

void kh_video_frame(kh_u32 frame)
{
    if (!configured)
        configure();
    kh_gx_refresh();
    if (kh_trace("disp") && (frame % 300 == 0 || kh_trace("dispall")))
        kh_log("[disp] frame %u: DISPCNT %08x/%08x BRIGHT %04x/%04x BLDCNT %04x/%04x BLDY %02x/%02x "
               "POWCNT %04x DISP3DCNT %04x CAP %08x BG0CNT %04x BG0HOFS %04x 3D frames %u\n",
               frame, rd32(0x04000000), rd32(0x04001000), rd16(0x0400006C), rd16(0x0400106C),
               rd16(0x04000050), rd16(0x04001050), rd16(0x04000054), rd16(0x04001054), rd16(0x04000304),
               rd16(0x04000060), rd32(0x04000064), rd16(0x04000008), rd16(0x04000010), kh_gx_frames());
    if (shot_every && frame % shot_every == 0 && frame >= shot_from) {
        char path[600];
        kh_format(path, sizeof path, "%s/shot_%06u.png", shot_dir, frame);
        if (kh_video_write_png(path))
            kh_log("kh_eu: cannot write %s\n", path);
        if (kh_env_flag("KH_MEM_DUMP")) { /* the main memory, to compare two builds */
            kh_format(path, sizeof path, "%s/mem_%06u.bin", shot_dir, frame);
            int fd = kh_file_open(path, 1);
            if (fd >= 0) {
                kh_file_write(fd, 0, (const void *)KH_HW(0x02000000), 0x400000);
                kh_file_close(fd);
            }
        }
        if (kh_env_flag("KH_GX_DUMP")) {
            kh_format(path, sizeof path, "%s/gx_%06u.bin", shot_dir, frame);
            kh_gx_dump(path);
        }
    }
    if (kh_window_open()) {
        kh_video_draw();
        const void *main = scales[0] > 1 ? (const void *)large : screen[0], *sub = screen[1];
        int scale = scales[0] + (scales[0] > 1 && fine ? KH_FINE : 0) + (scales[0] > 1 && large_width > W ? KH_WIDE : 0);
        static kh_u32 moments;
        if ((rd32(0x04000000) & 0x108) == 0x108) /* BG0, and it is the 3D */
            scale += KH_SEEN + (kh_gx_moments() != moments ? KH_MOVED : 0);
        moments = kh_gx_moments();
        if (top_engine())
            kh_window_picture(sub, 1, main, scale);
        else
            kh_window_picture(main, scale, sub, 1);
    }
    if (exit_frame && frame >= exit_frame) {
        kh_log("kh_eu: frame %u reached (KH_EXIT_FRAME)\n", frame);
        kh_exit(0);
    }
}
