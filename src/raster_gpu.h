/*
 * A 3D frame for the graphics chip: raster_shader.h draws it, there. This is
 * the processor's part, included by raster_native.c after raster.c, whose list
 * of textures it uses: it says what each pixel has to look at. Metal is in
 * mac/gpu_metal.c, Direct3D in windows/gpu_direct3d.c, Vulkan in gpu_vulkan.c.
 *
 * All is in numbers of 32 bits. PARAM: 0 width, 1 height, 2 colours of 8 bits a
 * channel, 3 slanted lines without steps, 4 DISP3DCNT, 5 the opacity that is
 * not drawn, 6-9 the empty picture's colour, opacity, depth and ID, 10 the side
 * of a tile, 11 tiles in a row, 12-15 a texture to make: where, its parameters,
 * its palette, its width; 16-47 the toon table.
 * HEAD, 12 for each polygon: 0 its attributes, 1 its texture's parameters,
 * 2 flags (0-3 corners, 4-7 sides, then 256 smooth, 512 a shadow's mask,
 * 1024 outline, 2048 depth by w, 4096 changes the depth, 8192 one light for all
 * of it), 3 its first point / 4, 4-5 its lines, 6-7 where its values are taken,
 * 8 its texture's first texel, 9 the shadow volume it comes with or after, 10 its
 * light.
 * POINT, 12 for each corner: x, y, depth, 1 / w, s, t, r, g, b, then a side.
 * TILE: where each tile's list begins and how many polygons it has, then the
 * lists. In them, for each polygon: 0-10 which one, 11-20 those of its sides that
 * pass near the tile (inside all the others, there is no need to look), 21-24 and
 * 25-28 the side the lines enter by and the one they leave by; 15: to be found;
 * 29 a new shadow volume.
 */
#include "gpu.h"

#define TILE_SIDE 16 /* pixels */

_Static_assert(GPU_HEADS == MAX_POLYS * 12 && GPU_POINTS == MAX_POLYS * MAX_POLY_VERTS * 12 && GPU_TEXELS == TEXELS && GPU_TEXTURES == SHEETS, "gpu.h is not up to date");
static unsigned heads[GPU_HEADS], points[GPU_POINTS], tile_lists[GPU_TILES];
static unsigned char console_memory[GPU_MEMORY];
static GpuTexture new_textures[SHEETS];

static unsigned bits_of_float(float v)
{
    unsigned u;
    memcpy(&u, &v, sizeof u);
    return u;
}

/* Its sides: how far inside a place is, in pixels, 0.5 on the side. -1 when it
   has no surface. */
static int find_sides(const Polygon *p, unsigned *to)
{
    int n = p->count, sides = 0;
    float area = 0;
    for (int i = 0; i < n; i++) {
        const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
        area += a->x * b->y - b->x * a->y;
    }
    if (area > -0.02f && area < 0.02f)
        return -1;
    float turn = area < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < n; i++) {
        const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
        float dx = (b->x - a->x) * turn, dy = (b->y - a->y) * turn;
        float len = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        if (len < 1.0f / 1024)
            continue;
        float side[3] = {-dy / len, dx / len};
        side[2] = 0.5f - (side[0] * a->x + side[1] * a->y);
        memcpy(to + sides++ * 12 + 9, side, sizeof side);
    }
    return sides;
}

/* Whether all its corners are inside all its sides: else these say nothing. */
static int is_convex(const Polygon *p, const unsigned *points, int sides)
{
    for (int i = 0; i < sides; i++) {
        float side[3];
        memcpy(side, points + i * 12 + 9, sizeof side);
        for (int k = 0; k < p->count; k++)
            if (side[0] * p->v[k].x + side[1] * p->v[k].y + side[2] < 0.45f)
                return 0;
    }
    return 1;
}

/* The light of a polygon when it is the same at all its corners, as the chip would
   find it; -1 when it is not. For colours of 8 bits: rounded to the nearest, none
   of the DS's 64 steps is where a hair would change it. */
static int one_light(const Polygon *p)
{
    int light = 0;
    for (int c = 0; c < 3; c++) {
        int step = (int)((&p->v[0].r)[c] / p->v[0].iw + 0.5f);
        for (int i = 0; i < p->count; i++) {
            float off = (&p->v[i].r)[c] - (float)step * p->v[i].iw;
            if (!(off < p->v[i].iw * 0.001f && off > p->v[i].iw * -0.001f))
                return -1;
        }
        if (step < 0 || step > 63)
            return -1;
        light |= (int)((float)step * (255.0f / 63.0f) + 0.5f) << c * 8;
    }
    return light;
}

