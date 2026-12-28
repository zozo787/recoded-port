/*
 * The renderer: draws the polygons of a frame, from textures and palettes in
 * VRAM, as the DS does or with each of its pixels cut into 2 x 2 or more
 * (Raster.scale). Drawn larger, only the shapes gain: the textures keep their
 * texels. At scale 1 the picture is the one the hardware's rules give.
 *
 * It works in floating point, on whole lines: a group of lines depends on no
 * other, so that several threads can share a frame (kh_raster_lines).
 */
#ifndef KH_RASTER_NATIVE
#include "host.h"
#define KH_AT(a) ((void *)(a))
#endif
#include "raster.h"

#pragma STDC FP_CONTRACT OFF /* the same result on every processor */
#include "crisp.h"

static Raster frame;
#ifdef KH_RASTER_NATIVE
static int one_by_one; /* KH_3D_SLOW=1, to compare */
#endif
static int width, height;
static const kh_u8 *tex_slot[4], *pal_slot[8];

/* The frame has two layers. The second one only matters under a pixel of the
   first that a polygon's edge covers in part (cover < 31): it keeps what
   shows through there, and the last pass mixes the two. */
#define ROOM (192 * KH_MAX_SCALE * KH_WIDTH * KH_MAX_SCALE + 8) /* 8 pixels are read at a time, beyond the end too */
typedef struct {
    kh_u32 color[ROOM]; /* BGR555, or 0x00BBGGRR (frame.fine) */
    kh_u8 alpha[ROOM];
    float depth[ROOM];
    kh_u8 id[ROOM];     /* polygon ID of the frontmost opaque pixel */
    kh_u8 trans[ROOM];  /* last translucent ID + 1, 0 none */
} Layer;
static Layer top, under;
static kh_u8 cover[ROOM];   /* of the first layer's opaque pixel, 31 whole */
static kh_u8 stencil[ROOM]; /* shadow volumes: bit 0 first layer, bit 1 second */

/* --- Textures ----------------------------------------------------------- */

static kh_u8 tex8(kh_u32 a)
{
    const kh_u8 *b = tex_slot[(a >> 17) & 3];
    return b ? b[a & 0x1FFFF] : 0;
}

static kh_u16 tex16(kh_u32 a)
{
    return (kh_u16)(tex8(a) | tex8(a + 1) << 8);
}

static kh_u16 pal16(kh_u32 a)
{
    const kh_u8 *b = pal_slot[(a >> 14) & 7];
    return b ? (kh_u16)(b[a & 0x3FFF] | b[(a & 0x3FFF) + 1] << 8) : 0;
}

/* Texel (x, y) of a texture: colour in bits 0-14, alpha 0-31 in *alpha. */
static kh_u16 texel(kh_u32 param, kh_u32 palbase, int x, int y, int *alpha)
{
    int format = (int)((param >> 26) & 7);
    int w = 8 << ((param >> 20) & 7);
    kh_u32 base = (param & 0xFFFF) << 3;
    kh_u32 pal = palbase << (format == 2 ? 3 : 4);
    int zero_clear = (param >> 29) & 1;
    kh_u32 i = (kh_u32)(y * w + x);
    int index;
    *alpha = 31;
    switch (format) {
    case 1: {
        kh_u8 b = tex8(base + i);
        int a = b >> 5;
        *alpha = a * 4 + a / 2;
        return pal16(pal + (kh_u32)(b & 31) * 2);
    }
    case 2:
        index = (tex8(base + i / 4) >> ((i & 3) * 2)) & 3;
        break;
    case 3:
        index = (tex8(base + i / 2) >> ((i & 1) * 4)) & 15;
        break;
    case 4:
        index = tex8(base + i);
        break;
    case 5: {
        kh_u32 block = (kh_u32)((y >> 2) * (w >> 2) + (x >> 2));
        kh_u32 addr = base + block * 4;
        kh_u32 word = (kh_u32)tex16(addr) | (kh_u32)tex16(addr + 2) << 16;
        int t = (int)((word >> ((y & 3) * 8 + (x & 3) * 2)) & 3);
        kh_u32 slot_off = addr & 0x1FFFF;
        kh_u32 info_addr = 0x20000 + slot_off / 2 + ((addr >> 17) == 2 ? 0x10000 : 0);
        kh_u16 info = tex16(info_addr);
        kh_u32 pa = pal + (kh_u32)(info & 0x3FFF) * 4;
        int mode = info >> 14;
        kh_u16 c0 = pal16(pa), c1 = pal16(pa + 2);
        if (t == 3 && mode < 2) {
            *alpha = 0;
            return 0;
        }
        if (t < 2 || mode == 2)
            return pal16(pa + (kh_u32)t * 2);
        if (mode == 0)
            return pal16(pa + 4);
        kh_u16 out = 0;
        for (int sh = 0; sh < 15; sh += 5) {
            int a0 = (c0 >> sh) & 31, a1 = (c1 >> sh) & 31, v;
            if (mode == 1)
                v = (a0 + a1) / 2;
            else
                v = t == 2 ? (a0 * 5 + a1 * 3) / 8 : (a0 * 3 + a1 * 5) / 8;
            out |= (kh_u16)(v << sh);
        }
        return out;
    }
    case 6: {
        kh_u8 b = tex8(base + i);
        *alpha = b >> 3;
        return pal16(pal + (kh_u32)(b & 7) * 2);
    }
    case 7: {
        kh_u16 c = tex16(base + i * 2);
        *alpha = c & 0x8000 ? 31 : 0;
        return c & 0x7FFF;
    }
    default:
        return 0x7FFF;
    }
    if (zero_clear && index == 0) {
        *alpha = 0;
        return 0;
    }
    return pal16(pal + (kh_u32)index * 2);
}

/* Texture sizes are powers of two (8 to 1024), so a mask wraps. */
static int wrap(int v, int size, int repeat, int flip)
{
    if (!repeat)
        return v < 0 ? 0 : v >= size ? size - 1 : v;
    if (flip) {
        v &= size * 2 - 1;
        return v >= size ? size * 2 - 1 - v : v;
    }
    return v & (size - 1);
}

/* --- Textures without steps ------------------------------------------------ */

/* Which corners of its texels a texture's slanted lines cut (crisp.h) is slow
   to find: it is kept, with the texel itself, from one frame to the next, as
   long as the texture's bytes and its palette are the same. Each texel is
   looked at the first time it is drawn; threads that meet there find the same.
   A texel: colour in bits 0-14, alpha in 16-20, then whether these are known,
   whether the corners are, and whether one is cut: 4 bits for each corner, kept
   apart since few texels have any. */
