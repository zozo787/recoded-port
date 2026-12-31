/* The pictures drawn between two of the game's (make_between in gx3d.c): the
   camera there is where the game would have put it halfway, however fast it
   turns, and what is in between is halfway too. */
#include <math.h>
#define KH_NOT_DRAWN
#include "../tools/gx_alone.h"
#include "check.h"

/* The camera behind Sora, looking at him from this far, turned by this angle
   around him, who is at x, 0, z. */
static void look(float angle, float far, float x, float z)
{
    float s = sinf(angle), c = cosf(angle), m[12] = {c, 0, s, 0, 1, 0, -s, 0, c, 0, 0, 0};
    m[9] = -(x * c - z * s), m[10] = -1, m[11] = -(x * s + z * c) - far;
    for (int i = 0; i < 12; i++)
        NNS_G3dGlb_cameraMtx[i] = (int)lroundf(m[i] * 4096);
}

static Vertex see(const float *world)
{
    Vertex v = {0};
    float *out[] = {&v.x, &v.y, &v.z, &v.w};
    for (int j = 0; j < 4; j++) {
        *out[j] = (float)proj.m[12 + j] / 4096;
        for (int i = 0; i < 3; i++) {
            float at = (float)NNS_G3dGlb_cameraMtx[9 + i] / 4096;
            for (int k = 0; k < 3; k++)
                at += world[k] * (float)NNS_G3dGlb_cameraMtx[3 * k + i] / 4096;
            *out[j] += at * (float)proj.m[4 * i + j] / 4096;
        }
    }
    return v;
}

/* A frame of the game: a floor of blocks, and one that goes to x. */
enum { SIDE = 9, SHAPES = SIDE * SIDE + 1 };
static void game_frame(int store, float x)
{
    polys = poly_store[store];
    poly_count = vert_count = shape_counts[store] = store_viewed[store] = 0;
    for (int n = 0; n < SHAPES; n++) {
        Vertex v[3];
        for (int k = 0; k < 3; k++) {
            float at[3] = {(float)(n % SIDE - 4) * 1.5f + (k == 1), k == 2, (float)(n / SIDE - 4) * 1.5f};
            if (n == SHAPES - 1)
                at[0] = x + (k == 1), at[2] = 0.5f;
            v[k] = see(at);
            v[k].key = (kh_u32)k + (n == SHAPES - 1 ? 100 : 1);
        }
        submit(v, 3);
    }
}

static void turn(float by, float walk)
{
    static Polygon made[MAX_POLYS];
    look(0.3f, 4, 0, 0);
    game_frame(0, 1);
    game_frame(0, 1);
    store_viewed[2] = 0;
    look(0.3f, 4, 0, 0); /* still, then it turns: not a jump */
    game_frame(1, 1);
    make_between(0, 1);
    look(0.3f + by, 4, walk, walk / 2);
    game_frame(2, 1.4f);
    T(make_between(1, 2));
    int count = between_count;
    memcpy(made, between, sizeof made);
    look(0.3f + by / 2, 4, walk / 2, walk / 4);
    game_frame(3, 1.2f);
    T(count > 10 && abs(count - poly_count) < 3);
    float worst = 0;
    for (int i = 0; i < count; i++) { /* each is where the game has one: those cut by the edge may differ */
        float best = 1e9f;
        for (int j = 0; j < poly_count; j++) {
            const Polygon *p = &made[i], *q = &poly_store[3][j];
            float far = p->count == q->count && p->count == 3 ? 0 : 1e9f;
            for (int k = 0; k < p->count && far < 1e9f; k++)
                far = fmaxf(far, fmaxf(fabsf(p->v[k].x - q->v[k].x), fabsf(p->v[k].y - q->v[k].y)));
            best = fminf(best, far);
        }
        if (made[i].count == 3)
            worst = fmaxf(worst, best);
    }
    T(worst < 2); /* pixels */
}