/* Fills the head and the points of a polygon: 0 when it shows nothing. */
static int gpu_polygon(const Polygon *p, const Sheet *sheet, unsigned *head, unsigned *first_point, int volume)
{
    int n = p->count, wire = !(p->attr >> 16 & 31), mode = (int)(p->attr >> 4 & 3);
    int smooth = (frame.control >> 4 & 1) && (p->attr >> 16 & 31) == 31 && mode != 3;
    int mask = mode == 3 && !(p->attr >> 24 & 63);
    unsigned *to = points + *first_point;
    for (int i = 0; i < n; i++) {
        const ScreenVertex *v = &p->v[i];
        const float is[9] = {v->x, v->y, v->depth, v->iw, v->s, v->t, v->r, v->g, v->b};
        memcpy(to + i * 12, is, sizeof is);
    }
    int sides = find_sides(p, to);
    if (smooth && sides < 0)
        return 0;
    if (!smooth && sides > 0 && !is_convex(p, to, sides))
        sides = 0;
    int from = smooth ? floor_int(p->ymin) : (int)(p->ymin + 0.5f), end = smooth ? ceil_int(p->ymax) : (int)(p->ymax + 0.5f);
    from = from < 0 ? 0 : from;
    end = end > height ? height : end;
    if (from >= end)
        return 0;
    float in = (p->ymax - p->ymin) * 0.01f;
    int light = frame.fine ? one_light(p) : -1;
    head[0] = p->attr;
    head[1] = p->texparam;
    head[2] = (unsigned)(n | (sides > 0 ? sides : 0) << 4 | smooth << 8 | mask << 9 | wire << 10 | (p->wbuffer != 0) << 11
                         | (!p->translucent || (p->attr >> 11 & 1)) << 12 | (light >= 0) << 13);
    head[3] = *first_point / 4;
    head[4] = (unsigned)from;
    head[5] = (unsigned)end;
    head[6] = bits_of_float(p->ymin + in);
    head[7] = bits_of_float(p->ymax - in);
    head[8] = sheet ? (unsigned)(sheet->texels - texel_room) : 0;
    head[9] = (unsigned)volume;
    head[10] = light < 0 ? 0 : (unsigned)light;
    *first_point += (unsigned)n * 12;
    return 1;
}

/* The tiles a polygon may touch: those of its frame, but for what is wholly
   beyond one of its sides. */
typedef struct {
    int x0, x1, y0, y1;
} Reach;

static Reach reach_of(const Polygon *p, const unsigned *head)
{
    float left = 1e9f, right = -1e9f;
    for (int i = 0; i < p->count; i++) {
        left = p->v[i].x < left ? p->v[i].x : left;
        right = p->v[i].x > right ? p->v[i].x : right;
    }
    int x0 = floor_int(left) - 1, x1 = ceil_int(right) + 1;
    x0 = x0 < 0 ? 0 : x0;
    x1 = x1 > width ? width : x1;
    Reach r = {x0 / TILE_SIDE, (x1 + TILE_SIDE - 1) / TILE_SIDE, (int)head[4] / TILE_SIDE, ((int)head[5] + TILE_SIDE - 1) / TILE_SIDE};
    return r;
}

/* The sides of a polygon seen from the tiles: how far inside each one the pixels
   of a tile are at most, and at least, by the tile's place. */
typedef struct {
    int count;
    float across[MAX_POLY_VERTS], down[MAX_POLY_VERTS], in[MAX_POLY_VERTS], out[MAX_POLY_VERTS];
} Sides;

static void sides_of(Sides *s, const unsigned *head)
{
    s->count = head[2] >> 4 & 15;
    for (int i = 0; i < s->count; i++) {
        float n[3], far = TILE_SIDE - 1;
        memcpy(n, points + head[3] * 4 + i * 12 + 9, sizeof n);
        float here = (n[0] + n[1]) * 0.5f + n[2]; /* in the middle of the first pixel */
        s->across[i] = n[0] * TILE_SIDE, s->down[i] = n[1] * TILE_SIDE;
        s->in[i] = here + (n[0] > 0 ? n[0] * far : 0) + (n[1] > 0 ? n[1] * far : 0);
        s->out[i] = here + (n[0] > 0 ? 0 : n[0] * far) + (n[1] > 0 ? 0 : n[1] * far);
    }
}

