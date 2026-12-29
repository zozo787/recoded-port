/*
 * The 3D drawn by the graphics chip (../gpu.h), with Metal's compute programs,
 * which every Mac with macOS 11 has. Plain C, as main_macos.c: Metal is opened
 * when it is needed and called through the Objective-C runtime.
 */
#include "../gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <dlfcn.h>

typedef void *id;
#if defined(__aarch64__)
typedef _Bool Bool;
#else
typedef signed char Bool;
#endif
typedef struct {
    unsigned long width, height, depth;
} Size;

#define KH_SHADER(...) #__VA_ARGS__
static const char program[] =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "#define PARAM(i) in_set[i]\n#define HEAD(i) in_heads[i]\n#define POINT(i) in_points[i]\n#define TILE(i) in_tiles[i]\n"
    "#define TEXEL(i) in_texels[i]\n#define CUT(i) in_cuts[i]\n#define VRAM(i) in_memory[i]\n"
    "#define AS_FLOAT(u) as_type<float>(u)\n#define LOOP\n"
    "struct Renderer {\n" /* its functions then see the lists */
    "constant uint *in_set;\n"
    "device const uint4 *in_heads; device const float4 *in_points;\n"
    "device const uint *in_tiles, *in_texels, *in_cuts, *in_memory;\n"
#include "../raster_shader.h"
    "\n};\n"
    "#define GIVEN constant uint *in_set [[buffer(0)]], device const uint4 *heads [[buffer(1)]], device const float4 *points [[buffer(2)]],"
    " device const uint *tiles [[buffer(3)]], device const uint *texels [[buffer(4)]], device const uint *cuts [[buffer(5)]],"
    " device const uint *memory [[buffer(6)]], device uint *made [[buffer(7)]], uint2 at [[thread_position_in_grid]]\n"
    "#define RENDERER Renderer r; r.in_set = in_set; r.in_heads = heads; r.in_points = points; r.in_tiles = tiles; r.in_texels = texels;"
    " r.in_cuts = cuts; r.in_memory = memory;\n"
    "kernel void draw(GIVEN) { RENDERER if (at.x < in_set[0] && at.y < in_set[1]) made[at.y * in_set[0] + at.x] = r.draw_at((int)at.x, (int)at.y); }\n"
    "kernel void make(GIVEN) { RENDERER made[in_set[12] + at.y * in_set[15] + at.x] = r.texel_of(in_set[13], in_set[14], (int)at.x, (int)at.y); }\n"
    "kernel void cut(GIVEN) { RENDERER made[in_set[12] + at.y * in_set[15] + at.x] = r.cuts_of(in_set[13], (int)in_set[12], (int)at.x, (int)at.y); }\n";

static void *send;
static id (*get_class)(const char *name);
static id (*selector)(const char *name);
static id (*pool_push)(void);
static void (*pool_pop)(id);
/* As in main_macos.c: each argument has the exact type the method takes. */
#define T(a) __typeof__(a)
#define SEND0(R, o, n) (((R(*)(id, id))send)(o, selector(n)))
#define SEND1(R, o, n, a) (((R(*)(id, id, T(a)))send)(o, selector(n), a))
#define SEND2(R, o, n, a, b) (((R(*)(id, id, T(a), T(b)))send)(o, selector(n), a, b))
#define SEND3(R, o, n, a, b, c) (((R(*)(id, id, T(a), T(b), T(c)))send)(o, selector(n), a, b, c))

static id queue, draw, make, cut;
static id heads, points, tiles, texels, cuts, memory, picture;
#define PIXELS (342 * 4 * 192 * 4)

static id text(const char *s)
{
    return SEND1(id, get_class("NSString"), "stringWithUTF8String:", s);
}

/* What went wrong, in words. */
static void tell(char *what, unsigned size, const char *about, id error)
{
    const char *words = 0;
    if (error)
        words = SEND0(const char *, SEND0(id, error, "localizedDescription"), "UTF8String");
    if (words && getenv("KH_GPU"))
        fprintf(stderr, "%s\n", words);
    snprintf(what, size, "%s: %.150s", about, words ? words : "refused");
}

static id pipeline(id device, id library, const char *name, char *what, unsigned size)
{
    id error = 0, function = SEND1(id, library, "newFunctionWithName:", text(name));
    id made = function ? SEND2(id, device, "newComputePipelineStateWithFunction:error:", function, &error) : 0;
    if (!made)
        tell(what, size, name, error);
    return made;
}

static id list_new(id device, unsigned long count, int kept)
{
    return SEND2(id, device, "newBufferWithLength:options:", count * 4, kept ? 2ul << 4 /* the chip's alone */ : 0ul);
}

static void *inside(id list)
{
    return SEND0(void *, list, "contents");
}

