/*
 * The 3D engine: the geometry engine fed through the command FIFO
 * (0x04000400) and the command ports (0x04000440-0x040005CF), and the frames
 * it hands to the renderer (raster.c) when the game swaps buffers. video.c
 * shows the result as BG0 of the main engine.
 *
 * Geometry follows the hardware's fixed-point rules (20.12 matrices, row
 * vectors: a vertex is multiplied by position then projection). Edge marking
 * and fog are left out: the game never uses them (its SDK functions for them
 * are not in the cartridge, and nothing else writes their registers).
 */
#include "host.h"
#include "raster.h"

typedef struct {
    kh_s32 m[16]; /* row-major: m[row * 4 + col], 20.12 */
} Mtx;

typedef struct {
    float x, y, z, w;       /* clip space */
    float r, g, b;          /* 0..63 */
    float s, t;             /* texels */
    kh_u32 key;             /* of the place in its model */
} Vertex;

/* What the game sends to draw, before it is clipped: kept to draw the moments
   between two of its frames (KH_SMOOTH). */
typedef struct {
    Vertex v[4];
    int count, flat;
    kh_u32 key; /* the same from one frame to the next, wherever the model goes */
    kh_u32 attr, texparam, palbase, swap;
    kh_u8 viewport[4];
} Shape;

#define MAX_SHAPES 6144

#define MAX_VERTS 6144

/* --- Geometry state ------------------------------------------------------- */

static Mtx proj, pos, vec, tex;
static Mtx proj_stack, pos_stack[32], vec_stack[32];
static int proj_sp, pos_sp, stack_error;
static int mtx_mode;
static Mtx clip;
static int clip_dirty = 1;

static kh_s32 vtx[3];               /* last vertex, 4.12 */
static float cur_r = 63, cur_g = 63, cur_b = 63;
static kh_s32 cur_s, cur_t;          /* texcoord as given, 12.4 */
static kh_u32 poly_attr_next, poly_attr, tex_param, pal_base;
static kh_u16 dif, amb, spe, emi;
static int use_shininess, dif_as_color;
static kh_s32 light_vec[4][3];       /* transformed, 4.12 */
static kh_u16 light_color[4];
static kh_u8 shininess[128];
static int prim_type = -1;
static Vertex prim[4];
static int prim_count, prim_index;   /* vertices in the current primitive, total since BEGIN */
static kh_u8 viewport[4] = {0, 0, 255, 191};
static kh_u32 swap_param;

static Polygon *polys;               /* the frame being built */
static int poly_count, vert_count;
/* A frame the game has finished waits for the next VBlank, as on the
   hardware, and is drawn at the refresh that follows: the game's VBlank
   interrupt loads the palettes and moves the objects that go with it. So
   there can be, beside the frame being built, one waiting, one that VBlank
   took and the one last drawn. */
static Polygon poly_store[4][MAX_POLYS];
static Shape shape_store[4][MAX_SHAPES];
static int shape_counts[4];
static int smooth; /* asked for: KH_SMOOTH, as the frame being built began */
static int wide;   /* likewise KH_WIDE */
static int store_wide[4]; /* the lists' */
static int store_scenic[4]; /* whether they have anything seen in perspective */
static float store_view[4][16]; /* from the game's world to where it is seen, by the camera of each */
static float store_camera[4][16], store_lens[4][16]; /* the two parts of it: where the camera is, and its perspective */
static float store_eye[4];      /* the depth that the camera's own place has there */
static int store_viewed[4];     /* whether that is known */
static int flat; /* the shape being placed is not seen in perspective: part of the display */
/* How far the view goes to the left and right, in halves of the DS's screen. */
#define SIDEWAYS (wide ? KH_WIDTH / 256.0f : 1.0f)

/*
 * The game leaves out what is outside the DS's screen. That is not enough for a
 * wider picture, nor for the pictures drawn between two of the game's: what
 * comes in was not there before, so it has no place halfway, and what goes out
 * is gone too soon. Then the game's own tests (the box test below, and those
 * for its objects) take in more, in 256ths of half the screen: with the camera
 * brought back behind Sora, a frame turns by nearly half of the picture.
 */
static int reach(int up)
{
    int more = !smooth ? 256 : up ? 352 : 512;
    return up || !wide ? more : more * KH_WIDTH / 256;
}
static Polygon between[MAX_POLYS]; /* the moment between two frames */
static Polygon *volatile sent_list, *volatile next_list, *volatile drawn_list;
static int sent_count, next_count, drawn_count;
static kh_u32 sent_param, next_param, drawn_param; /* the swap command's */

static kh_u32 test_result[4];
static kh_s16 vec_result[3];
static int box_visible;

/* --- Output ---------------------------------------------------------------- */

static kh_u32 frames_drawn;
/* What the display shows: the last finished frame. The display may be
   composed from the platform's timer signal while a frame is being drawn,
   so a finished frame is copied to the buffer not shown, then shown. */
static kh_u32 color_out[2][192 * KH_MAX_SCALE * KH_WIDTH * KH_MAX_SCALE];
static kh_u8 alpha_out[2][192 * KH_MAX_SCALE * KH_WIDTH * KH_MAX_SCALE];
static int scale_out[2] = {1, 1}; /* with KH_FINE, KH_CRISP, KH_SMOOTH, KH_WIDE */
static int width_out[2] = {256, 256}, scenic_out[2];
static volatile int shown;
static volatile int drawing;
static kh_u32 loads_drawn; /* kh_vram_texture_loads() when it was drawn */

const void *kh_gx_color(void)
{
    return color_out[shown];
}

const kh_u8 *kh_gx_alpha(void)
{
    return alpha_out[shown];
}

/* How many pixels the picture has for one of the DS, each way. */
int kh_gx_scale(void)
{
    return scale_out[shown] & KH_SCALE;
}

/* Its width in pixels of the DS: 256, or KH_WIDTH with the DS's screen in the
   middle. */
int kh_gx_width(void)
{
    return width_out[shown];
}

/* Whether it is a view in perspective, which goes on beyond the DS's screen, and
   not pictures made for that screen (dialogues, menus). */
int kh_gx_scenic(void)
{
    return scenic_out[shown];
}

/* Whether its colours are 0x00BBGGRR, of 32 bits, instead of BGR555. */
int kh_gx_fine(void)
{
    return (scale_out[shown] & KH_FINE) != 0;
}

/* Whether slanted lines are to be drawn without steps (crisp.h). */
int kh_gx_crisp(void)
{
    return (scale_out[shown] & KH_CRISP) != 0;
}

/* The scale asked for, 1, 2 or 4, with KH_FINE, KH_CRISP, KH_SMOOTH and KH_WIDE
   (raster.h): by the window's menu, or by KH_3D_SCALE, KH_3D_FINE, KH_3D_CRISP,
   KH_3D_SMOOTH and KH_3D_WIDE. The DS's own size keeps the DS's picture. */
static int wanted_scale(void)
{
    int scale = kh_window_scale();
    if (!scale) {
        const char *v = kh_getenv("KH_3D_SCALE");
        scale = (v ? *v - '0' : 1) + (kh_env_flag("KH_3D_FINE") ? KH_FINE : 0) + (kh_env_flag("KH_3D_CRISP") ? KH_CRISP : 0)
                + (kh_env_flag("KH_3D_SMOOTH") ? KH_SMOOTH : 0) + (kh_env_flag("KH_3D_WIDE") ? KH_WIDE : 0);
    }
    int more = scale & (KH_FINE | KH_CRISP | KH_SMOOTH | KH_WIDE);
    scale &= KH_SCALE;
    return scale >= 4 ? 4 + more : scale >= 2 ? 2 + more : 1;
}

static kh_u32 moments;

kh_u32 kh_gx_moments(void)
{
    return moments;
}

kh_u32 kh_gx_frames(void)
{
    return frames_drawn;
}

/* --- Matrices -------------------------------------------------------------- */

static void identity(Mtx *m)
{
    kh_memset(m, 0, sizeof *m);
    m->m[0] = m->m[5] = m->m[10] = m->m[15] = 0x1000;
}

/* r = a * b */
static void mul(Mtx *r, const Mtx *a, const Mtx *b)
{
    Mtx t;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            kh_s64 s = 0;
            for (int k = 0; k < 4; k++)
                s += (kh_s64)a->m[i * 4 + k] * b->m[k * 4 + j];
            t.m[i * 4 + j] = (kh_s32)(s >> 12);
        }
    *r = t;
}

static Mtx *current(void)
{
    switch (mtx_mode) {
    case 0: return &proj;
    case 3: return &tex;
    default: return &pos;
    }
}

/* Apply n (on the left) to the current matrix; mode 2 also to the vector
   matrix, unless only the position should change. */
static void mult(const Mtx *n, int position_only)
{
    if (mtx_mode == 2) {
        mul(&pos, n, &pos);
        if (!position_only)
            mul(&vec, n, &vec);
    } else {
        Mtx *c = current();
        mul(c, n, c);
    }
    clip_dirty = 1;
}

static void load(const Mtx *n)
{
    if (mtx_mode == 2) {
        pos = *n;
        vec = *n;
    } else {
        *current() = *n;
    }
    clip_dirty = 1;
}

static void update_clip(void)
{
    if (clip_dirty) {
        mul(&clip, &pos, &proj);
        clip_dirty = 0;
    }
}

static int stack_index(kh_u32 param)
{
    int n = (int)(param & 63);
    return n >= 32 ? n - 64 : n;
}

/* --- Lighting --------------------------------------------------------------- */

static float channel(kh_u16 c, int shift)
{
    return (float)((c >> shift) & 31);
}