/* The side that the lines of a row of tiles enter by, and the one they leave by,
   when they are the same for all: raster_shader.h then does not look for them. */
static unsigned ways_through(const Polygon *p, const unsigned *head, int ty)
{
    int n = p->count, from = ty * TILE_SIDE, end = from + TILE_SIDE, two[2], count = 0;
    from = from < (int)head[4] ? (int)head[4] : from;
    end = end > (int)head[5] ? (int)head[5] : end;
    float at[2] = {(float)from + 0.5f, (float)end - 0.5f}, x[2][2];
    if (head[2] >> 8 & 1) {
        float least, most;
        memcpy(&least, &head[6], sizeof least), memcpy(&most, &head[7], sizeof most);
        for (int i = 0; i < 2; i++)
            at[i] = at[i] < least ? least : at[i] > most ? most : at[i];
    }
    for (int i = 0; i < n; i++) {
        const ScreenVertex *a = &p->v[i], *b = &p->v[i + 1 == n ? 0 : i + 1];
        if ((a->y <= at[0]) != (a->y <= at[1]))
            return 0xFFu << 21;
        if ((a->y <= at[0]) == (b->y <= at[0]))
            continue;
        if (count == 2)
            return 0xFFu << 21;
        for (int k = 0; k < 2; k++)
            x[count][k] = a->x + (b->x - a->x) * ((at[k] - a->y) / (b->y - a->y));
        two[count++] = i;
    }
    if (count == 2 && x[0][0] + 0.01f < x[1][0] && x[0][1] + 0.01f < x[1][1])
        return (unsigned)two[0] << 21 | (unsigned)two[1] << 25;
    if (count == 2 && x[1][0] + 0.01f < x[0][0] && x[1][1] + 0.01f < x[0][1])
        return (unsigned)two[1] << 21 | (unsigned)two[0] << 25;
    return 0xFFu << 21;
}

/* What comes after a polygon that fills the tile and lets nothing through, and is
   wholly behind it there, changes nothing: the chip then has less to look at. What
   came before does, by the edges and the shadows drawn meanwhile. The depths of a
   polygon, for that: 1 / w or the depth, whichever is even over the picture, by its
   place, and what it can be away from that, as where the values are taken is not
   quite where the pixel is. */
typedef struct {
    float at[3], off, least, most; /* across, down, at 0, 0; and its corners' */
    float nearest, farthest;       /* in depth */
    unsigned char by_w, solid, mask;
} Depths;

static Depths depths_of(const Polygon *p, const unsigned *head)
{
    int n = p->count, format = (int)(p->texparam >> 26 & 7), mode = (int)(p->attr >> 4 & 3);
    Depths d = {.by_w = p->wbuffer != 0, .mask = head[2] >> 9 & 1, .least = 1e30f, .most = -1e30f, .off = 1e30f};
    int whole = !(frame.control & 1) || mode == 1 || !format || format == 2 || format == 3 || format == 4;
    int hole = (frame.control & 1) && mode != 1 && format && (p->texparam >> 29 & 1);
    int kept = !(frame.control >> 2 & 1) || (frame.alpha_ref & 31) < 31;
    d.solid = whole && !hole && kept && (p->attr >> 16 & 31) == 31 && mode != 3 && !(p->attr >> 14 & 1);
    float best = 0;
    const ScreenVertex *a = &p->v[0];
#define IS(v) (d.by_w ? (v)->iw : (v)->depth)
    for (int i = 0; i < n; i++) {
        float is = IS(&p->v[i]);
        d.least = is < d.least ? is : d.least;
        d.most = is > d.most ? is : d.most;
        if (i < 2)
            continue;
        const ScreenVertex *b = &p->v[i - 1], *c = &p->v[i];
        float bx = b->x - a->x, by = b->y - a->y, cx = c->x - a->x, cy = c->y - a->y, area = bx * cy - cx * by;
        if ((area < 0 ? -area : area) > best) { /* from its largest three corners */
            float ib = IS(b) - IS(a), ic = IS(c) - IS(a);
            best = area < 0 ? -area : area;
            d.at[0] = (ib * cy - ic * by) / area;
            d.at[1] = (ic * bx - ib * cx) / area;
        }
    }
    if (best > 0.5f) {
        d.at[2] = IS(a) - d.at[0] * a->x - d.at[1] * a->y;
        d.off = 0;
        for (int i = 0; i < n; i++) {
            const ScreenVertex *v = &p->v[i];
            float away = d.at[0] * v->x + d.at[1] * v->y + d.at[2] - IS(v);
            away = away < 0 ? -away : away;
            d.off = away > d.off ? away : d.off;
        }
        d.off = d.off * 4 + (d.most - d.least) * 0.03f;
    }
#undef IS
    d.nearest = d.by_w ? 4096.0f / d.most : d.least;
    d.farthest = d.by_w ? 4096.0f / d.least : d.most;
    return d;
}