static int open_metal(char *what, unsigned size)
{
    id (*first_device)(void) = dlsym(dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_NOW | RTLD_GLOBAL), "MTLCreateSystemDefaultDevice");
    id device = first_device ? first_device() : 0;
    if (!device) {
        snprintf(what, size, "no chip for Metal");
        return 0;
    }
    id error = 0, options = SEND0(id, SEND0(id, get_class("MTLCompileOptions"), "alloc"), "init");
    SEND1(void, options, "setFastMathEnabled:", (Bool)0); /* the DS's rules are strict about what is in front */
    id library = SEND3(id, device, "newLibraryWithSource:options:error:", text(program), options, &error);
    if (!library) {
        tell(what, size, "the program", error);
        return 0;
    }
    if (!(draw = pipeline(device, library, "draw", what, size)) || !(make = pipeline(device, library, "make", what, size))
        || !(cut = pipeline(device, library, "cut", what, size)))
        return 0;
    queue = SEND0(id, device, "newCommandQueue");
    heads = list_new(device, GPU_HEADS, 0), points = list_new(device, GPU_POINTS, 0), tiles = list_new(device, GPU_TILES, 0);
    memory = list_new(device, GPU_MEMORY / 4, 0), picture = list_new(device, PIXELS, 0);
    texels = list_new(device, GPU_TEXELS, 1), cuts = list_new(device, GPU_TEXELS, 1);
    id name = SEND0(id, device, "name");
    const char *words = name ? SEND0(const char *, name, "UTF8String") : 0;
    snprintf(what, size, "%.100s", words ? words : "the graphics chip");
    if (queue && heads && points && tiles && memory && picture && texels && cuts)
        return 1;
    snprintf(what, size, "no room for the graphics chip's lists");
    return 0;
}

static int open_runtime(void)
{
    void *objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_NOW | RTLD_GLOBAL);
    dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_NOW | RTLD_GLOBAL);
    send = dlsym(objc, "objc_msgSend");
    get_class = dlsym(objc, "objc_getClass");
    selector = dlsym(objc, "sel_registerName");
    pool_push = dlsym(objc, "objc_autoreleasePoolPush");
    pool_pop = dlsym(objc, "objc_autoreleasePoolPop");
    return send && get_class && selector && pool_push && pool_pop;
}

static int metal_open(char *what, unsigned size)
{
    if (!open_runtime()) {
        snprintf(what, size, "no Objective-C");
        return 0;
    }
    id pool = pool_push();
    int ready = open_metal(what, size);
    pool_pop(pool);
    return ready;
}

/* Runs a program over so many pixels. Each one begins when what the one before
   writes is there. */
static void run(id encoder, id with, id to, const unsigned *params, int width, int height)
{
    id lists[] = {heads, points, tiles, texels, cuts, memory, to};
    SEND1(void, encoder, "setComputePipelineState:", with);
    SEND3(void, encoder, "setBytes:length:atIndex:", params, GPU_PARAMS * 4ul, 0ul);
    for (unsigned long i = 0; i < 7; i++)
        SEND3(void, encoder, "setBuffer:offset:atIndex:", lists[i], 0ul, i + 1);
    Size groups = {(unsigned long)(width + 7) / 8, (unsigned long)(height + 7) / 8, 1}, group = {8, 8, 1};
    SEND2(void, encoder, "dispatchThreadgroups:threadsPerThreadgroup:", groups, group);
}

static id at_work; /* the commands of the frame begun */
static double worked; /* seconds, the last one */

static int metal_begin(const GpuFrame *g)
{
    unsigned params[GPU_PARAMS];
    memcpy(params, g->params, sizeof params);
    memcpy(inside(heads), g->heads, g->head_count * 4ul);
    memcpy(inside(points), g->points, g->point_count * 4ul);
    memcpy(inside(tiles), g->tiles, g->tile_count * 4ul);
    if (g->memory)
        memcpy(inside(memory), g->memory, GPU_MEMORY);
    id pool = pool_push();
    id commands = SEND0(id, queue, "commandBuffer"), encoder = SEND0(id, commands, "computeCommandEncoder");
    for (int step = 0; step < 1 + (g->params[3] != 0); step++)
        for (int i = 0; i < g->texture_count; i++) {
            const GpuTexture *t = &g->textures[i];
            params[12] = t->at, params[13] = t->param, params[14] = t->palbase, params[15] = t->width;
            run(encoder, step ? cut : make, step ? cuts : texels, params, (int)t->width, (int)t->height);
        }
    run(encoder, draw, picture, params, g->width, g->height);
    SEND0(void, encoder, "endEncoding");
    SEND0(void, commands, "commit");
    at_work = SEND0(id, commands, "retain");
    pool_pop(pool);
    return at_work != 0;
}

static const unsigned *metal_end(void)
{
    SEND0(void, at_work, "waitUntilCompleted");
    unsigned long state = SEND0(unsigned long, at_work, "status");
    worked = SEND1(Bool, at_work, "respondsToSelector:", selector("GPUEndTime")) /* macOS 10.15 */
                 ? SEND0(double, at_work, "GPUEndTime") - SEND0(double, at_work, "GPUStartTime") : 0;
    SEND0(void, at_work, "release");
    at_work = 0;
    return state == 4 /* completed */ ? inside(picture) : 0;
}

static double metal_took(void)
{
    return worked;
}

#else /* Linux, where the Mac's program is tried under GNUstep */

static int metal_open(char *what, unsigned size)
{
    snprintf(what, size, "no Metal here");
    return 0;
}

static int metal_begin(const GpuFrame *g)
{
    return 0;
}

static const unsigned *metal_end(void)
{
    return 0;
}

static double metal_took(void)
{
    return 0;
}

#endif

const GpuEngine gpu_system = {"Metal", metal_open, metal_begin, metal_end, metal_took};