#define TEXEL_KNOWN (1u << 21)
#define CORNERS_KNOWN (1u << 22)
#define HAS_CUTS (1u << 23)
#define SHEETS 1024 /* a power of two */
#define TEXELS (3u << 20)

typedef unsigned long long Word;
typedef struct {
    kh_u32 param, palbase;
    Word sum;     /* of what it is made of */
    kh_u32 frame; /* when it was last checked */
    int w, h, repeat_s, repeat_t, flip_s, flip_t;
    int across;   /* w = 1 << across */
    kh_u32 *texels;
    kh_u16 *cuts;
    int made, made_crisp; /* by the graphics chip, for itself (raster_gpu.h) */
} Sheet;

static Sheet sheets[SHEETS];
static kh_u16 sheet_at[SHEETS * 2]; /* by a hash of the texture's parameters: its place + 1 */
static int sheet_count;
static kh_u32 texel_room[TEXELS];
static kh_u16 cut_room[TEXELS];
static kh_u32 texels_used, frame_number;
static const Sheet *sheet_of[MAX_POLYS]; /* each polygon's, 0 none */

/* Of the bytes at an address of a kind of slots, 8 at a time. */
static Word add_up(Word sum, const kh_u8 *const *slots, kh_u32 slot_size, kh_u32 mask, kh_u32 at, kh_u32 size)
{
    for (kh_u32 end = at + size; at < end; at += 8) {
        const kh_u8 *b = slots[at / slot_size & mask];
        Word w = b ? *(const Word *)(b + (at & (slot_size - 1) & ~7u)) : 0;
        sum = (sum ^ w) * 0x9E3779B97F4A7C15ull;
        sum ^= sum >> 29;
    }
    return sum;
}

static Word sum_of(const Sheet *t)
{
    static const kh_u8 bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const kh_u16 colors[8] = {0, 32, 4, 16, 256, 0, 8, 0};
    int format = (int)(t->param >> 26 & 7);
    kh_u32 base = (t->param & 0xFFFF) << 3, size = (kh_u32)(t->w * t->h) * bits[format] / 8;
    kh_u32 pal = t->palbase << (format == 2 ? 3 : 4);
    Word sum = add_up(t->param, tex_slot, 0x20000, 3, base, size);
    if (format == 5) { /* each block of 4 x 4 names its colours in slot 1 */
        kh_u32 info = 0x20000 + (base & 0x1FFFF) / 2 + ((base >> 17) == 2 ? 0x10000 : 0), last = 0;
        sum = add_up(sum, tex_slot, 0x20000, 3, info, size / 2);
        for (kh_u32 i = 0; i < size / 2; i += 2) {
            kh_u32 at = tex16(info + i) & 0x3FFF;
            last = at > last ? at : last;
        }
        return add_up(sum, pal_slot, 0x4000, 7, pal, last * 4 + 8);
    }
    return add_up(sum, pal_slot, 0x4000, 7, pal, colors[format] * 2u);
}

static void forget_sheets(void)
{
    sheet_count = 0;
    texels_used = 0;
    kh_memset(sheet_at, 0, sizeof sheet_at);
}

/* The texture of a polygon, ready to be drawn from; 0 when there is no room. */
static const Sheet *find_sheet(kh_u32 param, kh_u32 palbase)
{
    param &= 0x3FFFFFFF; /* not how its coordinates are made */
    kh_u32 at = (param ^ palbase * 0x9E3779B1u) * 0x85EBCA77u >> 16;
    Sheet *t;
    for (;; at++) {
        kh_u32 place = sheet_at[at &= SHEETS * 2 - 1];
        if (!place)
            break;
        t = &sheets[place - 1];
        if (t->param == param && t->palbase == palbase) {
            if (t->frame != frame_number) {
                Word sum = sum_of(t);
                if (sum != t->sum) {
                    kh_memset(t->texels, 0, (kh_u32)(t->w * t->h) * sizeof t->texels[0]);
                    t->made = 0;
                }
                t->sum = sum;
                t->frame = frame_number;
            }
            return t;
        }
    }
    int w = 8 << (param >> 20 & 7), h = 8 << (param >> 23 & 7);
    if (sheet_count == SHEETS || texels_used + (kh_u32)(w * h) > TEXELS)
        return 0;
    t = &sheets[sheet_count++];
    *t = (Sheet){param, palbase, 0, frame_number, w, h, param >> 16 & 1, param >> 17 & 1, param >> 18 & 1, param >> 19 & 1,
                 (int)(param >> 20 & 7) + 3, texel_room + texels_used, cut_room + texels_used};
    texels_used += (kh_u32)(w * h);
    t->sum = sum_of(t);
    kh_memset(t->texels, 0, (kh_u32)(w * h) * sizeof t->texels[0]);
    sheet_at[at] = (kh_u16)sheet_count;
    return t;
}

#ifdef KH_RASTER_NATIVE
#define SHEETS_KEPT 1 /* faster than to work the texels out again */
#else
#define SHEETS_KEPT frame.crisp
#endif

static void find_sheets(void)
{
    frame_number++;
    for (int tries = 0; tries < 2; tries++) {
        int missing = 0;
        for (int i = 0; i < frame.count; i++) {
            const Polygon *p = &((const Polygon *)KH_AT(frame.polygons))[i];
            sheet_of[i] = SHEETS_KEPT && (p->texparam >> 26 & 7) ? find_sheet(p->texparam, p->palbase) : 0;
            missing |= !sheet_of[i] && (p->texparam >> 26 & 7);
        }
        if (!SHEETS_KEPT || !missing)
            return;
        if (!tries)
            forget_sheets(); /* the textures of the rooms before */
    }
}

#ifdef KH_RASTER_NATIVE /* the corners are written before the texel says so */
#define LOOK(a) __atomic_load_n(a, __ATOMIC_ACQUIRE)
#define NOTE(a, v) __atomic_store_n(a, v, __ATOMIC_RELEASE)
#define LOOSE(a, v) __atomic_store_n(a, v, __ATOMIC_RELAXED)
#else
#define LOOK(a) (*(a))
#define NOTE(a, v) (*(a) = (v))
#define LOOSE(a, v) (*(a) = (v))
#endif

static inline int texel_place(const Sheet *t, int x, int y)
{
    return wrap(y, t->h, t->repeat_t, t->flip_t) << t->across | wrap(x, t->w, t->repeat_s, t->flip_s);
}

static inline kh_u32 known_texel(const Sheet *t, int place)
{
    kh_u32 v = LOOK(&t->texels[place]);
    if (!(v & TEXEL_KNOWN)) {
        int alpha;
        v = texel(t->param, t->palbase, place & (t->w - 1), place >> t->across, &alpha);
        v |= (kh_u32)alpha << 16 | TEXEL_KNOWN;
        NOTE(&t->texels[place], v);
    }
    return v;
}

