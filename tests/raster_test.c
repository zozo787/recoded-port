/*
 * Tests of the 3D renderer (../src/raster.c, ../src/raster_native.c) with shapes
 * and textures made up here: what a few simple frames must look like, then many
 * random ones, which must come out the same drawn 8 pixels at a time by several
 * threads, by one, and pixel by pixel; and the same again as the graphics chip
 * draws them, its program being run here in C. In gpu_test.c and vulkan_test.c,
 * by a real chip.
 */
#include "../src/raster_native.c"

#include "check.h"

#ifndef REAL_CHIP
#include "chip_in_c.h"
#endif

enum { FRAME = 0x1000, ORDER = 0x2000, LIST = 0x4000, TEXTURES = 0x100000, PALETTES = 0x180000, ALPHA = 0x200000, COLOR = 0x400000,
       SIZE = 0x1000000 };
static unsigned char *ram, *kept;
static Raster *f;
static Polygon *shapes;
static double most_other; /* pixels in a thousand */

static void begin(int scale, int wide, int fine, int crisp)
{
    memset(f, 0, sizeof *f);
    f->scale = scale, f->width = wide ? KH_WIDTH : 256, f->fine = fine, f->crisp = crisp;
    f->polygons = LIST, f->order = ORDER, f->color = COLOR, f->alpha = ALPHA;
    for (int i = 0; i < 4; i++)
        f->textures[i] = TEXTURES + 0x20000 * i;
    for (int i = 0; i < 8; i++)
        f->palettes[i] = PALETTES + 0x4000 * i;
    f->clear = 0x3F000000, f->clear_depth = 0x7FFF, f->control = 1 | 8;
}

/* A shape of so many corners round a point; its colour in 31sts. */
static Polygon *add(int corners, const float (*at)[2], float depth, int r, int g, int b, int alpha, int id)
{
    ((kh_u16 *)(ram + ORDER))[f->count] = (kh_u16)f->count;
    Polygon *p = &shapes[f->count++];
    memset(p, 0, sizeof *p);
    p->count = corners;
    p->ymin = 1e9f, p->ymax = -1e9f;
    p->attr = (kh_u32)alpha << 16 | (kh_u32)id << 24 | 0xC0;
    p->translucent = alpha < 31;
    for (int i = 0; i < corners; i++) {
        ScreenVertex *v = &p->v[i];
        v->x = at[i][0], v->y = at[i][1], v->depth = depth, v->iw = 1;
        v->r = (float)(r * 2 + (r > 0)), v->g = (float)(g * 2 + (g > 0)), v->b = (float)(b * 2 + (b > 0));
        p->ymin = v->y < p->ymin ? v->y : p->ymin;
        p->ymax = v->y > p->ymax ? v->y : p->ymax;
    }
    return p;
}

