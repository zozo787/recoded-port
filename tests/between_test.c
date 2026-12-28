/* The pictures drawn between two of the game's (make_between in gx3d.c): the
   camera there is where the game would have put it halfway, however fast it
   turns, and what is in between is halfway too. */
#include <math.h>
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
    for (float by = 0; by < 0.56f; by += 0.05f)
        turn(by, 0), turn(-by, 0), turn(by, 0.05f), turn(-by, -0.05f);
    return result();
}