/* As crisp.h looks at it: what is transparent is all alike. */
static unsigned seen_texel(const void *t, int x, int y)
{
    kh_u32 v = known_texel(t, texel_place(t, x, y)), alpha = v >> 16 & 31;
    return alpha ? fine_color(v) | alpha << 24 : 0;
}

static kh_u32 find_cuts(const Sheet *t, int place, kh_u32 v)
{
    int x = place & (t->w - 1), y = place >> t->across, cuts = 0;
    for (int i = 0; i < 4; i++)
        cuts |= kh_cut(seen_texel, t, x, y, i & 1 ? 1 : -1, i & 2 ? 1 : -1) << i * 4;
    v |= CORNERS_KNOWN;
    if (cuts) {
        LOOSE(&t->cuts[place], (kh_u16)cuts);
        v |= HAS_CUTS;
    }
    NOTE(&t->texels[place], v);
    return v;
}

/* The colour at (s, t) of a texture: its texel's, or beyond a slanted line the
   neighbour's. Not near: the pixels are farther apart than the texels, and the
   lines would not be seen. */
static kh_u16 sheet_color(const Sheet *sheet, float s, float t, int near, int *alpha)
{
    int x = (int)(s >= 0 ? s : s - 1), y = (int)(t >= 0 ? t : t - 1);
    int place = texel_place(sheet, x, y);
    kh_u32 v = known_texel(sheet, place);
    if (near) {
        if (!(v & CORNERS_KNOWN))
            v = find_cuts(sheet, place, v);
        if (v & HAS_CUTS) {
            /* The nearest corner, or the flat or steep line of the one beside
               it. In a mirrored copy of the texture they are mirrored too. */
            float p = s - x, q = t - y;
            int right = p > 0.5f, down = q > 0.5f, cuts = sheet->cuts[place];
            int mirror = (sheet->repeat_s && sheet->flip_s && (x & sheet->w) ? 1 : 0)
                         | (sheet->repeat_t && sheet->flip_t && (y & sheet->h) ? 2 : 0);
            p = right ? p : 1 - p;
            q = down ? q : 1 - q;
            int corner = right | down << 1, cut = cuts >> (corner ^ mirror) * 4 & 15;
            if (!kh_beyond(cut, p, q)) {
                cut = cuts >> (corner ^ mirror ^ 1) * 4 & 15;
                if ((cut & KH_CUT_FLAT) && q + (1 - p) / 2 > 1) {
                    right ^= 1;
                } else {
                    cut = cuts >> (corner ^ mirror ^ 2) * 4 & 15;
                    if ((cut & KH_CUT_STEEP) && (1 - q) / 2 + p > 1)
                        down ^= 1;
                    else
                        cut = 0;
                }
            }
            if (cut)
                v = known_texel(sheet, cut & KH_CUT_BELOW ? texel_place(sheet, x, y + (down ? 1 : -1))
                                                          : texel_place(sheet, x + (right ? 1 : -1), y));
        }
    }
    *alpha = (int)(v >> 16 & 31);
    return v & 0x7FFF;
}

/* --- Rendering ------------------------------------------------------------ */

/* Two colours, a and b parts of 32. */
static kh_u32 weigh(kh_u32 c, int a, kh_u32 d, int b)
{
    if (frame.fine) /* two channels at a time */
        return (((c & 0xFF00FF) * (kh_u32)a + (d & 0xFF00FF) * (kh_u32)b) >> 5 & 0xFF00FF)
               | (((c & 0xFF00) * (kh_u32)a + (d & 0xFF00) * (kh_u32)b) >> 5 & 0xFF00);
    kh_u32 out = 0;
    for (int sh = 0; sh < 15; sh += 5)
        out |= ((c >> sh & 31) * (kh_u32)a + (d >> sh & 31) * (kh_u32)b) >> 5 << sh;
    return out;
}

static int byte(float v) /* of 0-63 */
{
    int i = (int)(v * (255.0f / 63) + 0.5f);
    return i < 0 ? 0 : i > 255 ? 255 : i;
}

/* As shade() below, with colours of 8 bits a channel all the way. */
static void shade_fine(const Polygon *p, const Sheet *sheet, float r, float g, float b, float s, float t, int near, int *out_color, int *out_alpha)
{
    int c[3] = {byte(r), byte(g), byte(b)};
    int alpha = (int)((p->attr >> 16) & 31);
    if (!alpha)
        alpha = 31;
    int mode = (int)((p->attr >> 4) & 3);
    kh_u16 disp3d = frame.control;
    if (mode == 2) {
        kh_u32 tone = fine_color(frame.toon[c[0] >> 3]);
        for (int i = 0; i < 3; i++) {
            int more = (int)(tone >> i * 8 & 255) + (disp3d & 2 ? c[i] : 0);
            c[i] = more > 255 ? 255 : more;
        }
    }
    int format = (int)((p->texparam >> 26) & 7);
    if (format && (disp3d & 1)) {
        int w = 8 << ((p->texparam >> 20) & 7), h = 8 << ((p->texparam >> 23) & 7);
        int x = wrap((int)(s >= 0 ? s : s - 1), w, (p->texparam >> 16) & 1, (p->texparam >> 18) & 1);
        int y = wrap((int)(t >= 0 ? t : t - 1), h, (p->texparam >> 17) & 1, (p->texparam >> 19) & 1);
        int ta;
        kh_u32 texture = fine_color(sheet ? sheet_color(sheet, s, t, near, &ta) : texel(p->texparam, p->palbase, x, y, &ta));
        for (int i = 0; i < 3; i++) {
            int of = (int)(texture >> i * 8 & 255);
            c[i] = mode == 1 ? (of * ta + c[i] * (31 - ta)) / 31 : ((of + 1) * (c[i] + 1) - 1) >> 8;
        }
        if (mode != 1)
            alpha = ((ta + 1) * (alpha + 1) - 1) >> 5;
    }
    *out_color = c[0] | c[1] << 8 | c[2] << 16;
    *out_alpha = alpha;
}