/* Blocks that turn around someone, so fast that each goes
   further than to the next one's place. */
static void ring_frame(int store, float angle, int count)
{
    polys = poly_store[store];
    poly_count = vert_count = shape_counts[store] = store_viewed[store] = 0;
    for (int n = 0; n < count; n++) {
        Vertex v[3];
        for (int k = 0; k < 3; k++) {
            float a = angle + (float)n * 6.2832f / 12;
            float at[3] = {2.5f * sinf(a) + (k == 1), k == 2, 2.5f * cosf(a)};
            v[k] = see(at);
            v[k].key = (kh_u32)k + 200;
        }
        submit(v, 3);
    }
}

static void ring(void)
{
    static const float by = 0.45f;
    look(0.3f, 6, 0, 0);
    ring_frame(0, 0, 12);
    ring_frame(1, by, 12);
    T(make_between(0, 1));
    T(between_count == 12);
    for (int i = 0; i < between_count && between_count == 12; i++) { /* halfway from its own place, not from a neighbour's */
        const ScreenVertex *a = poly_store[0][i].v, *b = poly_store[1][i].v, *m = between[i].v;
        T(fabsf(m->x - (a->x + b->x) / 2) < 6 && fabsf(m->y - (a->y + b->y) / 2) < 6);
    }
    /* One has gone: which is which is not known any more. */
    ring_frame(2, 2 * by, 11);
    static Index in_a, in_b;
    static kh_u16 pair[MAX_SHAPES];
    static kh_u8 used[MAX_SHAPES];
    make_index(&in_a, shape_store[1], 12);
    make_index(&in_b, shape_store[2], 11);
    find_rings(&in_a, shape_store[1], &in_b, shape_store[2], 11, pair, used);
    for (int i = 0; i < 11; i++)
        T(!pair[i]);
    /* Nor is a row whose list begins one block further on. */
    game_frame(0, 1);
    kh_memcpy(shape_store[2], shape_store[0] + 1, (SIDE - 1) * sizeof(Shape));
    make_index(&in_a, shape_store[0], SIDE - 1);
    make_index(&in_b, shape_store[2], SIDE - 1);
    find_rings(&in_a, shape_store[0], &in_b, shape_store[2], SIDE - 1, pair, used);
    for (int i = 0; i < SIDE - 1; i++)
        T(!pair[i]);
}

/* Blocks are drawn from further away than on the DS, but for where they are so
   many that the list would be full. */
static void far_blocks(void)
{
    int full = 0;
    for (int i = 0; i < 200; i++)
        spare_polygons(700);
    T(kh_block_reach(20 * 4096) == 80 * 4096);
    while (kh_block_reach(20 * 4096) > 20 * 4096 && full < 100)
        spare_polygons(1900), full++;
    T(full < 15 && kh_block_reach(20 * 4096) == 20 * 4096);
    for (int i = 0; i < 200; i++)
        spare_polygons(700);
    int kept = smooth, broad = wide;
    smooth = wide = 0;
    T(kh_block_reach(20 * 4096) == 20 * 4096); /* the DS's picture */
    smooth = kept, wide = broad;
}

/* What fills the viewport fills the display, from its first line to its last;
   as large a viewport as the game's own is 192 lines from 0 to 191. */
static void whole_height(void)
{
    static const float at[4][2] = {{-1, 1}, {-1, -1}, {1, -1}, {1, 1}};
    Vertex v[4] = {{0}};
    for (int i = 0; i < 4; i++)
        v[i].x = at[i][0], v[i].y = at[i][1], v[i].w = 1;
    polys = poly_store[0], poly_count = vert_count = 0;
    place(v, 4);
    T(poly_count == 1 && fabsf(polys[0].ymin) < 0.001f && fabsf(polys[0].ymax - 192) < 0.001f);
    viewport[1] = 96; /* the upper half */
    place(v, 4);
    T(poly_count == 2 && fabsf(polys[1].ymin) < 0.001f && fabsf(polys[1].ymax - 96) < 0.001f);
    viewport[1] = 0;
}