static Polygon *box(float x0, float y0, float x1, float y1, float depth, int r, int g, int b, int alpha, int id)
{
    const float at[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    return add(4, at, depth, r, g, b, alpha, id);
}

static void draw(int slow)
{
    memset(ram + ALPHA, 0x55, SIZE - ALPHA);
    one_by_one = slow == 1;
#ifdef REAL_CHIP
    raster_use(slow == 2 ? REAL_CHIP : DRAW_PROCESSOR);
#else
    static int frames; /* one way or the other: what one has made, the other has not */
    raster_use(slow == 2 ? DRAW_SYSTEM + (frames++ / 3 & 1) : DRAW_PROCESSOR);
#endif
    raster_draw(ram, FRAME);
}

/* The pixel in BGR555, and whether it is drawn. */
static int color_at(int x, int y)
{
    int at = (y * f->scale + f->scale / 2) * f->width * f->scale + x * f->scale + f->scale / 2;
    kh_u32 c = f->fine ? ((kh_u32 *)(ram + COLOR))[at] : ((kh_u16 *)(ram + COLOR))[at];
    return f->fine ? (int)((c >> 3 & 31) | (c >> 11 & 31) << 5 | (c >> 19 & 31) << 10) : (int)c;
}

static int alpha_at(int x, int y)
{
    return ram[ALPHA + (y * f->scale + f->scale / 2) * f->width * f->scale + x * f->scale + f->scale / 2];
}

enum { RED = 31, GREEN = 31 << 5, BLUE = 31 << 10 };

static void simple_frames(int scale, int wide, int fine, int slow)
{
    /* Nothing: the background, everywhere. */
    begin(scale, wide, fine, 0);
    f->clear = 0x3F1F0000 | GREEN;
    draw(slow);
    T(color_at(0, 0) == GREEN && color_at(255, 191) == GREEN && alpha_at(128, 96) == 31);
    /* A red box: inside it and nowhere else. */
    for (int edges = 0; edges < 2; edges++) {
        begin(scale, wide, fine, 0);
        f->control |= edges << 4;
        box(40, 30, 100, 90, 1000, 31, 0, 0, 31, 1);
        draw(slow);
        T(color_at(40, 30) == RED && color_at(99, 89) == RED && color_at(70, 60) == RED && alpha_at(70, 60) == 31);
        T(!alpha_at(39, 60) && !alpha_at(100, 60) && !alpha_at(70, 29) && !alpha_at(70, 90));
    }
    /* The nearer one hides the other, whichever comes first. */
    for (int first = 0; first < 2; first++) {
        begin(scale, wide, fine, 0);
        box(0, 0, 100, 100, first ? 500 : 900, first ? 31 : 0, 0, first ? 0 : 31, 31, 1);
        box(50, 50, 150, 150, first ? 900 : 500, first ? 0 : 31, 0, first ? 31 : 0, 31, 2);
        draw(slow);
        T(color_at(75, 75) == RED && color_at(25, 25) == (first ? RED : BLUE) && color_at(125, 125) == (first ? BLUE : RED));
    }
    /* One that lets half through: between the two colours. */
    begin(scale, wide, fine, 0);
    box(0, 0, 200, 150, 900, 31, 0, 0, 31, 1);
    box(50, 50, 100, 100, 500, 0, 0, 31, 15, 2);
    draw(slow);
    int c = color_at(75, 75), r = c & 31, b = c >> 10;
    T(r > 12 && r < 19 && b > 12 && b < 19 && !(c & GREEN) && color_at(10, 10) == RED);
    /* A triangle has half of its box. */
    begin(scale, wide, fine, 0);
    const float corners[3][2] = {{0, 0}, {192, 0}, {0, 192}};
    add(3, corners, 500, 0, 31, 0, 31, 1);
    draw(slow);
    T(color_at(20, 20) == GREEN && color_at(90, 90) == GREEN && !alpha_at(110, 110) && !alpha_at(200, 5));
    /* A texture of 8 x 8, one colour a texel, each drawn on 8 pixels. */
    begin(scale, wide, fine, 0);
    for (int i = 0; i < 64; i++)
        ((kh_u16 *)(ram + TEXTURES))[i] = (kh_u16)(0x8000 | (i % 8 * 4) | (i / 8 * 4) << 5);
    Polygon *p = box(64, 64, 128, 128, 500, 31, 31, 31, 31, 1);
    p->texparam = 7u << 26;
    p->v[1].s = p->v[2].s = p->v[2].t = p->v[3].t = 8;
    draw(slow);
    int same = 1;
    for (int i = 0; i < 64; i++)
        same &= color_at(64 + i % 8 * 8 + 4, 64 + i / 8 * 8 + 4) == ((i % 8 * 4) | (i / 8 * 4) << 5);
    T(same);
}

/* The chip's picture, beside the processor's. A real one divides a little
   differently: here and there a pixel is another. */
static void by_chip(const unsigned char *colors, const unsigned char *alphas, int pixels)
{
    int other = 0, size = f->fine ? 4 : 2;
    for (int i = 0; i < pixels; i++)
        other += memcmp(colors + i * size, ram + COLOR + i * size, size) || alphas[i] != ram[ALPHA + i];
    most_other = other * 1000.0 / pixels > most_other ? other * 1000.0 / pixels : most_other;
#ifdef REAL_CHIP
    T(other < pixels / 100);
#else
    T(other < 10); /* a side is not looked at in the same order */
#endif
}

static void random_frame(void)
{
    static const int scales[] = {1, 2, 4};
    int scale = scales[any(3)];
    begin(scale, scale > 1 && any(2), scale > 1 && any(2), scale > 1 && any(2));
    f->control = (kh_u16)(1 | any(2) << 1 | any(2) << 2 | any(2) << 3 | any(2) << 4);
    f->alpha_ref = (kh_u16)any(16);
    f->clear = any(2) ? any(0x8000) | any(32) << 16 | 0x3F000000 : 0x3F000000;
    for (int i = 0; i < 32; i++)
        f->toon[i] = (kh_u16)any(0x8000);
    for (int n = 5 + (int)any(40), i = 0; i < n; i++) {
        /* Corners round an ellipse, one way or the other: always a convex shape, sometimes out of the screen. */
        static const float circle[8][2] = {{1, 0}, {.7f, .7f}, {0, 1}, {-.7f, .7f}, {-1, 0}, {-.7f, -.7f}, {0, -1}, {.7f, -.7f}};
        float at[8][2], x = (float)any(300) - 20, y = (float)any(230) - 20, wide = (float)any(900) / 8 + 1, high = (float)any(700) / 8 + 1;
        if (!any(8)) /* that fills whole tiles of the chip's lists, and hides what comes after */
            wide += 700, high += 700;
        int step = any(3) ? 1 : 2, corners = 0;
        for (int k = 0; k < 8; k += step, corners++)
            at[corners][0] = x + circle[k][0] * wide, at[corners][1] = y + circle[k][1] * high;
        if (any(3) == 0)
            corners = 3;
        Polygon *p = add(corners, at, 0, 0, 0, 0, any(3) ? 31 : (int)any(32), (int)any(64));
        p->attr = (p->attr & ~0x30u) | any(4) << 4 | any(2) << 11 | any(2) << 14;
        if (!i) /* a shadow's mask first, as the game sends it: the shadows' pixels are counted from there */
            p->attr = (p->attr & ~0x3F000030u) | 0x30;
        p->wbuffer = (int)any(2);
        int format = (int)any(8);
        p->translucent |= format == 1 || format == 6 || (p->attr >> 4 & 3) == 3;
        p->texparam = (kh_u32)format << 26 | any(4) << 20 | any(4) << 23 | any(16) << 16 | any(2) << 29 | any(0x4000) << 1;
        p->palbase = any(0x400);
        for (int k = 0; k < corners; k++) {
            ScreenVertex *v = &p->v[k];
            v->iw = (float)(any(100) + 20) / 100;
            v->depth = (float)any(0xFFFFFF);
            v->r = (float)any(64) * v->iw, v->g = (float)any(64) * v->iw, v->b = (float)any(64) * v->iw;
            v->s = ((float)any(2000) / 16 - 30) * v->iw, v->t = ((float)any(2000) / 16 - 30) * v->iw;
        }
    }
    int pixels = 192 * scale * f->width * scale, bytes = pixels * (f->fine ? 4 : 2);
    unsigned char *colors = kept, *alphas = kept + SIZE / 2;
    draw(1);
    memcpy(colors, ram + COLOR, bytes), memcpy(alphas, ram + ALPHA, pixels);
    draw(0);
    T(!memcmp(colors, ram + COLOR, bytes));
    T(!memcmp(alphas, ram + ALPHA, pixels));
    /* And all its lines in one piece. */
    memset(ram + ALPHA, 0x55, SIZE - ALPHA);
    kh_raster_begin(f);
    kh_raster_lines(0, height);
    T(!memcmp(colors, ram + COLOR, bytes) && !memcmp(alphas, ram + ALPHA, pixels));
    if (scale > 1) { /* and by the graphics chip */
        draw(2);
#ifdef REAL_CHIP
        if (engines[REAL_CHIP - DRAW_SYSTEM].state != CHIP_READY) {
            char text[1000];
            raster_say(text, sizeof text);
            printf("not tested\n%s", text);
            exit(77); /* for ctest: skipped */
        }
#endif
        by_chip(colors, alphas, pixels);
    }
    int most = 0;
    for (int i = 0; i < pixels; i++)
        most = alphas[i] > most ? alphas[i] : most;
    T(most <= 31);
}

/* A frame begun before it is asked for: the same picture, unless what is asked
   for is another. The memory of its textures may change once it has begun. */
static void begun_ahead(void)
{
    int pixels = 192 * f->scale * f->width * f->scale, bytes = pixels * (f->fine ? 4 : 2);
    unsigned used = aheads;
    f->number = 7, f->loads = 3;
    draw(2);
    memcpy(kept, ram + COLOR, bytes), memcpy(kept + SIZE / 2, ram + ALPHA, pixels);
    memset(ram + ALPHA, 0x55, SIZE - ALPHA);
    T(aheads == used); /* none was begun */
    T(raster_ahead(ram, 0) && raster_ahead(ram, FRAME));
    ram[TEXTURES] ^= 255; /* too late to show */
    raster_draw(ram, FRAME);
    ram[TEXTURES] ^= 255;
    T(aheads == used + 1);
    T(!memcmp(kept, ram + COLOR, bytes) && !memcmp(kept + SIZE / 2, ram + ALPHA, pixels));
    raster_draw(ram, FRAME); /* it serves once */
    T(aheads == used + 1);
    T(raster_ahead(ram, FRAME) && raster_ahead(ram, FRAME)); /* begun twice: the second one */
    raster_draw(ram, FRAME);
    T(aheads == used + 2);
    for (int i = 0; i < 4; i++) {
        T(raster_ahead(ram, FRAME));
        kh_u32 count = f->count;
        if (i == 0)
            f->number++; /* another list, */
        if (i == 1)
            f->loads++; /* or textures the game has changed, */
        if (i == 2)
            f->count = 0, f->clear = 0x3F1F0000 | GREEN; /* or nothing but the background */
        if (i == 3)
            raster_use(DRAW_PROCESSOR);
        raster_draw(ram, FRAME);
        T(aheads == used + 2);
        if (i == 2)
            T(color_at(0, 0) == GREEN && color_at(255, 191) == GREEN);
        f->count = (int)count;
    }
    T(!raster_ahead(ram, 0));
    luck = 8;
}

/* When a Mac's quick cores are asked for, by what the pictures take. */
static int after(int hurry, int pictures, double took)
{
    while (pictures--)
        hurry = pace(hurry, took);
    return hurry;
}

static void paces(void)
{
    int hurry = after(0, 1000, 0.004);
    T(!hurry);
    for (int i = 0; i < 50; i++) /* one long picture now and then is nothing */
        hurry = after(after(hurry, 1, 0.02), 10, 0.004);
    T(!hurry);
    hurry = after(hurry, 2, 0.009); /* a fight begins */
    T(hurry);
    hurry = after(hurry, 5000, 0.004); /* the quick ones are needed: the others would take 12 ms */
    T(hurry);
    T(after(hurry, 299, 0.001) == 1);
    hurry = after(1, 1, 0.001);
    T(!hurry);
    /* On the edge it does not swing: it stays longer each time. */
    int turns = 0;
    for (int i = 0; i < 36000; i++) {
        int next = pace(hurry, hurry ? 0.0015 : 0.007);
        turns += next != hurry;
        hurry = next;
    }
    T(turns < 30);
    /* Once it is calm for long, soon back to the frugal ones. */
    hurry = after(after(hurry, 3600, 0.001), 1000, 0.002);
    T(!hurry);
    hurry = after(after(after(hurry, 2, 0.01), 300, 0.001), 1, 0.001);
    T(!hurry);
}

/* Who draws: the one chosen; without Vulkan the system's own way, without any
   chip the processor. And Diagnosis says it. */
static void drawers(void)
{
    static const struct { int asked, scale, system, vulkan, is; } cases[] = {
        {DRAW_PROCESSOR, 4, CHIP_READY, CHIP_READY, HERE}, {DRAW_SYSTEM, 4, CHIP_READY, CHIP_READY, SYSTEM}, {DRAW_VULKAN, 4, CHIP_READY, CHIP_READY, VULKAN},
        {DRAW_SYSTEM, 1, CHIP_READY, CHIP_READY, HERE},    {DRAW_SYSTEM, 2, CHIP_NONE, CHIP_READY, HERE},    {DRAW_VULKAN, 2, CHIP_READY, CHIP_NONE, SYSTEM},
        {DRAW_VULKAN, 2, CHIP_NONE, CHIP_NONE, HERE},      {DRAW_SYSTEM, 2, CHIP_OPENING, CHIP_READY, HERE}, {DRAW_VULKAN, 2, CHIP_READY, CHIP_OPENING, HERE}};
    static const char *const said[] = {"as chosen", 0, 0, "at the DS's own", "no graphics chip", "for there is no Vulkan", "no graphics chip", "gets ready", "gets ready"};
    int states[] = {engines[SYSTEM].state, engines[VULKAN].state}, scale = frame.scale;
    for (int i = 0; i < 9; i++) {
        char text[1000];
        raster_use(cases[i].asked);
        frame.scale = cases[i].scale, engines[SYSTEM].state = cases[i].system, engines[VULKAN].state = cases[i].vulkan;
        drawn_by = who_draws();
        T(drawn_by == cases[i].is);
        raster_say(text, sizeof text);
        const char *now = strstr(text, "- now: ");
        T(said[i] ? now && strstr(now, said[i]) != 0 : !now);
    }
    frame.scale = scale, engines[SYSTEM].state = states[0], engines[VULKAN].state = states[1], drawn_by = -1;
}

int main(void)
{
#ifdef REAL_CHIP
    if (!getenv("KH_GPU"))
        putenv("KH_GPU=1");
#else
    putenv("KH_GPU=1");
#endif
    paces();
#ifndef REAL_CHIP
    drawers();
#endif
    ram = calloc(1, SIZE), kept = malloc(SIZE);
    f = (Raster *)(ram + FRAME), shapes = (Polygon *)(ram + LIST);
    putenv("KH_3D_THREADS=4");
    for (int slow = 0; slow < 2; slow++)
        for (int fine = 0; fine < 2; fine++)
            for (int scale = 1; scale <= 4; scale *= 2)
                for (int wide = 0; wide < 2; wide++)
                    if (scale > 1 || (!fine && !wide))
                        simple_frames(scale, wide, fine, slow);
    for (int i = 0; i < 0x80000; i++)
        ram[TEXTURES + i] = (unsigned char)any(256);
    for (int i = 0; i < 0x20000; i++)
        ram[PALETTES + i] = (unsigned char)any(256);
    for (int i = 0; i < 150; i++)
        random_frame();
    for (int scale = 2; scale <= 4; scale += 2) {
        do
            random_frame();
        while (f->scale != scale);
        begun_ahead();
    }
    /* Always for nothing: no more for a while, then again. */
    int tries = 0;
    for (int i = 0; i < 1000; i++) {
        draw(2);
        if (raster_ahead(ram, 0))
            tries++, raster_ahead(ram, FRAME), f->number++;
    }
    T(tries > 10 && tries < 60);
    char text[1000];
    raster_say(text, sizeof text);
    printf("%s%.3f pixels in a thousand are others at most\n", text, most_other);
    return result();
}