static void set_color15(kh_u16 c)
{
    cur_r = channel(c, 0) * 2 + (channel(c, 0) > 0);
    cur_g = channel(c, 5) * 2 + (channel(c, 5) > 0);
    cur_b = channel(c, 10) * 2 + (channel(c, 10) > 0);
}

static kh_s32 s10(kh_u32 v)
{
    return (kh_s32)(v << 22) >> 22;
}

static void normal(kh_u32 param)
{
    kh_s32 n[3] = {s10(param) << 3, s10(param >> 10) << 3, s10(param >> 20) << 3};
    kh_s32 t[3];
    for (int j = 0; j < 3; j++)
        t[j] = (kh_s32)(((kh_s64)n[0] * vec.m[j] + (kh_s64)n[1] * vec.m[4 + j] + (kh_s64)n[2] * vec.m[8 + j]) >> 12);
    if (((tex_param >> 30) & 3) == 2) {
        /* Texture coordinates from the normal (environment mapping). */
        cur_s = (kh_s32)(((kh_s64)n[0] * tex.m[0] + (kh_s64)n[1] * tex.m[4] + (kh_s64)n[2] * tex.m[8]) >> 20)
                + (kh_s32)(kh_s16)(cur_s);
        cur_t = (kh_s32)(((kh_s64)n[0] * tex.m[1] + (kh_s64)n[1] * tex.m[5] + (kh_s64)n[2] * tex.m[9]) >> 20)
                + (kh_s32)(kh_s16)(cur_t);
    }
    float r = channel(emi, 0), g = channel(emi, 5), b = channel(emi, 10);
    for (int i = 0; i < 4; i++) {
        if (!(poly_attr >> i & 1))
            continue;
        float d = -(float)((kh_s64)light_vec[i][0] * t[0] + (kh_s64)light_vec[i][1] * t[1]
                           + (kh_s64)light_vec[i][2] * t[2]) / (4096.0f * 4096.0f);
        if (d < 0)
            d = 0;
        /* Half vector between the light and the line of sight (0, 0, -1). */
        float hx = light_vec[i][0] / 4096.0f / 2, hy = light_vec[i][1] / 4096.0f / 2,
              hz = (light_vec[i][2] / 4096.0f - 1) / 2;
        float sp = -(hx * t[0] + hy * t[1] + hz * t[2]) / 4096.0f;
        if (sp < 0)
            sp = 0;
        sp = sp * sp;
        if (sp > 1)
            sp = 1;
        if (use_shininess)
            sp = shininess[(int)(sp * 127)] / 255.0f;
        kh_u16 lc = light_color[i];
        r += channel(lc, 0) * (channel(spe, 0) * sp + channel(dif, 0) * d + channel(amb, 0)) / 31;
        g += channel(lc, 5) * (channel(spe, 5) * sp + channel(dif, 5) * d + channel(amb, 5)) / 31;
        b += channel(lc, 10) * (channel(spe, 10) * sp + channel(dif, 10) * d + channel(amb, 10)) / 31;
    }
    cur_r = (r > 31 ? 31 : r) * 2 + 1;
    cur_g = (g > 31 ? 31 : g) * 2 + 1;
    cur_b = (b > 31 ? 31 : b) * 2 + 1;
}

static void texcoord(kh_u32 param)
{
    kh_s32 s = (kh_s16)param, t = (kh_s16)(param >> 16);
    if (((tex_param >> 30) & 3) == 1) {
        cur_s = (kh_s32)(((kh_s64)s * tex.m[0] + (kh_s64)t * tex.m[4] + tex.m[8] + tex.m[12]) >> 12);
        cur_t = (kh_s32)(((kh_s64)s * tex.m[1] + (kh_s64)t * tex.m[5] + tex.m[9] + tex.m[13]) >> 12);
    } else {
        cur_s = s;
        cur_t = t;
    }
}

/* --- Polygons --------------------------------------------------------------- */

static void lerp(Vertex *o, const Vertex *a, const Vertex *b, float f)
{
    o->x = a->x + (b->x - a->x) * f;
    o->y = a->y + (b->y - a->y) * f;
    o->z = a->z + (b->z - a->z) * f;
    o->w = a->w + (b->w - a->w) * f;
    o->r = a->r + (b->r - a->r) * f;
    o->g = a->g + (b->g - a->g) * f;
    o->b = a->b + (b->b - a->b) * f;
    o->s = a->s + (b->s - a->s) * f;
    o->t = a->t + (b->t - a->t) * f;
}

/* Clip against one plane: keep where sign * coord <= w. */
static int clip_plane(Vertex *out, const Vertex *in, int n, int axis, float sign, float far)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const Vertex *a = &in[i], *b = &in[(i + 1) % n];
        float ca = (&a->x)[axis] * sign, cb = (&b->x)[axis] * sign;
        float da = a->w * far - ca, db = b->w * far - cb;
        if (da >= 0)
            out[m++] = *a;
        if ((da >= 0) != (db >= 0) && m < 2 * MAX_POLY_VERTS) {
            float f = da / (da - db);
            lerp(&out[m++], a, b, f);
        }
    }
    return m;
}

static void place(const Vertex *in, int n);

extern int NNS_G3dGlb_cameraMtx[]; /* the game's camera: 4 rows of 3 */

static void note_view(int store)
{
    const int *c = NNS_G3dGlb_cameraMtx;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float v = i == 3 ? (float)proj.m[12 + j] : 0;
            for (int k = 0; k < 3; k++)
                v += (float)c[3 * i + k] / 4096 * (float)proj.m[4 * k + j];
            store_view[store][4 * i + j] = v / 4096;
            store_camera[store][4 * i + j] = j < 3 ? (float)c[3 * i + j] / 4096 : i == 3;
            store_lens[store][4 * i + j] = (float)proj.m[4 * i + j] / 4096;
        }
    store_eye[store] = (float)proj.m[14] / 4096;
    store_viewed[store] = 1;
}

static void submit(const Vertex *in, int n)
{
    int store = (int)(polys - poly_store[0]) / MAX_POLYS;
    flat = !proj.m[3] && !proj.m[7] && !proj.m[11];
    if (smooth && shape_counts[store] < MAX_SHAPES) {
        if (!flat && !store_viewed[store])
            note_view(store);
        Shape *p = &shape_store[store][shape_counts[store]++];
        kh_u32 key = (kh_u32)n;
        for (int i = 0; i < n; i++) {
            p->v[i] = in[i];
            key = key * 0x01000193u ^ in[i].key;
        }
        p->count = n;
        p->flat = flat;
        p->key = key;
        p->attr = poly_attr;
        p->texparam = tex_param;
        p->palbase = pal_base;
        p->swap = swap_param;
        kh_memcpy(p->viewport, viewport, 4);
    }
    place(in, n);
}

static kh_u32 refused, unseen; /* polygons without room, frames that came too early for the display: tell() */

enum { VEIL = 0x8000 }; /* a depth, of 24 bits: just behind the glass */

