/* The graphics chip's program (../src/raster_shader.h) as C, for tests. */
#include <stdbool.h>

typedef unsigned uint;
typedef struct { unsigned x, y, z, w; } uint4;
typedef struct { float x, y, z, w; } float4;
typedef struct Layered Layered;
typedef struct Pair Pair;
typedef struct Shade Shade;
typedef struct Rule Rule;

static const GpuFrame *given;
static const unsigned *in_memory;
static unsigned chip_params[GPU_PARAMS], all_texels[2][GPU_TEXELS], all_cuts[2][GPU_TEXELS];
static unsigned *chip_texels, *chip_cuts; /* of the way that draws: neither has the other one's */

/* What is asked for beyond the end of a list would be a fault. */
static uint within_list(const unsigned *list, uint i, uint count)
{
    if (i >= count) {
        printf("FAILED: number %u of a list of %u\n", i, count);
        exit(1);
    }
    return list[i];
}

static float as_float(uint u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static uint4 four_of(const unsigned *list, uint i, uint count)
{
    within_list(list, i * 4 + 3, count);
    return ((const uint4 *)list)[i];
}

static float4 float_of(uint4 u)
{
    float4 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

#define PARAM(i) within_list(chip_params, i, GPU_PARAMS)
#define HEAD(i) four_of(given->heads, i, given->head_count)
#define POINT(i) float_of(four_of(given->points, i, given->point_count))
#define TILE(i) within_list(given->tiles, i, given->tile_count)
#define TEXEL(i) within_list(chip_texels, i, GPU_TEXELS)
#define CUT(i) within_list(chip_cuts, i, GPU_TEXELS)
#define VRAM(i) within_list(in_memory, i, GPU_MEMORY / 4)
#define AS_FLOAT(u) as_float(u)
#define LOOP
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define clamp(v, a, b) min(max(v, a), b)
#define abs(v) ((v) < 0 ? -(v) : (v))
#define KH_SHADER(...) __VA_ARGS__
#include "../src/raster_shader.h"
#undef abs
#undef min
#undef max
#undef clamp

static int c_open(char *what, unsigned size)
{
    snprintf(what, size, "C");
    return 1;
}

/* It draws at once; what it has drawn is asked for once. */
static unsigned picture[192 * KH_MAX_SCALE * KH_WIDTH * KH_MAX_SCALE];
static int busy;

static int c_begin(const GpuFrame *g)
{
    T(!busy);
    busy = 1;
    given = g;
    in_memory = (const unsigned *)g->memory;
    memcpy(chip_params, g->params, sizeof chip_params);
    for (int cuts = 0; cuts < 1 + (int)g->params[3]; cuts++)
        for (int i = 0; i < g->texture_count; i++) {
            const GpuTexture *t = &g->textures[i];
            for (unsigned y = 0; y < t->height; y++)
                for (unsigned x = 0; x < t->width; x++)
                    if (cuts)
                        chip_cuts[t->at + y * t->width + x] = cuts_of(t->param, (int)t->at, (int)x, (int)y);
                    else
                        chip_texels[t->at + y * t->width + x] = texel_of(t->param, t->palbase, (int)x, (int)y);
        }
    for (int y = 0; y < g->height; y++)
        for (int x = 0; x < g->width; x++)
            picture[y * g->width + x] = draw_at(x, y);
    return 1;
}

static const unsigned *c_end(void)
{
    T(busy);
    busy = 0;
    return picture;
}

static int first_begin(const GpuFrame *g)
{
    chip_texels = all_texels[0], chip_cuts = all_cuts[0];
    return c_begin(g);
}

static int second_begin(const GpuFrame *g)
{
    chip_texels = all_texels[1], chip_cuts = all_cuts[1];
    return c_begin(g);
}

const GpuEngine gpu_system = {"C", c_open, first_begin, c_end}, gpu_vulkan = {"C again", c_open, second_begin, c_end};