static void shade(const Polygon *p, const Sheet *sheet, float r, float g, float b, float s, float t, int near, int *out_color, int *out_alpha)
{
    int ir = (int)r, ig = (int)g, ib = (int)b; /* 0..63 */
    if (ir > 63) ir = 63;
    if (ig > 63) ig = 63;
    if (ib > 63) ib = 63;
    if (ir < 0) ir = 0;
    if (ig < 0) ig = 0;
    if (ib < 0) ib = 0;
    int alpha = (int)((p->attr >> 16) & 31);
    if (!alpha)
        alpha = 31; /* wireframe: drawn as its outline only */
    int mode = (int)((p->attr >> 4) & 3);
    kh_u16 disp3d = frame.control;
    if (mode == 2) {
        kh_u16 tc = frame.toon[ir >> 1];
        int tr = (tc & 31) * 2, tg = ((tc >> 5) & 31) * 2, tb = ((tc >> 10) & 31) * 2;
        if (disp3d & 2) { /* highlight: vertex colour plus the table */
            ir += tr; ig += tg; ib += tb;
            if (ir > 63) ir = 63;
            if (ig > 63) ig = 63;
            if (ib > 63) ib = 63;
        } else {
            ir = tr; ig = tg; ib = tb;
        }
    }
    int format = (int)((p->texparam >> 26) & 7);
    if (format && (disp3d & 1)) {
        int w = 8 << ((p->texparam >> 20) & 7), h = 8 << ((p->texparam >> 23) & 7);
        int x = wrap((int)(s >= 0 ? s : s - 1), w, (p->texparam >> 16) & 1, (p->texparam >> 18) & 1);
        int y = wrap((int)(t >= 0 ? t : t - 1), h, (p->texparam >> 17) & 1, (p->texparam >> 19) & 1);
        int ta;
        kh_u16 tc = sheet ? sheet_color(sheet, s, t, near, &ta) : texel(p->texparam, p->palbase, x, y, &ta);
        int tr = (tc & 31) * 2 + ((tc & 31) > 0), tg = ((tc >> 5) & 31) * 2 + (((tc >> 5) & 31) > 0),
            tb = ((tc >> 10) & 31) * 2 + (((tc >> 10) & 31) > 0);
        if (mode == 1) { /* decal */
            ir = (tr * ta + ir * (31 - ta)) / 31;
            ig = (tg * ta + ig * (31 - ta)) / 31;
            ib = (tb * ta + ib * (31 - ta)) / 31;
        } else { /* modulation (toon and highlight modulate too) */
            ir = ((tr + 1) * (ir + 1) - 1) >> 6;
            ig = ((tg + 1) * (ig + 1) - 1) >> 6;
            ib = ((tb + 1) * (ib + 1) - 1) >> 6;
            alpha = ((ta + 1) * (alpha + 1) - 1) >> 5;
        }
    }
    *out_color = (ir >> 1) | (ig >> 1) << 5 | (ib >> 1) << 10;
    *out_alpha = alpha;
}

/* A line of a layer, and of the frame. */
typedef struct {
    kh_u32 *color;
    kh_u8 *alpha;
    float *depth;
    kh_u8 *id, *trans;
} Row;

typedef struct {
    Row top, under;
    kh_u8 *cover, *stencil;
} Line;

static Row row_of(Layer *l, int y)
{
    int at = y * width;
    Row r = {l->color + at, l->alpha + at, l->depth + at, l->id + at, l->trans + at};
    return r;
}

static Line line_of(int y)
{
    Line on = {row_of(&top, y), row_of(&under, y), cover + y * width, stencil + y * width};
    on.top.alpha = (kh_u8 *)KH_AT(frame.alpha) + y * width; /* straight where they go */
    if (frame.fine)
        on.top.color = (kh_u32 *)KH_AT(frame.color) + y * width;
    return on;
}

typedef struct {
    int id, mode, update_depth, depth_equal, alpha_test, alpha_ref, blending;
} Rules;

static int depth_passes(const Rules *u, float depth, float stored)
{
    return u->depth_equal ? depth <= stored + 0x200 && depth >= stored - 0x200 : depth < stored;
}

/* A translucent pixel over a layer. */
static void blend(const Row *l, int x, const Rules *u, int color, int alpha, float depth)
{
    if (l->trans[x] == u->id + 1)
        return;
    l->trans[x] = (kh_u8)(u->id + 1);
    int da = l->alpha[x];
    if (u->blending && da) {
        color = (int)weigh((kh_u32)color, alpha + 1, l->color[x], 31 - alpha);
        alpha = alpha > da ? alpha : da;
    }
    l->color[x] = (kh_u32)color;
    l->alpha[x] = (kh_u8)alpha;
    if (u->update_depth)
        l->depth[x] = depth;
}

static void put(const Row *l, int x, int id, int color, float depth)
{
    l->color[x] = (kh_u32)color;
    l->alpha[x] = 31;
    l->depth[x] = depth;
    l->id[x] = (kh_u8)id;
    l->trans[x] = 0;
}

/* One polygon pixel; covered: how much of it the polygon covers, 0-31. */
static void pixel(const Rules *u, const Line *on, int x, int color, int alpha, float depth, int covered)
{
    int first = depth_passes(u, depth, on->top.depth[x]);
    int partial = on->cover[x] < 31;
    if (u->mode == 3) {
        /* A shadow's pixel shows where the mask left the stencil, but not on
           the object that casts it (same ID). */
        first = first && (on->stencil[x] & 1) && on->top.id[x] != u->id;
        if (first)
            blend(&on->top, x, u, color, alpha, depth);
        if (partial && (on->stencil[x] & 2) && on->under.id[x] != u->id && depth_passes(u, depth, on->under.depth[x]))
            blend(&on->under, x, u, color, alpha, depth);
        return;
    }
    if (alpha < 31) {
        if (first)
            blend(&on->top, x, u, color, alpha, depth);
        if (partial && depth_passes(u, depth, on->under.depth[x]))
            blend(&on->under, x, u, color, alpha, depth);
        return;
    }
    if (first) {
        if (covered < 31) {
            on->under.color[x] = on->top.color[x];
            on->under.alpha[x] = on->top.alpha[x];
            on->under.depth[x] = on->top.depth[x];
            on->under.id[x] = on->top.id[x];
            on->under.trans[x] = on->top.trans[x];
        }
        on->cover[x] = (kh_u8)covered;
        put(&on->top, x, u->id, color, depth);
    } else if (partial && depth_passes(u, depth, on->under.depth[x])) {
        put(&on->under, x, u->id, color, depth);
    }
}

static int ceil_int(float v)
{
    int i = (int)v;
    return i < v ? i + 1 : i;
}

static int floor_int(float v)
{
    int i = (int)v;
    return i > v ? i - 1 : i;
}

/* How much of a pixel lies inside all the sides, from 16 points of it. */
static float part_of_pixel(const float *nx, const float *ny, const float *nc, int sides, int x, int y)
{
    int inside = 0;
    for (int k = 0; k < 16; k++) {
        float px = x + ((k & 3) + 0.5f) / 4, py = y + ((k >> 2) + 0.5f) / 4;
        int i = 0;
        while (i < sides && nx[i] * px + ny[i] * py + nc[i] >= 0.5f)
            i++;
        inside += i == sides;
    }
    return inside / 16.0f;
}