static void place(const Vertex *in, int n)
{
    if (kh_trace("gxv")) {
        kh_log("[gxv] attr %08x tex %08x:", poly_attr, tex_param);
        for (int i = 0; i < n; i++)
            kh_log(" (%d %d %d %d)", (int)(in[i].x * 4096), (int)(in[i].y * 4096), (int)(in[i].z * 4096),
                   (int)(in[i].w * 4096));
        kh_log("\n");
    }
    if (poly_count >= MAX_POLYS || vert_count + n > MAX_VERTS) {
        refused++;
        return;
    }
    /* Far plane: a polygon that crosses it is hidden unless attr bit 12. */
    int beyond = 0, outside[6] = {0};
    for (int i = 0; i < n; i++) {
        if (in[i].z > in[i].w)
            beyond++;
        outside[0] += in[i].x > in[i].w * SIDEWAYS;
        outside[1] += in[i].x < -in[i].w * SIDEWAYS;
        outside[2] += in[i].y > in[i].w;
        outside[3] += in[i].y < -in[i].w;
        outside[4] += in[i].z > in[i].w;
        outside[5] += in[i].z < -in[i].w;
    }
    for (int k = 0; k < 6; k++)
        if (outside[k] == n)
            return;
    if (beyond && !(poly_attr & (1u << 12)))
        return;
    Vertex buf_a[2 * MAX_POLY_VERTS + 2], buf_b[2 * MAX_POLY_VERTS + 2];
    kh_memcpy(buf_a, in, sizeof(Vertex) * (kh_u32)n);
    Vertex *a = buf_a, *b = buf_b;
    for (int axis = 0; axis < 3 && n; axis++) {
        float far = axis ? 1 : SIDEWAYS;
        n = clip_plane(b, a, n, axis, 1, far);
        Vertex *t = a; a = b; b = t;
        n = clip_plane(b, a, n, axis, -1, far);
        t = a; a = b; b = t;
    }
    if (n < 3)
        return;
    if (n > MAX_POLY_VERTS)
        n = MAX_POLY_VERTS;
    Polygon *p = &polys[poly_count];
    float vx = viewport[0] + (wide ? KH_SIDE : 0), vy = viewport[1];
    float vw = (float)(viewport[2] - viewport[0] + 1), vh = (float)(viewport[3] - viewport[1] + 1);
    p->wbuffer = (swap_param >> 1) & 1;
    p->moved = 0;
    p->ymin = 1e9f;
    p->ymax = -1e9f;
    for (int i = 0; i < n; i++) {
        const Vertex *v = &a[i];
        float w = v->w;
        if (w <= 0)
            w = 1.0f / 4096;
        ScreenVertex *s = &p->v[i];
        float iw = 1.0f / w;
        s->x = (v->x * iw + 1) * vw / 2 + vx;
        s->y = 192 - ((v->y * iw + 1) * vh / 2 + vy); /* the viewport counts its lines from the bottom one */
        if (p->wbuffer)
            s->depth = w * 4096;
        else
            s->depth = ((v->z * iw) * 0x4000 + 0x3FFF) * 0x200;
        s->iw = iw;
        s->r = v->r * iw;
        s->g = v->g * iw;
        s->b = v->b * iw;
        s->s = v->s * iw;
        s->t = v->t * iw;
        if (s->y < p->ymin)
            p->ymin = s->y;
        if (s->y > p->ymax)
            p->ymax = s->y;
    }
    int plain = !(tex_param >> 26 & 7), counter = !plain && !(poly_attr >> 24 & 63) && p->v[0].depth < 0 && p->ymax < 60;
    int veil = !plain && !p->wbuffer && p->v[0].depth >= 0 && p->v[0].depth < VEIL;
    if (wide && flat && (plain || counter || veil)) {
        /* A plain rectangle of the display, as behind the commands: it goes with
           them (video.c). So do the figures of a score, at the top and in front
           of everything; those of a blow and the mark on an enemy have a number
           of their own. So does the veil of code down both sides while a backdoor
           is looked for, with its lines and squares: it alone is that near. What
           covers the whole screen covers the picture. */
        float from = 1e9f, to = -1e9f;
        for (int i = 0; i < n; i++) {
            float x = p->v[i].x - KH_SIDE;
            from = x < from ? x : from;
            to = x > to ? x : to;
        }
        int whole = from < 3 && to > 253;
        p->moved = whole ? 0 : kh_spread(from < 0 ? 0 : (int)from, to > 256 ? 255 : (int)to - 1);
        for (int i = 0; i < n; i++)
            if (!whole)
                p->v[i].x += p->moved;
            else
                p->v[i].x = p->v[i].x < KH_WIDTH / 2 ? 0 : KH_WIDTH;
    }
    if (!flat && !(polys == between))
        store_scenic[(polys - poly_store[0]) / MAX_POLYS] = 1;
    /* Facing: with y pointing down, a counter-clockwise outline is the front. */
    float area = 0;
    for (int i = 0; i < n; i++) {
        const ScreenVertex *u = &p->v[i], *v = &p->v[(i + 1) % n];
        area += u->x * v->y - v->x * u->y;
    }
    int front = area < 0;
    if (area != 0 && !(poly_attr & (front ? 0x80u : 0x40u)))
        return;
    p->count = n;
    p->attr = poly_attr;
    p->texparam = tex_param;
    p->palbase = pal_base;
    int alpha = (int)((poly_attr >> 16) & 31);
    int format = (int)((tex_param >> 26) & 7);
    p->translucent = (alpha && alpha < 31) || format == 1 || format == 6 || ((poly_attr >> 4) & 3) == 3;
    poly_count++;
    vert_count += n;
}

static void vertex(void)
{
    if (prim_type < 0)
        return;
    update_clip();
    Vertex *v = &prim[prim_count];
    kh_s32 x = vtx[0], y = vtx[1], z = vtx[2];
    const kh_s32 *c = clip.m;
    v->x = (float)(((kh_s64)x * c[0] + (kh_s64)y * c[4] + (kh_s64)z * c[8] + ((kh_s64)c[12] << 12)) >> 12) / 4096;
    v->y = (float)(((kh_s64)x * c[1] + (kh_s64)y * c[5] + (kh_s64)z * c[9] + ((kh_s64)c[13] << 12)) >> 12) / 4096;
    v->z = (float)(((kh_s64)x * c[2] + (kh_s64)y * c[6] + (kh_s64)z * c[10] + ((kh_s64)c[14] << 12)) >> 12) / 4096;
    v->w = (float)(((kh_s64)x * c[3] + (kh_s64)y * c[7] + (kh_s64)z * c[11] + ((kh_s64)c[15] << 12)) >> 12) / 4096;
    v->key = ((kh_u32)x * 0x9E3779B1u ^ (kh_u32)y) * 0x85EBCA77u ^ (kh_u32)z;
    v->r = cur_r;
    v->g = cur_g;
    v->b = cur_b;
    kh_s32 s = cur_s, t = cur_t;
    if (((tex_param >> 30) & 3) == 3) {
        s += (kh_s32)(((kh_s64)x * tex.m[0] + (kh_s64)y * tex.m[4] + (kh_s64)z * tex.m[8]) >> 24);
        t += (kh_s32)(((kh_s64)x * tex.m[1] + (kh_s64)y * tex.m[5] + (kh_s64)z * tex.m[9]) >> 24);
    }
    v->s = s / 16.0f;
    v->t = t / 16.0f;
    prim_count++;
    prim_index++;
    Vertex q[4];
    switch (prim_type) {
    case 0: /* triangles */
        if (prim_count == 3) {
            submit(prim, 3);
            prim_count = 0;
        }
        break;
    case 1: /* quads */
        if (prim_count == 4) {
            submit(prim, 4);
            prim_count = 0;
        }
        break;
    case 2: /* triangle strip */
        if (prim_count == 3) {
            if (prim_index & 1) {
                submit(prim, 3);
            } else {
                q[0] = prim[1];
                q[1] = prim[0];
                q[2] = prim[2];
                submit(q, 3);
            }
            prim[0] = prim[1];
            prim[1] = prim[2];
            prim_count = 2;
        }
        break;
    case 3: /* quad strip */
        if (prim_count == 4) {
            q[0] = prim[0];
            q[1] = prim[1];
            q[2] = prim[3];
            q[3] = prim[2];
            submit(q, 4);
            prim[0] = prim[2];
            prim[1] = prim[3];
            prim_count = 2;
        }
        break;
    }
}

/* --- Commands ------------------------------------------------------------- */

static const kh_u8 param_count[256] = {
    [0x10] = 1, [0x12] = 1, [0x13] = 1, [0x14] = 1, [0x16] = 16, [0x17] = 12, [0x18] = 16,
    [0x19] = 12, [0x1A] = 9, [0x1B] = 3, [0x1C] = 3, [0x20] = 1, [0x21] = 1, [0x22] = 1,
    [0x23] = 2, [0x24] = 1, [0x25] = 1, [0x26] = 1, [0x27] = 1, [0x28] = 1, [0x29] = 1,
    [0x2A] = 1, [0x2B] = 1, [0x30] = 1, [0x31] = 1, [0x32] = 1, [0x33] = 1, [0x34] = 32,
    [0x40] = 1, [0x50] = 1, [0x60] = 1, [0x70] = 3, [0x71] = 2, [0x72] = 1,
};

static void render(void);

static void matrix_from(Mtx *m, const kh_u32 *p, int rows, int cols)
{
    identity(m);
    for (int i = 0; i < rows; i++)
        for (int j = 0; j < cols; j++)
            m->m[i * 4 + j] = (kh_s32)p[i * cols + j];
}

static kh_u32 cmd_counts[256];