/* The least depth it has in a tile, or the greatest. */
static float depth_in(const Depths *d, int tx, int ty, int greatest)
{
    int most = greatest != d->by_w; /* 1 / w: the other way round */
    float is = most ? d->most : d->least;
    if (d->off < 1e30f) {
        float x0 = (float)(tx * TILE_SIDE), y0 = (float)(ty * TILE_SIDE), sign = most ? 1.0f : -1.0f;
        float here = d->at[2] + d->at[0] * (d->at[0] * sign > 0 ? x0 + TILE_SIDE : x0) + d->at[1] * (d->at[1] * sign > 0 ? y0 + TILE_SIDE : y0) + sign * d->off;
        is = most ? here < is ? here : is : here > is ? here : is;
    }
    return d->by_w ? 4096.0f / is : is;
}

/* Another engine draws from now on: it has none of the textures. */
static void gpu_forget(void)
{
    for (int i = 0; i < SHEETS; i++)
        sheets[i].made = 0;
}

/* The frame begun, for the chip; 0 when it is too much for it. */
static int gpu_prepare(GpuFrame *g)
{
    static unsigned short of[MAX_POLYS]; /* the polygon that has each head */
    unsigned first_point = 0;
    int count = 0, volume = 0, masking = 0, across = (width + TILE_SIDE - 1) / TILE_SIDE, down = height / TILE_SIDE;
    for (int i = 0; i < frame.count; i++) {
        const Polygon *p = &list[order[i]];
        const Sheet *sheet = sheet_of[order[i]];
        if (!sheet && (p->texparam >> 26 & 7))
            return 0;
        int mask = (p->attr >> 4 & 3) == 3 && !(p->attr >> 24 & 63);
        volume += mask && !masking;
        masking = mask;
        of[count] = order[i];
        count += gpu_polygon(p, sheet, heads + count * 12, &first_point, volume);
    }
    static struct {
        unsigned short tile, unused;
        unsigned is;
    } found[GPU_TILES];
    static Depths depths[MAX_POLYS];
    static float behind[KH_WIDTH * KH_MAX_SCALE / TILE_SIDE * (192 * KH_MAX_SCALE / TILE_SIDE) + 192]; /* for each tile, from where on nothing is seen */
    unsigned *counts = tile_lists, total = 0, first = (unsigned)(across * down * 2);
    float slack = 1024;
    for (int i = 0; i < count; i++) {
        depths[i] = depths_of(&list[of[i]], heads + i * 12);
        slack += heads[i * 12] >> 14 & 1 ? 512 : 0; /* these may be a little behind what they cover */
    }
    for (int i = 0; i < across * down; i++)
        behind[i] = 1e30f;
    memset(counts, 0, first * sizeof *counts);
    for (int i = 0; i < count; i++) {
        const unsigned *head = heads + i * 12;
        const Polygon *p = &list[of[i]];
        const Depths *d = &depths[i];
        Reach r = reach_of(p, head);
        Sides s;
        sides_of(&s, head);
        int smooth = head[2] >> 8 & 1;
        float least = smooth ? -0.01f : 0.45f; /* a hair less than a pixel it may draw has */
        for (int y = r.y0; y < r.y1; y++) {
            unsigned ways = ways_through(p, head, y);
            int fills = d->solid && s.count && y * TILE_SIDE >= (int)head[4] && (y + 1) * TILE_SIDE <= (int)head[5];
            float in[MAX_POLY_VERTS], out[MAX_POLY_VERTS];
            for (int k = 0; k < s.count; k++)
                in[k] = s.in[k] + s.down[k] * (float)y, out[k] = s.out[k] + s.down[k] * (float)y;
            for (int x = r.x0; x < r.x1; x++) {
                unsigned near = 0;
                int beyond = 0, tile = y * across + x;
                for (int k = 0; k < s.count; k++) {
                    float along = s.across[k] * (float)x;
                    beyond |= in[k] + along < least;
                    near |= (unsigned)(out[k] + along < 1.01f) << k;
                }
                if (beyond)
                    continue;
                /* A shadow's mask counts all that is behind something. */
                if (d->farthest > behind[tile] && !d->mask && (d->nearest > behind[tile] || depth_in(d, x, y, 0) > behind[tile]))
                    continue;
                if (first + total == GPU_TILES)
                    return 0;
                if (fills && !near) {
                    float most = depth_in(d, x, y, 1) + slack;
                    behind[tile] = most < behind[tile] ? most : behind[tile];
                }
                found[total].tile = (unsigned short)tile;
                found[total++].is = (unsigned)i | near << 11 | ways;
                counts[tile * 2 + 1]++;
            }
        }
    }
    static unsigned last[KH_WIDTH * KH_MAX_SCALE / TILE_SIDE * (192 * KH_MAX_SCALE / TILE_SIDE) + 192]; /* each tile's shadow volume */
    memset(last, 0, sizeof last);
    for (int i = 0, at = (int)first; i < across * down; i++) {
        counts[i * 2] = (unsigned)at;
        at += (int)counts[i * 2 + 1];
        counts[i * 2 + 1] = 0;
    }
    for (unsigned i = 0; i < total; i++) {
        unsigned *tile = counts + found[i].tile * 2;
        unsigned its = heads[(found[i].is & 2047) * 12 + 9];
        tile_lists[tile[0] + tile[1]++] = found[i].is | (its != last[found[i].tile]) << 29;
        last[found[i].tile] = its;
    }
    *g = (GpuFrame){.heads = heads, .points = points, .tiles = tile_lists, .head_count = (unsigned)count * 12, .point_count = first_point,
                    .tile_count = (unsigned)(across * down * 2) + total, .width = width, .height = height};
    unsigned *set = g->params;
    set[0] = (unsigned)width;
    set[1] = (unsigned)height;
    set[2] = frame.fine != 0;
    set[3] = frame.crisp != 0;
    set[4] = frame.control;
    set[5] = frame.alpha_ref & 31;
    set[6] = frame.fine ? fine_color(frame.clear) : frame.clear & 0x7FFF;
    set[7] = frame.clear >> 16 & 31;
    set[8] = bits_of_float((float)(frame.clear_depth & 0x7FFF) * 0x200 + 0x1FF);
    set[9] = frame.clear >> 24 & 63;
    set[10] = TILE_SIDE;
    set[11] = (unsigned)across;
    for (int i = 0; i < 32; i++)
        set[16 + i] = frame.toon[i];
    /* The textures it has not seen as they are now. */
    for (int i = 0; i < sheet_count; i++) {
        Sheet *t = &sheets[i];
        if (t->frame != frame_number || (t->made && (t->made_crisp || !frame.crisp)))
            continue;
        new_textures[g->texture_count++] = (GpuTexture){(unsigned)(t->texels - texel_room), t->param, t->palbase, (unsigned)t->w, (unsigned)t->h};
        t->made = 1;
        t->made_crisp = frame.crisp != 0;
    }
    g->textures = new_textures;
    if (g->texture_count) {
        for (int i = 0; i < 4; i++)
            tex_slot[i] ? memcpy(console_memory + i * 0x20000, tex_slot[i], 0x20000) : memset(console_memory + i * 0x20000, 0, 0x20000);
        for (int i = 0; i < 8; i++)
            pal_slot[i] ? memcpy(console_memory + 0x80000 + i * 0x4000, pal_slot[i], 0x4000)
                        : memset(console_memory + 0x80000 + i * 0x4000, 0, 0x4000);
        g->memory = console_memory;
    }
    return 1;
}

/* The picture, to where the game looks for it. */
static void gpu_take(const unsigned *picture)
{
    kh_u8 *alpha = KH_AT(frame.alpha);
    kh_u32 *fine = KH_AT(frame.color);
    kh_u16 *coarse = KH_AT(frame.color);
    int size = width * height;
    if (frame.fine)
        for (int i = 0; i < size; i++)
            fine[i] = picture[i] & 0xFFFFFF, alpha[i] = (kh_u8)(picture[i] >> 24);
    else
        for (int i = 0; i < size; i++)
            coarse[i] = (kh_u16)picture[i], alpha[i] = (kh_u8)(picture[i] >> 24);
}