/* A polygon on a line. */
typedef struct {
    const Polygon *p;
    const Sheet *sheet;
    const Rules *u;
    const Line *on;
    const float *l, *r; /* at its two ends: depth, then 1 / w and what is divided by w: r, g, b, s, t */
    float xl, span;
    /* On the side itself a texture coordinate may be the texture's size, which
       wraps to its other end: the values are taken just inside. */
    float inside;
    float cy;
    const float *nx, *ny, *nc; /* the sides, when smooth */
    int sides, smooth, whole0, whole1, mask;
} Span;

static void draw_pixel(const Span *a, int x)
{
    const Polygon *p = a->p;
    const Rules *u = a->u;
    const Line *on = a->on;
    const float *L = a->l, *R = a->r;
    int covered = 31, corner = 0;
    if (a->smooth && (x < a->whole0 || x >= a->whole1)) {
        float part = 1;
        for (int i = 0; i < a->sides; i++) {
            float e = a->nx[i] * (x + 0.5f) + a->ny[i] * a->cy + a->nc[i];
            if (e < 1)
                part -= 1 - e;
        }
        /* Where several polygons meet at a point, each has but a corner of the
           pixel, which this sum gives up. Drawn larger, the hole this leaves
           shows. */
        corner = part <= 0 && frame.scale > 1;
        if (corner)
            part = part_of_pixel(a->nx, a->ny, a->nc, a->sides, x, (int)a->cy);
        covered = part <= 0 ? -1 : (int)(part * 32) - (part >= 1);
        if (covered < 0)
            return;
    }
    float f = a->span > 0 ? (x + 0.5f - a->xl) / a->span : 0;
    if (f < a->inside) f = a->inside;
    if (f > 1 - a->inside) f = 1 - a->inside;
    float iw = L[1] + (R[1] - L[1]) * f;
    float depth;
    if (p->wbuffer)
        depth = 4096.0f / iw * 1.0f; /* w in 1/4096 units, like the hardware's W value */
    else
        depth = L[0] + (R[0] - L[0]) * f;
    if (a->mask) {
        if (!depth_passes(u, depth, on->top.depth[x]))
            on->stencil[x] |= 1;
        if (on->cover[x] < 31 && !depth_passes(u, depth, on->under.depth[x]))
            on->stencil[x] |= 2;
        return;
    }
    if (!depth_passes(u, depth, on->top.depth[x])
        && (on->cover[x] == 31 || !depth_passes(u, depth, on->under.depth[x])))
        return;
    if (u->mode == 3 && !on->stencil[x])
        return;
    float wv = 1.0f / iw;
    float r = (L[2] + (R[2] - L[2]) * f) * wv, g = (L[3] + (R[3] - L[3]) * f) * wv,
          b = (L[4] + (R[4] - L[4]) * f) * wv;
    float s = (L[5] + (R[5] - L[5]) * f) * wv, t = (L[6] + (R[6] - L[6]) * f) * wv;
    int color, alpha, near = 0;
    if (frame.crisp && a->span > 0) { /* how far apart the texture's points are from a pixel to the next */
        float step = wv / a->span, ds = ((R[5] - L[5]) - s * (R[1] - L[1])) * step, dt = ((R[6] - L[6]) - t * (R[1] - L[1])) * step;
        near = ds < 1 && ds > -1 && dt < 1 && dt > -1;
    }
    (frame.fine ? shade_fine : shade)(p, a->sheet, r, g, b, s, t, near, &color, &alpha);
    if (!alpha || (u->alpha_test && alpha <= u->alpha_ref))
        return;
    if (alpha < 31 && covered < 16)
        return; /* a translucent texel: its pixel's centre is outside */
    if (corner && on->cover[x] < 31) {
        /* Two layers cannot hold every corner: it takes the second one if it
           fills a fair share of what the first leaves. */
        if (covered * 4 >= 31 - on->cover[x] && depth_passes(u, depth, on->under.depth[x]))
            put(&on->under, x, u->id, color, depth);
        return;
    }
    pixel(u, on, x, color, alpha, depth, covered);
}

#ifdef KH_RASTER_NATIVE
/* The same, 8 pixels at a time. Each operation is the one above, in the same
   order, so that the picture is the same too. */
typedef float Floats __attribute__((vector_size(32)));
typedef int Ints __attribute__((vector_size(32)));
typedef kh_u32 Words __attribute__((vector_size(32)));
typedef kh_u8 Bytes __attribute__((vector_size(8)));

static inline Ints choose(Ints which, Ints a, Ints b)
{
    return (which & a) | (~which & b);
}

static inline Floats choose_f(Ints which, Floats a, Floats b)
{
    return (Floats)choose(which, (Ints)a, (Ints)b);
}

static inline Ints within(Ints v, int most) /* 0..most */
{
    v = choose(v < 0, (Ints){0}, v);
    return choose(v > most, (Ints){0} + most, v);
}

static inline Ints wrap_all(Ints v, int size, int repeat, int flip)
{
    if (!repeat)
        return within(v, size - 1);
    if (flip) {
        v &= size * 2 - 1;
        return choose(v >= size, size * 2 - 1 - v, v);
    }
    return v & (size - 1);
}

static inline Ints over_31(Ints v) /* v / 31, up to 255 * 31 */
{
    return (v * 33826) >> 20;
}

static inline kh_u32 bits_of(Ints which) /* a bit for each that is set */
{
    Bytes b = __builtin_convertvector(which, Bytes);
    return (kh_u32)(((*(Word *)&b & 0x8040201008040201ull) * 0x0101010101010101ull) >> 56);
}

static inline Ints all_pass(const Rules *u, Floats depth, Floats stored)
{
    return u->depth_equal ? (depth <= stored + 0x200) & (depth >= stored - 0x200) : depth < stored;
}

/* As weigh(). */
static inline Words weigh_all(Words c, Words a, Words d, Words b)
{
    if (frame.fine)
        return (((c & 0xFF00FF) * a + (d & 0xFF00FF) * b) >> 5 & 0xFF00FF) | (((c & 0xFF00) * a + (d & 0xFF00) * b) >> 5 & 0xFF00);
    Words out = {0};
    for (int sh = 0; sh < 15; sh += 5)
        out |= ((c >> sh & 31) * a + (d >> sh & 31) * b) >> 5 << sh;
    return out;
}

static inline Ints lanes_of(kh_u32 bits)
{
    static const Ints each = {1, 2, 4, 8, 16, 32, 64, 128};
    return ((Ints){0} + (int)bits & each) != 0;
}

static inline Ints bytes_at(const kh_u8 *from)
{
    Bytes b;
    __builtin_memcpy(&b, from, sizeof b);
    return __builtin_convertvector(b, Ints);
}

static inline void bytes_to(kh_u8 *to, Ints v)
{
    Bytes b = __builtin_convertvector(v, Bytes);
    __builtin_memcpy(to, &b, sizeof b);
}