static void execute(int cmd, const kh_u32 *p)
{
    Mtx m;
    cmd_counts[cmd & 255]++;
    static int in_prim, shown;
    if (cmd == 0x40)
        in_prim = 1;
    if (kh_trace("gxc") && in_prim && shown < 60 && ++shown)
        kh_log("[gxc] %02x %08x %08x prim %d count %d\n", cmd, param_count[cmd] ? p[0] : 0, param_count[cmd] > 1 ? p[1] : 0, prim_type, prim_count);
    if (kh_trace("gxcmd")) { /* every command, to compare two builds */
        kh_log("[gxcmd] %02x", cmd);
        for (int i = 0; i < param_count[cmd]; i++)
            kh_log(" %08x", p[i]);
        kh_log("\n");
    }
    if (cmd == 0x41)
        in_prim = 0;
    switch (cmd) {
    case 0x10:
        mtx_mode = (int)(p[0] & 3);
        break;
    case 0x11: /* push */
        if (mtx_mode == 0) {
            if (proj_sp)
                stack_error = 1;
            proj_stack = proj;
            proj_sp = 1;
        } else if (mtx_mode == 3) {
            break;
        } else {
            if (pos_sp >= 31)
                stack_error = 1;
            pos_stack[pos_sp & 31] = pos;
            vec_stack[pos_sp & 31] = vec;
            pos_sp = (pos_sp + 1) & 63;
        }
        break;
    case 0x12: /* pop */
        if (mtx_mode == 0) {
            proj_sp = 0;
            proj = proj_stack;
        } else if (mtx_mode != 3) {
            pos_sp = (pos_sp - stack_index(p[0])) & 63;
            if (pos_sp >= 31)
                stack_error = 1;
            pos = pos_stack[pos_sp & 31];
            vec = vec_stack[pos_sp & 31];
        }
        clip_dirty = 1;
        break;
    case 0x13: /* store */
        if (mtx_mode == 0) {
            proj_stack = proj;
        } else if (mtx_mode != 3) {
            int i = (int)(p[0] & 31);
            if (i == 31)
                stack_error = 1;
            pos_stack[i] = pos;
            vec_stack[i] = vec;
        }
        break;
    case 0x14: /* restore */
        if (mtx_mode == 0) {
            proj = proj_stack;
        } else if (mtx_mode != 3) {
            int i = (int)(p[0] & 31);
            if (i == 31)
                stack_error = 1;
            pos = pos_stack[i];
            vec = vec_stack[i];
        }
        clip_dirty = 1;
        break;
    case 0x15:
        identity(&m);
        load(&m);
        break;
    case 0x16:
        matrix_from(&m, p, 4, 4);
        load(&m);
        break;
    case 0x17:
        matrix_from(&m, p, 4, 3);
        load(&m);
        break;
    case 0x18:
        matrix_from(&m, p, 4, 4);
        mult(&m, 0);
        break;
    case 0x19:
        matrix_from(&m, p, 4, 3);
        mult(&m, 0);
        break;
    case 0x1A:
        matrix_from(&m, p, 3, 3);
        mult(&m, 0);
        break;
    case 0x1B: /* scale: the vector matrix keeps its scale */
        identity(&m);
        m.m[0] = (kh_s32)p[0];
        m.m[5] = (kh_s32)p[1];
        m.m[10] = (kh_s32)p[2];
        mult(&m, 1);
        break;
    case 0x1C:
        identity(&m);
        m.m[12] = (kh_s32)p[0];
        m.m[13] = (kh_s32)p[1];
        m.m[14] = (kh_s32)p[2];
        mult(&m, 0);
        break;
    case 0x20:
        set_color15((kh_u16)p[0]);
        break;
    case 0x21:
        normal(p[0]);
        break;
    case 0x22:
        texcoord(p[0]);
        break;
    case 0x23:
        vtx[0] = (kh_s16)p[0];
        vtx[1] = (kh_s16)(p[0] >> 16);
        vtx[2] = (kh_s16)p[1];
        vertex();
        break;
    case 0x24:
        vtx[0] = s10(p[0]) << 6;
        vtx[1] = s10(p[0] >> 10) << 6;
        vtx[2] = s10(p[0] >> 20) << 6;
        vertex();
        break;
    case 0x25:
        vtx[0] = (kh_s16)p[0];
        vtx[1] = (kh_s16)(p[0] >> 16);
        vertex();
        break;
    case 0x26:
        vtx[0] = (kh_s16)p[0];
        vtx[2] = (kh_s16)(p[0] >> 16);
        vertex();
        break;
    case 0x27:
        vtx[1] = (kh_s16)p[0];
        vtx[2] = (kh_s16)(p[0] >> 16);
        vertex();
        break;
    case 0x28:
        vtx[0] += s10(p[0]);
        vtx[1] += s10(p[0] >> 10);
        vtx[2] += s10(p[0] >> 20);
        vertex();
        break;
    case 0x29:
        poly_attr_next = p[0];
        break;
    case 0x2A:
        tex_param = p[0];
        break;
    case 0x2B:
        pal_base = p[0] & 0x1FFF;
        break;
    case 0x30:
        dif = (kh_u16)(p[0] & 0x7FFF);
        amb = (kh_u16)((p[0] >> 16) & 0x7FFF);
        dif_as_color = (p[0] >> 15) & 1;
        if (dif_as_color)
            set_color15(dif);
        break;
    case 0x31:
        spe = (kh_u16)(p[0] & 0x7FFF);
        emi = (kh_u16)((p[0] >> 16) & 0x7FFF);
        use_shininess = (p[0] >> 15) & 1;
        break;
    case 0x32: {
        int i = (int)(p[0] >> 30);
        kh_s32 l[3] = {s10(p[0]) << 3, s10(p[0] >> 10) << 3, s10(p[0] >> 20) << 3};
        for (int j = 0; j < 3; j++)
            light_vec[i][j] = (kh_s32)(((kh_s64)l[0] * vec.m[j] + (kh_s64)l[1] * vec.m[4 + j]
                                        + (kh_s64)l[2] * vec.m[8 + j]) >> 12);
        break;
    }
    case 0x33:
        light_color[p[0] >> 30] = (kh_u16)(p[0] & 0x7FFF);
        break;
    case 0x34:
        for (int i = 0; i < 32; i++)
            for (int k = 0; k < 4; k++)
                shininess[i * 4 + k] = (kh_u8)(p[i] >> (k * 8));
        break;
    case 0x40:
        prim_type = (int)(p[0] & 3);
        prim_count = prim_index = 0;
        poly_attr = poly_attr_next;
        break;
    case 0x41:
        prim_type = -1;
        break;
    case 0x50:
        swap_param = p[0];
        render();
        break;
    case 0x60:
        viewport[0] = (kh_u8)p[0];
        viewport[1] = (kh_u8)(p[0] >> 8);
        viewport[2] = (kh_u8)(p[0] >> 16);
        viewport[3] = (kh_u8)(p[0] >> 24);
        break;
    case 0x70: { /* box test: visible if any corner is inside the view volume */
        kh_s32 x = (kh_s16)p[0], y = (kh_s16)(p[0] >> 16), z = (kh_s16)p[1];
        kh_s32 w = (kh_s16)(p[1] >> 16), h = (kh_s16)p[2], d = (kh_s16)(p[2] >> 16);
        update_clip();
        int out[6] = {0}, across = reach(0), upward = reach(1);
        for (int k = 0; k < 8; k++) {
            kh_s64 cx = x + (k & 1 ? w : 0), cy = y + (k & 2 ? h : 0), cz = z + (k & 4 ? d : 0);
            const kh_s32 *c = clip.m;
            kh_s64 v[4];
            for (int j = 0; j < 4; j++)
                v[j] = (cx * c[j] + cy * c[4 + j] + cz * c[8 + j] + ((kh_s64)c[12 + j] << 12)) >> 12;
            kh_s64 far = v[3] * across / 256, tall = v[3] * upward / 256;
            out[0] += v[0] > far;
            out[1] += v[0] < -far;
            out[2] += v[1] > tall;
            out[3] += v[1] < -tall;
            out[4] += v[2] > v[3];
            out[5] += v[2] < -v[3];
        }
        box_visible = 1;
        for (int k = 0; k < 6; k++)
            if (out[k] == 8)
                box_visible = 0;
        break;
    }
    case 0x71: {
        vtx[0] = (kh_s16)p[0];
        vtx[1] = (kh_s16)(p[0] >> 16);
        vtx[2] = (kh_s16)p[1];
        update_clip();
        const kh_s32 *c = clip.m;
        for (int j = 0; j < 4; j++)
            test_result[j] = (kh_u32)(((kh_s64)vtx[0] * c[j] + (kh_s64)vtx[1] * c[4 + j]
                                       + (kh_s64)vtx[2] * c[8 + j] + ((kh_s64)c[12 + j] << 12)) >> 12);
        break;
    }
    case 0x72: {
        kh_s32 n[3] = {s10(p[0]) << 3, s10(p[0] >> 10) << 3, s10(p[0] >> 20) << 3};
        for (int j = 0; j < 3; j++)
            vec_result[j] = (kh_s16)(((kh_s64)n[0] * vec.m[j] + (kh_s64)n[1] * vec.m[4 + j]
                                      + (kh_s64)n[2] * vec.m[8 + j]) >> 12);
        break;
    }
    default:
        break;
    }
}

/* Packed FIFO state: up to four command bytes, then their parameters. */
static kh_u8 fifo_cmds[4];
static int fifo_ncmds, fifo_cur;
static kh_u32 params[32];
static int nparams;
/* Command port state: the command whose parameters are being written. */
static int port_cmd = -1;

static void fifo_next(void)
{
    while (fifo_cur < fifo_ncmds && !param_count[fifo_cmds[fifo_cur]]) {
        execute(fifo_cmds[fifo_cur], params);
        fifo_cur++;
    }
}

static void fifo_word(kh_u32 w)
{
    if (fifo_cur < fifo_ncmds) {
        params[nparams++] = w;
        int cmd = fifo_cmds[fifo_cur];
        if (nparams >= param_count[cmd]) {
            execute(cmd, params);
            nparams = 0;
            fifo_cur++;
            fifo_next();
        }
        return;
    }
    fifo_ncmds = 0;
    fifo_cur = 0;
    nparams = 0;
    for (int i = 0; i < 4; i++) {
        kh_u8 c = (kh_u8)(w >> (i * 8));
        fifo_cmds[fifo_ncmds++] = c;
    }
    /* Trailing NOPs are not commands. */
    while (fifo_ncmds && !fifo_cmds[fifo_ncmds - 1])
        fifo_ncmds--;
    fifo_next();
}

static kh_u32 gxstat_irq_mode;

void kh_gx_write(kh_u32 addr, kh_u32 value)
{
    kh_u32 off = addr - KH_IO_PAGE;
    if (!polys)
        polys = poly_store[0];
    if (off >= 0x400 && off < 0x440) {
        fifo_word(value);
    } else if (off >= 0x440 && off < 0x5D0) {
        int cmd = (int)((off - 0x400) >> 2);
        int n = param_count[cmd];
        if (!n) {
            execute(cmd, params);
            port_cmd = -1;
            return;
        }
        if (port_cmd != cmd) {
            port_cmd = cmd;
            nparams = 0;
        }
        params[nparams++] = value;
        if (nparams >= n) {
            execute(cmd, params);
            nparams = 0;
            port_cmd = -1;
        }
    } else if (off == 0x600) {
        if (value & 0x8000)
            stack_error = 0;
        gxstat_irq_mode = value & 0xC0000000u;
        if (gxstat_irq_mode)
            kh_if_raise(1u << 21);
    }
}

void kh_gx_before_read(kh_u32 addr, int size)
{
    (void)addr;
    (void)size;
    update_clip();
    kh_u32 stat = (box_visible ? 2u : 0) | ((kh_u32)(pos_sp & 31) << 8) | ((kh_u32)proj_sp << 13)
                  | (stack_error ? 0x8000u : 0) | (1u << 25) | (1u << 26) | gxstat_irq_mode;
    KH_REG32(0x04000600) = stat;
    KH_REG32(0x04000604) = (kh_u32)poly_count | ((kh_u32)vert_count << 16);
    for (int i = 0; i < 4; i++)
        KH_REG32(0x04000620 + i * 4) = test_result[i];
    for (int i = 0; i < 3; i++)
        KH_REG16(0x04000630 + i * 2) = (kh_u16)vec_result[i];
    for (int i = 0; i < 16; i++)
        KH_REG32(0x04000640 + i * 4) = (kh_u32)clip.m[i];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            KH_REG32(0x04000680 + (i * 3 + j) * 4) = (kh_u32)vec.m[i * 4 + j];
    KH_REG16(0x04000320) = 46; /* RDLINES_COUNT: no line buffer underflow */
}

