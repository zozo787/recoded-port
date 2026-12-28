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
 * 1024 outline, 2048 depth by w, 4096 changes the depth), 3 its first point,
 * 4-5 its lines, 6-7 where its values are taken, 8 its texture's first texel,
 * 9 the shadow volume it comes with or after.
 * POINT, 12 for each corner: x, y, depth, 1 / w, r, g, b, s, t, then a side.
 * TILE: where each tile's list begins and how many polygons it has, then the lists.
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

/* Fills the head and the points of a polygon: 0 when it shows nothing. */
static int gpu_polygon(const Polygon *p, const Sheet *sheet, unsigned *head, unsigned *first_point, int volume)
{
    int n = p->count, wire = !(p->attr >> 16 & 31), mode = (int)(p->attr >> 4 & 3), sides = 0;
    int smooth = (frame.control >> 4 & 1) && (p->attr >> 16 & 31) == 31 && mode != 3;
    int mask = mode == 3 && !(p->attr >> 24 & 63);
    unsigned *to = points + *first_point;
    for (int i = 0; i < n; i++) {
        const ScreenVertex *v = &p->v[i];
        memcpy(to + i * 12, v, 9 * sizeof *to); /* as ScreenVertex has them */
    }
    if (smooth) {
        float area = 0;
        for (int i = 0; i < n; i++) {
            const ScreenVertex *a = &p->v[i], *b = &p->v[(i + 1) % n];
            area += a->x * b->y - b->x * a->y;
        }
        if (area > -0.02f && area < 0.02f)
            return 0;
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
    }
    int from = smooth ? floor_int(p->ymin) : (int)(p->ymin + 0.5f), end = smooth ? ceil_int(p->ymax) : (int)(p->ymax + 0.5f);
    from = from < 0 ? 0 : from;
    end = end > height ? height : end;
    if (from >= end)
        return 0;
    float in = (p->ymax - p->ymin) * 0.01f;
    head[0] = p->attr;
    head[1] = p->texparam;
    head[2] = (unsigned)(n | sides << 4 | smooth << 8 | mask << 9 | wire << 10 | (p->wbuffer != 0) << 11
                         | (!p->translucent || (p->attr >> 11 & 1)) << 12);
    head[3] = *first_point;
    head[4] = (unsigned)from;
    head[5] = (unsigned)end;
    head[6] = bits_of_float(p->ymin + in);
    head[7] = bits_of_float(p->ymax - in);
    head[8] = sheet ? (unsigned)(sheet->texels - texel_room) : 0;
    head[9] = (unsigned)volume;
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

static int touches(const unsigned *head, int tx, int ty)
{
    int sides = head[2] >> 4 & 15;
    for (int i = 0; i < sides; i++) {
        float n[3];
        memcpy(n, points + head[3] + i * 12 + 9, sizeof n);
        float x = (float)(tx * TILE_SIDE + (n[0] > 0 ? TILE_SIDE : 0)), y = (float)(ty * TILE_SIDE + (n[1] > 0 ? TILE_SIDE : 0));
        if (n[0] * x + n[1] * y + n[2] < -0.01f)
            return 0;
    }
    return 1;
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
    unsigned *counts = tile_lists, total = 0;
    memset(counts, 0, (size_t)(across * down * 2) * sizeof *counts);
    for (int fill = 0; fill < 2; fill++) {
        for (int i = 0; i < count; i++) {
            const unsigned *head = heads + i * 12;
            Reach r = reach_of(&list[of[i]], head);
            for (int y = r.y0; y < r.y1; y++)
                for (int x = r.x0; x < r.x1; x++)
                    if (touches(head, x, y)) {
                        unsigned *tile = counts + (y * across + x) * 2;
                        if (fill)
                            tile_lists[tile[0] + tile[1]] = (unsigned)i;
                        tile[1]++;
                    }
        }
        for (int i = 0; i < across * down && !fill; i++) {
            counts[i * 2] = (unsigned)(across * down * 2) + total;
            total += counts[i * 2 + 1];
            counts[i * 2 + 1] = 0;
        }
        if ((unsigned)(across * down * 2) + total > GPU_TILES)
            return 0;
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