/* In 16:9, a rectangle of the display, with a texture or not, from one pixel of
   the DS's screen to another: how far it goes to the side. */
static float goes(int texture, int number, float depth, float from, float to, float top, float under)
{
    kh_u32 attr = poly_attr;
    float across[4] = {from, from, to, to}, down[4] = {top, under, under, top};
    Vertex v[4] = {{0}};
    for (int i = 0; i < 4; i++)
        v[i].x = across[i] / 128 - 1, v[i].y = 1 - down[i] / 96, v[i].z = depth, v[i].w = 1;
    polys = poly_store[0], poly_count = vert_count = 0;
    wide = flat = 1, tex_param = (kh_u32)texture << 26, poly_attr = attr | (kh_u32)number << 24;
    place(v, 4);
    float moved = poly_count == 1 ? polys[0].moved : 1e9f;
    T(poly_count == 1 && fabsf(polys[0].v[0].x - (from + KH_SIDE + moved)) < 0.01f);
    wide = flat = 0, tex_param = 0, poly_attr = attr;
    return moved;
}

static void sides(void)
{
    const float veil = -0.99829f, mark = -0.9f; /* as the game has them */
    T(goes(6, 3, veil, -12, 58, 0, 192) == -KH_SIDE); /* the code down both sides, */
    T(goes(6, 3, veil, 198, 268, 0, 192) == KH_SIDE);
    T(goes(6, 2, veil, 36, 37, 0, 192) == -KH_SIDE); /* its lines */
    T(goes(6, 1, veil, 207, 224, 95, 113) == KH_SIDE); /* and its squares */
    T(goes(6, 5, mark, 10, 30, 95, 113) == 0); /* the mark on an enemy stays on them */
    T(goes(6, 0, mark, 10, 30, 95, 113) == 0);
    T(goes(6, 0, -1, 200, 250, 10, 30) == KH_SIDE); /* the figures of a score */
    T(goes(0, 0, mark, 2, 60, 120, 190) == -KH_SIDE); /* what is behind the commands */
    T(goes(0, 0, mark, 100, 156, 120, 190) == 0);
}

/* With the picture between two frames, the next one is begun: it is then the
   one asked for. */
static void next_begun(void)
{
    kh_u32 number = 0;
    for (int i = 0; i < 6; i++) {
        look(0.3f + 0.01f * (float)i, 4, 0, 0);
        game_frame(i % 3, 1);
        sent_count = poly_count, sent_list = polys;
        begun_ahead.number = 0;
        kh_gx_vblank();
        T(!i || begun_ahead.number > number);
        Raster middle = begun_ahead;
        kh_gx_refresh();
        T(drawn_now.count > 10);
        T(!i || !memcmp(&drawn_now, &middle, sizeof middle)); /* the one in between too */
        if (i) {
            T(begun_ahead.number == drawn_now.number + 1 && begun_ahead.number > number);
            number = begun_ahead.number;
        }
        kh_gx_refresh();
        T(!i || !memcmp(&drawn_now, &begun_ahead, sizeof drawn_now));
    }
}

int main(void)
{
    static const int lens[16] = {6144, 0, 0, 0, 0, 8192, 0, 0, 0, 0, -4137, -4096, 0, 0, -823, 0};
    kh_gx_init();
    for (int i = 0; i < 16; i++)
        proj.m[i] = lens[i];
    asked_scale = 2 | KH_SMOOTH;
    smooth = 1;
    poly_attr = 31u << 16 | 3u << 6;
    viewport[2] = 255, viewport[3] = 191;
    whole_height();
    sides();
    ring();
    far_blocks();
    for (float by = 0; by < 0.56f; by += 0.05f)
        turn(by, 0), turn(-by, 0), turn(by, 0.05f), turn(-by, -0.05f);
    next_begun();
    return result();
}