/* --- Rendering (raster.c draws) -------------------------------------------- */

/* The texture image and palette slots, looked up once per frame drawn. */
static const kh_u8 *tex_slot[4], *pal_slot[8];

static int compare_y(const Polygon *a, const Polygon *b)
{
    if (a->ymax != b->ymax)
        return a->ymax < b->ymax ? -1 : 1;
    return a->ymin < b->ymin ? -1 : a->ymin > b->ymin;
}

/* KH_TRACE=gxfx: the effects a frame uses, whenever that changes. */
static void trace_effects(const Polygon *list, int count)
{
    static kh_u32 last;
    int shadow = 0, mask = 0, fogged = 0, ids = 0, wire = 0;
    kh_u8 seen[64] = {0};
    for (int i = 0; i < count; i++) {
        kh_u32 a = list[i].attr;
        int id = (int)(a >> 24 & 63);
        if ((a >> 4 & 3) == 3) {
            shadow += id != 0;
            mask += id == 0;
        }
        fogged += (int)(a >> 15 & 1);
        wire += !(a >> 16 & 31);
        ids += !seen[id];
        seen[id] = 1;
    }
    kh_u32 sum = KH_REG16(0x04000060);
    sum = sum * 31 + (kh_u32)(shadow > 0) + 2 * (kh_u32)(mask > 0) + 4 * (kh_u32)(fogged > 0) + 8 * (kh_u32)(wire > 0);
    for (kh_u32 r = 0x04000330; r < 0x04000340; r += 4)
        sum = sum * 31 + KH_REG32(r);
    for (kh_u32 r = 0x04000350; r < 0x04000380; r += 4)
        sum = sum * 31 + KH_REG32(r);
    if (sum == last)
        return;
    last = sum;
    kh_log("[gxfx] frame %u: DISP3DCNT %04x clear %08x/%04x polygons %d, shadow %d, mask %d, fogged %d, wire %d, "
           "IDs %d, W %d; edges",
           kh_frame_count(), KH_REG16(0x04000060), KH_REG32(0x04000350), KH_REG16(0x04000354), count, shadow, mask,
           fogged, wire, ids, count ? list[0].wbuffer : 0);
    for (int i = 0; i < 8; i++)
        kh_log(" %04x", KH_REG16(0x04000330 + 2 * i));
    kh_log("; fog %08x offset %04x table", KH_REG32(0x04000358), KH_REG16(0x0400035C));
    for (int i = 0; i < 32; i++)
        kh_log(" %02x", KH_REG8(0x04000360 + i));
    kh_log("\n");
}

/* KH_GX_DUMP=1: with each screenshot, what the last frame was drawn from
   (gx_<frame>.bin beside it), for tools/gx_replay.py. */
void kh_gx_dump(const char *path)
{
    int fd = kh_file_open(path, 1);
    if (fd < 0)
        return;
    kh_u32 head[4] = {0x31584750 /* PGX1 */, (kh_u32)drawn_count, sizeof(Polygon), drawn_param};
    kh_u64 at = 0;
    kh_file_write(fd, at, head, sizeof head);
    at += sizeof head;
    kh_file_write(fd, at, (const void *)KH_HW(KH_IO_ALIAS), 0x1000);
    at += 0x1000;
    static const kh_u8 none[0x20000];
    for (int i = 0; i < 4; i++, at += 0x20000)
        kh_file_write(fd, at, tex_slot[i] ? tex_slot[i] : none, 0x20000);
    for (int i = 0; i < 8; i++, at += 0x4000)
        kh_file_write(fd, at, pal_slot[i] ? pal_slot[i] : none, 0x4000);
    kh_file_write(fd, at, drawn_list, (kh_u32)drawn_count * sizeof(Polygon));
    kh_file_close(fd);
}

static kh_u32 lists; /* counts those the game sent and those made between two */

/* What there is to draw of a list, with the textures as they are now. */
static const Raster *frame_of(Polygon *list, int count, int store, kh_u32 number, kh_u32 param)
{
    static Raster r;
    r.number = number;
    r.loads = kh_vram_texture_loads();
    for (int i = 0; i < 4; i++)
        r.textures[i] = (kh_u32)(tex_slot[i] = kh_vram_slot(KH_TEX_IMAGE, i));
    for (int i = 0; i < 8; i++)
        r.palettes[i] = (kh_u32)(pal_slot[i] = kh_vram_palette_slot(KH_TEX_PALETTE, i));
    for (int i = 0; i < 32; i++)
        r.toon[i] = KH_REG16(0x04000380 + i * 2);
    r.control = KH_REG16(0x04000060);
    r.alpha_ref = KH_REG8(0x04000340);
    r.clear = KH_REG32(0x04000350);
    r.clear_depth = KH_REG16(0x04000354);
    /* Opaque polygons first, then translucent ones (sorted by y unless the
       game asked for its own order). */
    static kh_u16 order[MAX_POLYS];
    int k = 0;
    for (int i = 0; i < count; i++)
        if (!list[i].translucent)
            order[k++] = (kh_u16)i;
    int first_translucent = k;
    for (int i = 0; i < count; i++)
        if (list[i].translucent)
            order[k++] = (kh_u16)i;
    if (!(param & 1)) {
        for (int i = first_translucent + 1; i < k; i++) {
            kh_u16 v = order[i];
            int j = i - 1;
            while (j >= first_translucent && compare_y(&list[order[j]], &list[v]) > 0) {
                order[j + 1] = order[j];
                j--;
            }
            order[j + 1] = v;
        }
    }
    scale_out[!shown] = wanted_scale();
    r.scale = scale_out[!shown] & KH_SCALE;
    r.width = width_out[!shown] = store_wide[store] ? KH_WIDTH : 256;
    /* A menu shows a model through a hole of its own pictures: with nothing
       behind the 3D, it is not a view either. */
    int scenic = scenic_out[!shown] = store_scenic[store] && (r.clear >> 16 & 31);
    for (int i = 0; i < count && !scenic; i++) { /* shown as on the DS */
        for (int k = 0; k < list[i].count; k++)
            list[i].v[k].x -= list[i].moved;
        list[i].moved = 0;
    }
    r.fine = (scale_out[!shown] & KH_FINE) != 0;
    r.crisp = (scale_out[!shown] & KH_CRISP) != 0;
    r.count = k;
    r.polygons = (kh_u32)list;
    r.order = (kh_u32)order;
    r.color = (kh_u32)color_out[!shown];
    r.alpha = (kh_u32)alpha_out[!shown];
    return &r;
}

static void draw_list(Polygon *list, int count, int store, kh_u32 number)
{
    drawing = 1;
    loads_drawn = kh_vram_texture_loads();
    kh_raster(frame_of(list, count, store, number, drawn_param));
    __asm__ volatile("" ::: "memory");
    shown = !shown;
    drawing = 0;
}

/* The same, for the next picture: the graphics chip begins it. If the game
   changes a texture meanwhile, it is drawn anew. */
static void draw_ahead(Polygon *list, int count, int store, kh_u32 number, kh_u32 param)
{
    drawing = 1;
    if (kh_raster_ahead(0))
        kh_raster_ahead(frame_of(list, count, store, number, param));
    drawing = 0;
}

/* --- Between two frames ---------------------------------------------------- */

/* The game makes 30 frames a second and the display shows 60: the moment
   halfway between two frames is made of the shapes of both. A model sends the
   same vertices in the same order each time, only its matrix changes: that is
   how a shape is found again, a run of them at a time; of several copies of a
   model, the nearest. When the camera turns fast, a block is soon nearer to
   where its neighbour was than to its own place: so both frames are compared
   as the new one's camera sees them. What is found nowhere is taken for
   something that has not moved, but for the camera. When most is not found, it
   is another view: no moment between. */
static int between_count;
static kh_u32 smooth_pairs, smooth_shapes, smooth_cuts, smooth_jumps, smooth_made;

static float away(const Shape *a, const Shape *b)
{
    float x = 0, y = 0, w = 0, size = 0;
    for (int i = 0; i < a->count; i++) {
        x += b->v[i].x - a->v[i].x;
        y += b->v[i].y - a->v[i].y;
        w += b->v[i].w - a->v[i].w;
        size += (a->v[i].w > 0 ? a->v[i].w : -a->v[i].w) + (b->v[i].w > 0 ? b->v[i].w : -b->v[i].w);
    }
    return ((x < 0 ? -x : x) + (y < 0 ? -y : y) + (w < 0 ? -w : w)) * 2 / (size + 0.001f);
}

static int seen(const Shape *p)
{
    int out[6] = {0};
    for (int i = 0; i < p->count; i++) {
        const Vertex *v = &p->v[i];
        out[0] += v->x > v->w * SIDEWAYS, out[1] += v->x < -v->w * SIDEWAYS, out[2] += v->y > v->w;
        out[3] += v->y < -v->w, out[4] += v->z > v->w, out[5] += v->z < -v->w;
    }
    for (int k = 0; k < 6; k++)
        if (out[k] == p->count)
            return 0;
    return 1;
}

/* The shapes of a frame by their key: places + 1. */
typedef struct {
    kh_u16 heads[4096], nexts[MAX_SHAPES];
} Index;