/* As blend() where translucent, as put() where solid; the others stay. */
static void lay_all(const Row *l, const Rules *u, Ints color, Ints alpha, Floats depth, kh_u32 translucent, kh_u32 solid)
{
    Ints puts = lanes_of(solid), trans = bytes_at(l->trans), blends = lanes_of(translucent) & (trans != u->id + 1), was_color;
    Ints old = bytes_at(l->alpha), any = puts | blends;
    Floats was_depth;
    __builtin_memcpy(&was_color, l->color, sizeof was_color);
    if (u->blending && translucent) {
        Ints over = blends & (old != 0);
        color = choose(over, (Ints)weigh_all((Words)color, (Words)alpha + 1, (Words)was_color, 31 - (Words)alpha), color);
        alpha = choose(over & (old > alpha), old, alpha);
    }
    color = choose(any, color, was_color);
    __builtin_memcpy(l->color, &color, sizeof color);
    bytes_to(l->alpha, choose(any, alpha, old));
    bytes_to(l->trans, choose(puts, (Ints){0}, choose(blends, (Ints){0} + (u->id + 1), trans)));
    Ints deep = u->update_depth ? any : puts;
    __builtin_memcpy(&was_depth, l->depth, sizeof was_depth);
    depth = choose_f(deep, depth, was_depth);
    __builtin_memcpy(l->depth, &depth, sizeof depth);
    if (solid)
        bytes_to(l->id, choose(puts, (Ints){0} + u->id, bytes_at(l->id)));
}

static void draw_pixels(const Span *a, int from, int to)
{
    const Polygon *p = a->p;
    const Sheet *sheet = a->sheet;
    const Rules *u = a->u;
    const Line *on = a->on;
    const float *L = a->l;
    float D[7];
    for (int i = 0; i < 7; i++)
        D[i] = a->r[i] - L[i];
    int textured = (p->texparam >> 26 & 7) && (frame.control & 1), whole_alpha = (int)(p->attr >> 16 & 31);
    int most = frame.fine ? 255 : 63;
    static const Floats count = {0, 1, 2, 3, 4, 5, 6, 7};
    for (int x = from; x < to; x += 8) {
        kh_u32 lanes = to - x >= 8 ? 255 : (1u << (to - x)) - 1;
        Floats stored, f = (count + (float)x + 0.5f - a->xl) / a->span;
        f = choose_f(f < a->inside, (Floats){0} + a->inside, f);
        f = choose_f(f > 1 - a->inside, (Floats){0} + (1 - a->inside), f);
        Floats iw = L[1] + D[1] * f;
        Floats depth = p->wbuffer ? 4096.0f / iw : L[0] + D[0] * f;
        __builtin_memcpy(&stored, on->top.depth + x, sizeof stored);
        kh_u32 first = lanes & bits_of(all_pass(u, depth, stored)), seen = first;
        if (first != lanes) { /* behind; is there something to do in the second layer? */
            Word covers;
            __builtin_memcpy(&covers, on->cover + x, 8);
            if (covers != 0x1F1F1F1F1F1F1F1Full) {
                __builtin_memcpy(&stored, on->under.depth + x, sizeof stored);
                Ints part = __builtin_convertvector(*(Bytes *)&covers, Ints) < 31;
                seen |= lanes & bits_of(all_pass(u, depth, stored) & part);
            }
            if (!seen)
                continue;
        }
        Ints covered = (Ints){0} + 31;
        kh_u32 whole = 255;
        if (a->smooth && (x < a->whole0 || x + 8 > a->whole1)) {
            Ints here = __builtin_convertvector(count, Ints) + x, crossed = (here < a->whole0) | (here >= a->whole1);
            Floats part = (Floats){0} + 1;
            for (int i = 0; i < a->sides; i++) {
                Floats e = a->nx[i] * (count + (float)x + 0.5f) + a->ny[i] * a->cy + a->nc[i];
                part -= (Floats)((Ints)(1 - e) & (e < 1));
            }
            kh_u32 corners = seen & bits_of((part <= 0) & crossed);
            seen &= ~corners;
            for (; corners && frame.scale > 1; corners &= corners - 1)
                draw_pixel(a, x + __builtin_ctz(corners));
            if (!seen)
                continue;
            covered = choose(crossed, __builtin_convertvector(part * 32, Ints) + (part >= 1), covered);
            whole = bits_of(covered == 31);
        }
        Floats wv = 1.0f / iw;
        Ints c[3], alpha = (Ints){0} + whole_alpha;
        for (int i = 0; i < 3; i++) {
            Floats v = (L[2 + i] + D[2 + i] * f) * wv;
            c[i] = within(__builtin_convertvector(frame.fine ? v * (255.0f / 63) + 0.5f : v, Ints), most);
        }
        if (u->mode == 2)
            for (int k = 0; k < 8; k++) {
                kh_u32 tone = frame.toon[c[0][k] >> (frame.fine ? 3 : 1)];
                if (frame.fine)
                    tone = fine_color(tone);
                for (int i = 0; i < 3; i++) {
                    int more = (frame.fine ? (int)(tone >> i * 8 & 255) : (int)(tone >> i * 5 & 31) * 2) + (frame.control & 2 ? c[i][k] : 0);
                    c[i][k] = more > most ? most : more;
                }
            }
        if (textured) {
            Floats s = (L[5] + D[5] * f) * wv, t = (L[6] + D[6] * f) * wv;
            Ints tx = wrap_all(__builtin_convertvector(choose_f(s >= 0, s, s - 1), Ints), sheet->w, sheet->repeat_s, sheet->flip_s);
            Ints ty = wrap_all(__builtin_convertvector(choose_f(t >= 0, t, t - 1), Ints), sheet->h, sheet->repeat_t, sheet->flip_t);
            Ints place = ty << sheet->across | tx, v;
            kh_u32 cut = 0, unknown = 0;
            for (int k = 0; k < 8; k++) {
                kh_u32 texel = seen >> k & 1 ? LOOK(&sheet->texels[place[k]]) : TEXEL_KNOWN | CORNERS_KNOWN;
                v[k] = (int)texel;
            }
            unknown = seen & bits_of((v & (int)TEXEL_KNOWN) == 0);
            for (; unknown; unknown &= unknown - 1) {
                int k = __builtin_ctz(unknown);
                v[k] = (int)known_texel(sheet, place[k]);
            }
            if (frame.crisp && (cut = seen & bits_of((v & (int)(CORNERS_KNOWN | HAS_CUTS)) != (int)CORNERS_KNOWN))) {
                Floats step = wv / a->span, ds = (D[5] - s * D[1]) * step, dt = (D[6] - t * D[1]) * step;
                cut &= bits_of((ds < 1) & (ds > -1) & (dt < 1) & (dt > -1));
                for (; cut; cut &= cut - 1) {
                    int k = __builtin_ctz(cut), ta;
                    kh_u32 made = sheet_color(sheet, s[k], t[k], 1, &ta);
                    v[k] = (int)(made | (kh_u32)ta << 16);
                }
            }
            Ints ta = v >> 16 & 31;
            for (int i = 0; i < 3; i++) {
                Ints of = v >> i * 5 & 31;
                of = frame.fine ? of << 3 | of >> 2 : of * 2 - (of > 0);
                c[i] = u->mode == 1 ? over_31(of * ta + c[i] * (31 - ta)) : ((of + 1) * (c[i] + 1) - 1) >> (frame.fine ? 8 : 6);
            }
            if (u->mode != 1)
                alpha = ((ta + 1) * (alpha + 1) - 1) >> 5;
        }
        Ints color = frame.fine ? c[0] | c[1] << 8 | c[2] << 16 : c[0] >> 1 | (c[1] >> 1) << 5 | (c[2] >> 1) << 10;
        kh_u32 solid = first & whole & bits_of(alpha == 31);
        if (u->alpha_test && u->alpha_ref == 31)
            continue;
        if (solid == 255) {
            __builtin_memcpy(on->top.color + x, &color, sizeof color);
            __builtin_memcpy(on->top.depth + x, &depth, sizeof depth);
            __builtin_memset(on->top.alpha + x, 31, 8);
            __builtin_memset(on->top.id + x, u->id, 8);
            __builtin_memset(on->top.trans + x, 0, 8);
            __builtin_memset(on->cover + x, 31, 8);
            continue;
        }
        if (x + 8 <= width) { /* else the next line would be written to, which may be another thread's */
            Ints covers = bytes_at(on->cover + x), drawn = (alpha > 0) & (covered >= 16);
            if (u->alpha_test)
                drawn &= alpha > u->alpha_ref;
            kh_u32 translucent = first & bits_of(drawn & (alpha < 31) & (covers == 31));
            if (translucent | solid) {
                Row here = {on->top.color + x, on->top.alpha + x, on->top.depth + x, on->top.id + x, on->top.trans + x};
                lay_all(&here, u, color, alpha, depth, translucent, solid);
                if (solid)
                    bytes_to(on->cover + x, choose(lanes_of(solid), (Ints){0} + 31, covers));
                seen &= ~(translucent | solid);
            }
        }
        for (kh_u32 left = seen; left; left &= left - 1) {
            int k = __builtin_ctz(left), opaque = alpha[k];
            if (solid >> k & 1) {
                on->cover[x + k] = 31;
                put(&on->top, x + k, u->id, color[k], depth[k]);
            } else if (opaque && !(u->alpha_test && opaque <= u->alpha_ref) && (opaque == 31 || covered[k] >= 16)) {
                pixel(u, on, x + k, color[k], opaque, depth[k], covered[k]);
            }
        }
    }
}
#endif