static void make_index(Index *x, const Shape *list, int count)
{
    kh_memset(x->heads, 0, sizeof x->heads);
    for (int i = count - 1; i >= 0; i--) {
        kh_u16 *h = &x->heads[(list[i].key ^ list[i].key >> 12) & 4095];
        x->nexts[i] = *h;
        *h = (kh_u16)(i + 1);
    }
}

/* How far a shape has gone, seen by one camera: across, up and away. */
static void way(const Shape *p, const Shape *q, float out[3])
{
    out[0] = out[1] = out[2] = 0;
    for (int k = 0; k < p->count; k++) {
        out[0] += (q->v[k].x - p->v[k].x) / (float)p->count;
        out[1] += (q->v[k].y - p->v[k].y) / (float)p->count;
        out[2] += (q->v[k].w - p->v[k].w) / (float)p->count;
    }
}

static float length_of(const float v[3])
{
    return (v[0] < 0 ? -v[0] : v[0]) + (v[1] < 0 ? -v[1] : v[1]) + (v[2] < 0 ? -v[2] : v[2]);
}

/* Whether a shape is too far from another to be the same a moment later. Where
   there are several copies, by nearly a block, as blocks are all alike (1.5
   from one to the next); Sora, who is alone, may fall or be thrown faster.
   What is not paired does well enough without. */
static int too_far(const Index *in_a, const Shape *a, int i, const Index *in_b, const Shape *b, int j)
{
    const Shape *p = &a[i], *q = &b[j];
    float gone[3];
    way(p, q, gone);
    float far = length_of(gone);
    if (far <= 1.2f || far > 4)
        return far > 4;
    int copies = 0;
    for (int k = in_a->heads[(p->key ^ p->key >> 12) & 4095]; k; k = in_a->nexts[k - 1])
        copies += a[k - 1].key == p->key;
    for (int k = in_b->heads[(q->key ^ q->key >> 12) & 4095]; k; k = in_b->nexts[k - 1])
        copies += b[k - 1].key == q->key;
    return copies > 2;
}

/* Halfway of someone who turns on their heels, each point would be in the
   middle: flat as a sheet. The shapes that move one after the other are taken
   together, as a body is; when halfway they would be much smaller than before
   and after, they keep the new form and go only half of the common way. */
static kh_u8 whirls[MAX_SHAPES]; /* of the new frame: 1 the shape goes the way below */
static float whirl_way[MAX_SHAPES][3];

static int one_matter(const Shape *p, const Shape *q)
{
    return p->texparam == q->texparam && p->palbase == q->palbase && p->attr == q->attr && p->flat == q->flat;
}

/* Whether a shape moves, if only around its own middle. */
static int moves(const Shape *p, const Shape *q)
{
    float dx = q->v[0].x - p->v[0].x, dw = q->v[0].w - p->v[0].w;
    return away(p, q) > 0.0005f || dx * dx + dw * dw >= 1e-4f;
}

static void find_whirls(const Shape *a, const Shape *b, int bn, const kh_u16 *pair)
{
    int done = 0; /* up to where the shapes are in a body or in none */
    kh_memset(whirls, 0, sizeof whirls);
    for (int from = 0; from < bn;) {
        float gone[3] = {0, 0, 0}, sides = 0, middle = 0;
        int to = from, count = 0;
        if (b[from].flat || !pair[from] || !moves(&a[pair[from] - 1], &b[from])) {
            from++;
            continue;
        }
        /* With all that is of the same matter beside it, as a shadow is, even
           what was not found again. */
        while (from > done && one_matter(&b[from - 1], &b[from]))
            to = --from;
        for (; to < bn && !b[to].flat; to++) {
            const Shape *p = pair[to] ? &a[pair[to] - 1] : 0, *q = &b[to];
            if ((!p || !moves(p, q)) && to > from && !one_matter(&b[to - 1], q))
                break;
            if (!p)
                continue;
            float one[3];
            way(p, q, one);
            for (int k = 0; k < 3; k++)
                gone[k] += one[k];
            count++;
            for (int i = 0; i < q->count; i++) {
                int n = (i + 1) % q->count;
                float before[3] = {p->v[n].x - p->v[i].x, p->v[n].y - p->v[i].y, p->v[n].w - p->v[i].w};
                float after[3] = {q->v[n].x - q->v[i].x, q->v[n].y - q->v[i].y, q->v[n].w - q->v[i].w};
                float half[3] = {(before[0] + after[0]) / 2, (before[1] + after[1]) / 2, (before[2] + after[2]) / 2};
                sides += (length_of(before) + length_of(after)) / 2;
                middle += length_of(half);
            }
        }
        if (count && middle < sides * 0.85f)
            for (int j = from; j < to; j++) {
                whirls[j] = 1;
                for (int k = 0; k < 3; k++)
                    whirl_way[j][k] = gone[k] / (float)count;
            }
        from = done = to > from ? to : from + 1;
    }
}

/* A ring of copies that turns, as the blocks the first boss spins around him,
   where each goes further than to its neighbour's place: only their order says
   which is which. It is sure when there are as many as before and they go to
   all sides: a row of which one end is hidden and the other appears goes one
   way. Pairs these. */
static void find_rings(const Index *in_a, const Shape *a, const Index *in_b, const Shape *b, int bn, kh_u16 *pair, kh_u8 *used)
{
    static kh_u16 from[256], to[256];
    for (int j = 0; j < bn; j++) {
        int n = 0, m = 0, first = 1;
        kh_u32 key = b[j].key, slot = (key ^ key >> 12) & 4095;
        if (b[j].flat)
            continue;
        for (int k = in_b->heads[slot]; k && first; k = in_b->nexts[k - 1])
            if (b[k - 1].key == key) {
                first = n || k - 1 == j; /* once for each kind */
                if (n < 256)
                    to[n] = (kh_u16)(k - 1);
                n++;
            }
        if (!first || n < 4 || n > 256)
            continue;
        for (int k = in_a->heads[slot]; k; k = in_a->nexts[k - 1])
            if (a[k - 1].key == key) {
                if (m < 256)
                    from[m] = (kh_u16)(k - 1);
                m++;
            }
        if (m != n)
            continue;
        float all[3] = {0, 0, 0}, sum = 0, most = 0;
        for (int i = 0; i < n; i++) {
            float one[3];
            way(&a[from[i]], &b[to[i]], one);
            for (int k = 0; k < 3; k++)
                all[k] += one[k];
            float far = length_of(one);
            sum += far;
            most = far > most ? far : most;
        }
        if (most <= 1.2f || most > 4 || length_of(all) > sum * 0.3f)
            continue;
        for (int i = 0; i < n; i++) {
            pair[to[i]] = (kh_u16)(from[i] + 1);
            used[from[i]] = 1;
        }
    }
}

/* The nearest of the free shapes with this one's key, -1 if none is near. */
static int nearest(const Index *x, const Shape *list, const kh_u8 *used, const Shape *to, float *distance)
{
    int found = -1;
    *distance = 0.7f;
    for (int k = x->heads[(to->key ^ to->key >> 12) & 4095]; k; k = x->nexts[k - 1])
        if (list[k - 1].key == to->key && !used[k - 1]) {
            float d = away(&list[k - 1], to);
            if (d < *distance)
                *distance = d, found = k - 1;
        }
    return found;
}

/* A square root by Newton's steps: there is no mathematics library everywhere. */
static float root(float v)
{
    if (!(v > 0))
        return 0;
    float r = v > 1 ? v : 1;
    for (int i = 0; i < 64; i++) {
        float next = (r + v / r) / 2;
        if (!(next < r))
            break;
        r = next;
    }
    return r;
}

/* What takes a place seen by the first camera to where the second one sees it:
   back to the world, then to the other view. */