/* The part of a polygon on lines from..to-1; *masking: the last polygon was a
   shadow mask. */
static void draw_polygon(const Polygon *p, const Sheet *sheet, int from, int to, int *masking)
{
    int n = p->count;
    int wire = !((p->attr >> 16) & 31);
    kh_u16 disp3d = frame.control;
    Rules u;
    u.id = (int)((p->attr >> 24) & 63);
    u.mode = (int)((p->attr >> 4) & 3);
    u.depth_equal = (p->attr >> 14) & 1;
    u.update_depth = !p->translucent || ((p->attr >> 11) & 1);
    u.alpha_test = (disp3d >> 2) & 1;
    u.blending = (disp3d >> 3) & 1;
    u.alpha_ref = frame.alpha_ref & 31;
    /* A shadow volume comes twice: its mask (ID 0) marks where the volume's
       far side is behind what is drawn, then the shadow itself fills those
       pixels its near side is in front of. A new mask starts afresh. */
    int mask = u.mode == 3 && u.id == 0;
    if (mask && !*masking)
        kh_memset(stencil + from * width, 0, (kh_u32)((to - from) * width));
    *masking = mask;
    if (p->ymax < from - 1 || p->ymin > to + 1)
        return;

    /* Anti-aliasing: every pixel the polygon touches is drawn, with the part
       of it inside. For each side, e = nx * x + ny * y + c is the part of the
       pixel centred on (x, y) inside that side, between 0 and 1. */
    int smooth = (disp3d >> 4 & 1) && !wire && ((p->attr >> 16) & 31) == 31 && u.mode != 3;
    float nx[MAX_POLY_VERTS], ny[MAX_POLY_VERTS], nc[MAX_POLY_VERTS];
    int sides = 0;
    if (smooth) {
        float area = 0;
        for (int i = 0; i < n; i++) {
            const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
            area += a->x * b->y - b->x * a->y;
        }
        if (area > -0.02f && area < 0.02f)
            return;
        float turn = area < 0 ? -1.0f : 1.0f;
        for (int i = 0; i < n; i++) {
            const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
            float dx = (b->x - a->x) * turn, dy = (b->y - a->y) * turn;
            float len = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            if (len < 1.0f / 1024)
                continue;
            nx[sides] = -dy / len;
            ny[sides] = dx / len;
            nc[sides] = 0.5f - (nx[sides] * a->x + ny[sides] * a->y);
            sides++;
        }
    }
#ifdef KH_RASTER_NATIVE
    int quick = !wire && !mask && u.mode != 3 && (sheet || !(p->texparam >> 26 & 7)) && !one_by_one;
#endif
    int ymin = smooth ? floor_int(p->ymin) : (int)(p->ymin + 0.5f);
    int ymax = smooth ? ceil_int(p->ymax) : (int)(p->ymax + 0.5f);
    if (ymin < 0) ymin = 0;
    if (ymax > height) ymax = height;
    for (int y = ymin < from ? from : ymin; y < ymax && y < to; y++) {
        Line line = line_of(y);
        const Line *on = &line;
        float cy = y + 0.5f, at = cy;
        if (smooth) { /* a line the polygon only touches: its values on the side */
            float in = (p->ymax - p->ymin) * 0.01f;
            if (at < p->ymin + in) at = p->ymin + in;
            if (at > p->ymax - in) at = p->ymax - in;
        }
        /* Span of the convex polygon on this line. */
        float xl = 1e9f, xr = -1e9f;
        int el = -1, er = -1;
        float fl = 0, fr = 0;
        for (int i = 0; i < n; i++) {
            const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
            if ((a->y <= at) == (b->y <= at))
                continue;
            float f = (at - a->y) / (b->y - a->y);
            float x = a->x + (b->x - a->x) * f;
            if (x < xl) { xl = x; el = i; fl = f; }
            if (x > xr) { xr = x; er = i; fr = f; }
        }
        if (el < 0 || er < 0)
            continue;
        const ScreenVertex *la = &p->v[el], *lb = &p->v[(el + 1) % n];
        const ScreenVertex *ra = &p->v[er], *rb = &p->v[(er + 1) % n];
#define EDGE(a, b, f, field) ((a)->field + ((b)->field - (a)->field) * (f))
        float L[7] = {EDGE(la, lb, fl, depth), EDGE(la, lb, fl, iw), EDGE(la, lb, fl, r), EDGE(la, lb, fl, g),
                      EDGE(la, lb, fl, b), EDGE(la, lb, fl, s), EDGE(la, lb, fl, t)};
        float R[7] = {EDGE(ra, rb, fr, depth), EDGE(ra, rb, fr, iw), EDGE(ra, rb, fr, r), EDGE(ra, rb, fr, g),
                      EDGE(ra, rb, fr, b), EDGE(ra, rb, fr, s), EDGE(ra, rb, fr, t)};
#undef EDGE
        int x0 = (int)(xl + 0.5f), x1 = (int)(xr + 0.5f);
        int whole0 = 0, whole1 = width; /* pixels no side crosses */
        if (smooth) {
            /* e > 0 on the pixels touched, e >= 1 on the whole ones. */
            float lo = -1e9f, hi = 1e9f, wlo = -1e9f, whi = 1e9f;
            int none = 0;
            for (int i = 0; i < sides; i++) {
                float e = ny[i] * cy + nc[i];
                if (nx[i] > 1e-6f) {
                    float a = -e / nx[i], b = (1 - e) / nx[i];
                    if (a > lo) lo = a;
                    if (b > wlo) wlo = b;
                } else if (nx[i] < -1e-6f) {
                    float a = -e / nx[i], b = (1 - e) / nx[i];
                    if (a < hi) hi = a;
                    if (b < whi) whi = b;
                } else {
                    none |= e <= 0;
                    if (e < 1)
                        whi = -1e9f;
                }
            }
            if (none || lo > width || hi < 0)
                continue;
            if (lo < 0) lo = 0;
            if (hi > width) hi = width;
            x0 = ceil_int(lo - 0.5f);
            x1 = floor_int(hi - 0.5f) + 1;
            whole0 = wlo < 0 ? 0 : wlo > width ? width : ceil_int(wlo - 0.5f);
            whole1 = whi < 0 ? 0 : whi > width ? width : floor_int(whi - 0.5f) + 1;
        }
        if (x0 < 0) x0 = 0;
        if (x1 > width) x1 = width;
        Span on_line = {p, sheet, &u, on, L, R, xl, xr - xl, smooth ? 0.01f : 0, cy, nx, ny, nc, sides, smooth, whole0, whole1, mask};
#ifdef KH_RASTER_NATIVE
        if (quick) {
            draw_pixels(&on_line, x0, x1);
            continue;
        }
#endif
        for (int x = x0; x < x1; x++)
            if (!wire || x == x0 || x == x1 - 1 || y == ymin || y == ymax - 1)
                draw_pixel(&on_line, x);
    }
}

/* Mix the two layers where a side covers a pixel in part. With nothing under
   it, the pixel keeps its colour and takes the part as its alpha, for the 2D
   layers behind. */
static void mix_layers(int from, int to)
{
    for (int y = from; y < to; y++) {
        Line line = line_of(y);
        const Line *on = &line;
        for (int x = 0; x < width; x++) {
            Word covers;
            while (x <= width - 8 && (__builtin_memcpy(&covers, on->cover + x, 8), covers == 0x1F1F1F1F1F1F1F1Full))
                x += 8;
            if (x >= width)
                break;
            int c = on->cover[x];
            if (c == 31)
                continue;
            int ta = on->top.alpha[x], ua = on->under.alpha[x];
            if (ua)
                on->top.color[x] = weigh(on->top.color[x], c + 1, on->under.color[x], 31 - c);
            on->top.alpha[x] = (kh_u8)((ta * (c + 1) + ua * (31 - c)) >> 5);
        }
    }
}

/* --- A frame --------------------------------------------------------------- */

static const Polygon *list;
static const kh_u16 *order;
static Polygon larger[MAX_POLYS]; /* the list, at the scale asked for */

static void kh_raster_begin(const Raster *r)
{
    frame = *r;
    width = frame.width * frame.scale;
    height = 192 * frame.scale;
    for (int i = 0; i < 4; i++)
        tex_slot[i] = frame.textures[i] ? KH_AT(frame.textures[i]) : 0;
    for (int i = 0; i < 8; i++)
        pal_slot[i] = frame.palettes[i] ? KH_AT(frame.palettes[i]) : 0;
    list = KH_AT(frame.polygons);
    order = KH_AT(frame.order);
    find_sheets();
    if (frame.scale == 1)
        return;
    for (int i = 0; i < frame.count; i++) {
        Polygon *p = &larger[i];
        *p = list[i];
        for (int k = 0; k < p->count; k++) {
            p->v[k].x *= frame.scale;
            p->v[k].y *= frame.scale;
        }
        p->ymin *= frame.scale;
        p->ymax *= frame.scale;
    }
    list = larger;
}

/* Lines from..to-1 of the frame begun. */
static void kh_raster_lines(int from, int to)
{
    float clear_depth = (float)(frame.clear_depth & 0x7FFF) * 0x200 + 0x1FF;
    kh_u32 clear = frame.fine ? fine_color(frame.clear) : frame.clear & 0x7FFF;
    for (int y = from; y < to; y++) {
        Line on = line_of(y);
        for (int x = 0; x < width; x++) {
            on.top.color[x] = clear;
            on.top.alpha[x] = (kh_u8)((frame.clear >> 16) & 31);
            on.top.depth[x] = clear_depth;
            on.top.id[x] = (kh_u8)((frame.clear >> 24) & 63);
            on.top.trans[x] = 0;
        }
    }
    int at = from * width;
    kh_u32 size = (kh_u32)((to - from) * width);
    kh_memset(cover + at, 31, size);
    int masking = 0;
    for (int i = 0; i < frame.count; i++)
        draw_polygon(&list[order[i]], sheet_of[order[i]], from, to, &masking);
    mix_layers(from, to);
    if (!frame.fine) {
        kh_u16 *color = (kh_u16 *)KH_AT(frame.color) + at;
        for (kh_u32 i = 0; i < size; i++)
            color[i] = (kh_u16)top.color[at + (int)i];
    }
}

#ifndef KH_RASTER_NATIVE
void kh_raster(const Raster *r)
{
    kh_raster_begin(r);
    kh_raster_lines(0, height);
}
#endif