static int from_view_to_view(const float *from, const float *to, float out[16])
{
    double m[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            m[i][j] = from[4 * i + j], m[i][4 + j] = i == j;
    for (int c = 0; c < 4; c++) { /* Gauss and Jordan's way to the inverse */
        int best = c;
        for (int i = c + 1; i < 4; i++)
            if (m[i][c] * m[i][c] > m[best][c] * m[best][c])
                best = i;
        if (m[best][c] * m[best][c] < 1e-12)
            return 0;
        for (int j = 0; j < 8; j++) {
            double t = m[c][j];
            m[c][j] = m[best][j];
            m[best][j] = t;
        }
        double d = 1 / m[c][c];
        for (int j = 0; j < 8; j++)
            m[c][j] *= d;
        for (int i = 0; i < 4; i++)
            if (i != c && m[i][c] != 0) {
                double f = m[i][c];
                for (int j = 0; j < 8; j++)
                    m[i][j] -= f * m[c][j];
            }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double v = 0;
            for (int k = 0; k < 4; k++)
                v += m[i][4 + k] * to[4 * k + j];
            out[4 * i + j] = (float)v;
        }
    return 1;
}

/* What takes a place seen by the second camera to where one halfway sees it. It
   has made half of the turn and half of the way: brought back behind Sora, it
   goes around as the game's does. The middle of the two pictures would not do:
   at 50 degrees a frame, that is seen from a tenth further away, through what
   is behind the camera. */
static int to_halfway(int before, int after, float out[16])
{
    static const float one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float way[16], half[16], sum[16], lens[16], rest[16];
    if (!from_view_to_view(store_camera[before], store_camera[after], way))
        return 0;
    /* The turn, as a quaternion: with 1 added to its first number, half of it. */
    float turn = 1 + way[0] + way[5] + way[10];
    if (turn < 0.1f)
        return 0;
    float w = root(turn) / 2;
    float x = (way[6] - way[9]) / (4 * w), y = (way[8] - way[2]) / (4 * w), z = (way[1] - way[4]) / (4 * w);
    w += 1;
    float size = 2 / (w * w + x * x + y * y + z * z);
    kh_memcpy(half, one, sizeof half);
    half[0] = 1 - size * (y * y + z * z), half[1] = size * (x * y + w * z), half[2] = size * (x * z - w * y);
    half[4] = size * (x * y - w * z), half[5] = 1 - size * (x * x + z * z), half[6] = size * (y * z + w * x);
    half[8] = size * (x * z + w * y), half[9] = size * (y * z - w * x), half[10] = 1 - size * (x * x + y * y);
    /* The way that, made twice with this turn between, is the whole. */
    for (int i = 0; i < 16; i++) {
        sum[i] = half[i] + (i % 5 == 0 && i < 15 ? 1 : 0);
        lens[i] = (store_lens[before][i] + store_lens[after][i]) / 2;
    }
    if (!from_view_to_view(sum, one, rest))
        return 0;
    for (int j = 0; j < 3; j++)
        half[12 + j] = way[12] * rest[j] + way[13] * rest[4 + j] + way[14] * rest[8 + j];
    return from_view_to_view(half, lens, rest) && from_view_to_view(store_lens[after], rest, out);
}

/* Whether the camera has jumped rather than moved: it looks elsewhere, by more
   than 60 degrees (35 if it was still: brought back behind Sora it takes three
   frames to turn that fast), or its place is another, by more than five blocks.
   Or it leaps forward: when something comes between it and Sora, the game puts
   it in front of that at once, and halfway it would be inside. To turn around
   Sora takes it back, not forward; a steady run is no leap. */
static int has_jumped(int before, int after, const float onward[16])
{
    const float *a = store_view[before], *b = store_view[after];
    static float last = 1, last_ahead;
    float along = 0, one = 0, two = 0, far = 0;
    int still = last > 0.996f;
    for (int i = 0; i < 3; i++) { /* what is in front is by its last coordinate */
        along += a[4 * i + 3] * b[4 * i + 3];
        one += a[4 * i + 3] * a[4 * i + 3];
        two += b[4 * i + 3] * b[4 * i + 3];
    }
    along /= root(one * two) + 1e-9f;
    for (int i = 0; i < 4; i++)
        if (i != 2) {
            float d = onward[8 + i] * store_eye[before];
            far += d * d;
        }
    far = root(far);
    if (kh_trace("camera"))
        kh_log("[camera] frame %u: cosine %d/1000, moves by %d/1000: %d %d %d\n", kh_frame_count(), (int)(along * 1000), (int)(far * 1000),
               (int)(onward[8] * store_eye[before] * 1000), (int)(onward[9] * store_eye[before] * 1000), (int)(onward[11] * store_eye[before] * 1000));
    float ahead = -onward[11] * store_eye[before], change = ahead - last_ahead;
    int leaps = (ahead > 0.7f && (change > 0.2f || change < -0.2f)) || (ahead < -2 && change < -1);
    last = along;
    last_ahead = ahead;
    return along < (still ? 0.82f : 0.5f) || far > 7.5f || leaps;
}

static void see_from(Vertex *v, int count, const float m[16])
{
    for (; count--; v++) {
        float x = v->x, y = v->y, z = v->z, w = v->w;
        v->x = x * m[0] + y * m[4] + z * m[8] + w * m[12];
        v->y = x * m[1] + y * m[5] + z * m[9] + w * m[13];
        v->z = x * m[2] + y * m[6] + z * m[10] + w * m[14];
        v->w = x * m[3] + y * m[7] + z * m[11] + w * m[15];
    }
}

/*
 * For the game's tests (IsWithinPlaneSet, IsPointInViewBounds and the like).
 * The four planes around the view, by their normals: each is leant out so that
 * the view reaches further. Its part along the camera's line of sight is what
 * says how wide the view is.
 */
const int *kh_view_planes(const int *normals)
{
    extern void MTX_Copy43To33(const kh_s32 *from, kh_s32 *to);
    static int leant[12];
    kh_s32 axes[9]; /* its right, its up, its line of sight */
    if (!normals || (reach(0) == 256 && reach(1) == 256))
        return normals;
    MTX_Copy43To33((const kh_s32 *)NNS_G3dGlb_cameraMtx, axes);
    for (int i = 0; i < 4; i++) {
        const int *n = normals + 3 * i;
        float along[3], v[3], size = 0;
        for (int k = 0; k < 3; k++)
            along[k] = ((float)n[0] * axes[3 * k] + (float)n[1] * axes[3 * k + 1] + (float)n[2] * axes[3 * k + 2]) / 4096;
        int up = along[1] * along[1] > along[0] * along[0];
        float more = along[2] * (reach(up) - 256) / 256;
        for (int k = 0; k < 3; k++) {
            v[k] = n[k] + more * axes[6 + k] / 4096;
            size += v[k] * v[k];
        }
        size = size > 1 ? 4096 / root(size) : 1;
        for (int k = 0; k < 3; k++)
            leant[3 * i + k] = (int)(v[k] * size);
    }
    return leant;
}

/* Half the width of a view from the side, or half its height. */
int kh_view_half(int half, int up)
{
    return (int)((kh_s64)half * reach(up) / 256);
}

/* For many of its blocks the game has a distance from Sora, 10 to 40, beyond
   which it does not draw them: they appear under the player's eyes. The DS had
   to spare its polygons; here they are drawn from up to four times as far, and
   from less far where there are so many that the list could be full. */
static int block_reach = 256; /* in 256ths */

int kh_block_reach(int distance)
{
    return reach(0) == 256 ? distance : (int)((kh_s64)distance * block_reach / 256);
}

static void spare_polygons(int count)
{
    block_reach += count > 1500 ? -64 : count < 1200 ? 8 : 0;
    block_reach = block_reach < 256 ? 256 : block_reach > 1024 ? 1024 : block_reach;
}

static int make_between(int before, int after)
{
    static Index in_a, in_b;
    static kh_u16 pair[MAX_SHAPES]; /* places + 1 */
    static kh_u8 taken[MAX_SHAPES]; /* of the new frame */
    static kh_u8 used[MAX_SHAPES];
    static Shape moved[MAX_SHAPES];
    const Shape *first = shape_store[before], *a = first, *b = shape_store[after]; /* a: the first as the new camera sees it */
    int an = shape_counts[before], bn = shape_counts[after];
    float onward[16], halfway[16];
    int turns = store_viewed[before] && store_viewed[after]
                && from_view_to_view(store_view[before], store_view[after], onward)
                && to_halfway(before, after, halfway);
    if (turns && has_jumped(before, after, onward)) {
        smooth_cuts++, smooth_jumps++;
        return 0;
    }
    if (turns) {
        kh_memcpy(moved, first, (kh_u32)an * sizeof moved[0]);
        for (int i = 0; i < an; i++)
            if (!moved[i].flat)
                see_from(moved[i].v, moved[i].count, onward);
        a = moved;
    }
    kh_memset(used, 0, sizeof used);
    kh_memset(taken, 0, sizeof taken);
    make_index(&in_a, a, an);
    make_index(&in_b, b, bn);
    kh_memset(pair, 0, sizeof pair);
    if (turns)
        find_rings(&in_a, a, &in_b, b, bn, pair, used);
    int last = -1, visible = 0, found = 0;
    for (int j = 0; j < bn; j++) {
        if (pair[j]) {
            taken[j] = 1;
            last = pair[j] - 1;
            visible += seen(&b[j]);
            found += seen(&b[j]);
            continue;
        }
        int i = last + 1, next = last >= 0 && i < an && !used[i] && a[i].key == b[j].key;
        float d = next ? away(&a[i], &b[j]) : 0;
        if (!next || d > 0.004f) {
            /* The one that follows, unless a copy of the model is nearer: the
               one before may have gone. And each the nearest of the other. */
            float best, other;
            int k = nearest(&in_a, a, used, &b[j], &best);
            if (!next || (k >= 0 && k != i && best < d * 0.7f))
                i = k, d = best;
            if (i >= 0 && (k = nearest(&in_b, b, taken, &a[i], &other)) >= 0 && k != j && other < d * 0.7f)
                i = -1;
            if (i >= 0 && turns && !b[j].flat && too_far(&in_a, a, i, &in_b, b, j))
                i = -1;
        }
        taken[j] = 1;
        pair[j] = (kh_u16)(i + 1);
        last = i;
        if (i >= 0)
            used[i] = 1;
        if (seen(&b[j])) {
            visible++;
            found += i >= 0;
        }
    }
    /* Shapes the game computes anew each time (trails, flat pictures that face
       the camera): between two known ones, as many before as after, the first
       is the first. */
    for (int j = 0; j < bn; j++) {
        if (pair[j])
            continue;
        int end = j, from = j ? pair[j - 1] : 0;
        while (end < bn && !pair[end])
            end++;
        int to = end < bn ? pair[end] - 1 : an, free = to - from == end - j;
        for (int k = from; free && k < to; k++)
            free = !used[k] && a[k].count == b[j + k - from].count && !((a[k].texparam ^ b[j + k - from].texparam) & 0x3FF00000)
                   && away(&a[k], &b[j + k - from]) < 0.3f
                   && !(turns && !b[j + k - from].flat && too_far(&in_a, a, k, &in_b, b, j + k - from));
        for (int k = 0; free && k < end - j; k++) {
            pair[j + k] = (kh_u16)(from + k + 1);
            used[from + k] = 1;
            found += seen(&b[j + k]);
        }
        j = end - 1;
    }
    if (turns)
        find_whirls(a, b, bn, pair);
    smooth_shapes += (kh_u32)visible;
    smooth_pairs += (kh_u32)found;
    if (found * 10 < visible * 7) {
        smooth_cuts++;
        if (kh_trace("smooth"))
            kh_log("[smooth] frame %u: a cut, %d of %d shapes found\n", kh_frame_count(), found, visible);
        return 0;
    }
    smooth_made++;
    /* place() fills the frame being built: it is put aside. */
    Polygon *polys_kept = polys;
    int count_kept = poly_count, verts_kept = vert_count;
    kh_u32 attr_kept = poly_attr, param_kept = tex_param, pal_kept = pal_base, swap_kept = swap_param;
    int wide_kept = wide, flat_kept = flat;
    kh_u8 viewport_kept[4];
    kh_memcpy(viewport_kept, viewport, 4);
    polys = between;
    wide = store_wide[after];
    poly_count = vert_count = 0;
    for (int j = 0; j < bn; j++) {
        Vertex v[4];
        kh_memcpy(v, b[j].v, sizeof v);
        poly_attr = b[j].attr;
        int whirl = turns && whirls[j];
        for (int i = 0; whirl && i < b[j].count; i++) {
            v[i].x -= whirl_way[j][0] / 2;
            v[i].y -= whirl_way[j][1] / 2;
            v[i].z -= whirl_way[j][2] / 2;
            v[i].w -= whirl_way[j][2] / 2;
        }
        if (pair[j] && !whirl) {
            const Shape *o = &a[pair[j] - 1];
            int same = !((o->texparam ^ b[j].texparam) & 0x3FFFFFFF);
            for (int i = 0; same && i < b[j].count; i++) { /* a texture that slides, not one that changes */
                float ds = v[i].s - o->v[i].s, dt = v[i].t - o->v[i].t;
                same = ds < 6 && ds > -6 && dt < 6 && dt > -6;
            }
            for (int i = 0; i < b[j].count; i++) {
                const Vertex *u = &o->v[i];
                v[i].x = (v[i].x + u->x) / 2;
                v[i].y = (v[i].y + u->y) / 2;
                v[i].z = (v[i].z + u->z) / 2;
                v[i].w = (v[i].w + u->w) / 2;
                v[i].r = (v[i].r + u->r) / 2;
                v[i].g = (v[i].g + u->g) / 2;
                v[i].b = (v[i].b + u->b) / 2;
                if (same) {
                    v[i].s = (v[i].s + u->s) / 2;
                    v[i].t = (v[i].t + u->t) / 2;
                }
            }
            kh_u32 old = o->attr >> 16 & 31, new = poly_attr >> 16 & 31;
            if (old && new)
                poly_attr = (poly_attr & ~(31u << 16)) | (old + new + 1) / 2 << 16;
        }
        if (turns && !b[j].flat)
            see_from(v, b[j].count, halfway);
        tex_param = b[j].texparam;
        pal_base = b[j].palbase;
        swap_param = b[j].swap;
        flat = b[j].flat;
        kh_memcpy(viewport, b[j].viewport, 4);
        place(v, b[j].count);
    }
    between_count = poly_count;
    polys = polys_kept;
    wide = wide_kept;
    flat = flat_kept;
    poly_count = count_kept, vert_count = verts_kept;
    poly_attr = attr_kept, tex_param = param_kept, pal_base = pal_kept, swap_param = swap_kept;
    kh_memcpy(viewport, viewport_kept, 4);
    return 1;
}

static int halfway, since; /* what is shown is between two frames; refreshes since the game's last one */
static Polygon *early_list; /* next_list, when what goes before it is made already; */
static int early_made;      /* 0: nothing does */

/* The picture between the frame shown and the next one. */
static int make_middle(void)
{
    return smooth && drawn_list && make_between((int)(drawn_list - poly_store[0]) / MAX_POLYS, (int)(next_list - poly_store[0]) / MAX_POLYS);
}

/* The display's VBlank: the frame the game has sent becomes the one to show. The
   graphics chip has until the refresh, 71 lines later, to begin its work. */
void kh_gx_vblank(void)
{
    if (!sent_list)
        return;
    next_count = sent_count;
    next_param = sent_param;
    next_list = sent_list;
    sent_list = 0;
    early_list = 0;
    if (drawing || halfway || !since || !kh_raster_ahead(0))
        return;
    int store = (int)(next_list - poly_store[0]) / MAX_POLYS;
    early_made = make_middle();
    early_list = next_list;
    if (early_made)
        draw_ahead(between, between_count, store, lists + 1, next_param);
    else
        draw_ahead(next_list, next_count, store, lists + 2, next_param);
}

/*
 * At the start of a refresh. The hardware draws the picture anew every time,
 * so a texture or a palette loaded between two of the game's frames shows at
 * once. Here the picture is kept, and drawn again only for a new frame or for
 * such a load. Not while the CPU still holds a bank the picture needs, nor
 * before the game has served the VBlank interrupt, which the host may let it
 * do late: a new frame waits one refresh for these, no more.
 */
void kh_gx_refresh(void)
{
    static int waited;
    int early = 0;
    since++;
    if (drawing || (!next_list && !halfway && (!drawn_count || (loads_drawn == kh_vram_texture_loads() && scale_out[shown] == wanted_scale()))))
        return;
    for (int i = 0; i < 4; i++)
        early |= tex_slot[i] && !kh_vram_slot(0, i);
    for (int i = 0; i < 8; i++)
        early |= pal_slot[i] && !kh_vram_slot(1, i);
    if (next_list)
        early |= (kh_if_pending() & KH_IRQ_VBLANK) != 0;
    if (early && (!next_list || !waited)) {
        waited = next_list != 0;
        return;
    }
    waited = 0;
    moments += next_list || halfway; /* else the same one is drawn again */
    if (next_list) {
        int made = early_list == next_list ? early_made : since > 1 && make_middle();
        early_list = 0;
        since = 0;
        drawn_count = next_count;
        drawn_param = next_param;
        drawn_list = next_list;
        next_list = 0;
        lists += 2;
        halfway = made;
        if (kh_trace("smooth") && smooth && frames_drawn % 60 == 0)
            kh_log("[smooth] frame %u: %u made, %u cuts, %u of %u shapes found\n", kh_frame_count(), smooth_made, smooth_cuts, smooth_pairs, smooth_shapes);
        if (made) {
            int store = (int)(drawn_list - poly_store[0]) / MAX_POLYS;
            draw_list(between, between_count, store, lists - 1);
            draw_ahead(drawn_list, drawn_count, store, lists, drawn_param);
            return;
        }
    }
    halfway = 0;
    draw_list(drawn_list, drawn_count, (int)(drawn_list - poly_store[0]) / MAX_POLYS, lists);
}

/* For the journal: the frame just built. */
static void tell(int count, int vertices)
{
    static Told is;
    const kh_s32 *camera = (const kh_s32 *)NNS_G3dGlb_cameraMtx;
    is.frame = kh_frame_count();
    is.polygons = (kh_u32)count;
    is.vertices = (kh_u32)vertices;
    is.refused = refused;
    is.unseen = unseen;
    is.made = smooth_made;
    is.cuts = smooth_cuts;
    is.jumps = smooth_jumps;
    is.shapes = smooth_shapes;
    is.pairs = smooth_pairs;
    for (int i = 0; i < 3; i++)
        is.sight[i] = camera[i * 3 + 2];
    for (int i = 0; i < 3; i++) {
        kh_s64 along = 0;
        for (int k = 0; k < 3; k++)
            along -= (kh_s64)camera[i * 3 + k] * camera[9 + k];
        is.eye[i] = (int)(along * 1000 / (4096 * 4096));
    }
    kh_trace_place(&is);
    kh_told(&is);
}

static void render(void)
{
    /* Close the frame being built and hand it over. The display runs from the
       platform's timer signal too: a list is complete before it is named, and
       the store built next is none of those the display may still read. */
    int count = poly_count;
    kh_tick(); /* a VBlank that is already past does not take this frame */
    unseen += sent_list != 0;
    tell(count, vert_count);
    spare_polygons(count);
    if (sent_list && kh_trace("gx"))
        kh_log("[gx] frame %u: never shown\n", frames_drawn);
    sent_list = 0;
    __asm__ volatile("" ::: "memory");
    sent_count = count;
    sent_param = swap_param;
    if (kh_trace("gxfx"))
        trace_effects(polys, count);
    __asm__ volatile("" ::: "memory");
    sent_list = polys;
    Polygon *next = next_list; /* before drawn_list, which it may become */
    __asm__ volatile("" ::: "memory");
    Polygon *drawn = drawn_list;
    frames_drawn++;
    if (kh_trace("gx")) {
        kh_log("[gx] frame %u: %d polygons, %d vertices; commands", frames_drawn, count, vert_count);
        for (int c = 0; c < 256; c++)
            if (cmd_counts[c])
                kh_log(" %02x:%u", c, cmd_counts[c]);
        kh_log("\n");
    }
    kh_memset(cmd_counts, 0, sizeof cmd_counts);
    Polygon *used = polys;
    int b = 0;
    while (poly_store[b] == used || poly_store[b] == next || poly_store[b] == drawn)
        b++;
    polys = poly_store[b];
    poly_count = 0;
    vert_count = 0;
    shape_counts[b] = 0;
    smooth = (wanted_scale() & KH_SMOOTH) != 0;
    store_scenic[b] = 0;
    store_viewed[b] = 0;
    wide = store_wide[b] = (wanted_scale() & KH_WIDE) != 0;
}

void kh_gx_init(void)
{
    identity(&proj);
    identity(&pos);
    identity(&vec);
    identity(&tex);
    polys = poly_store[0];
}
