/*
 * The chip's program (raster_shader.h) in Direct3D's language: what it reads,
 * and its three entries. A string for whoever includes this; Vulkan's is made of
 * the same one (tools/shader_spirv.py).
 */
    "cbuffer Set : register(b0) { uint4 in_set[12]; };\n"
    "StructuredBuffer<uint4> in_heads : register(t0);\n"
    "StructuredBuffer<float4> in_points : register(t1);\n"
    "StructuredBuffer<uint> in_tiles : register(t2), in_texels : register(t3),\n"
    "    in_cuts : register(t4), in_memory : register(t5);\n"
    "RWStructuredBuffer<uint> out_made : register(u0);\n"
    "#define PARAM(i) in_set[(uint)(i) >> 2][(uint)(i) & 3u]\n"
    "#define HEAD(i) in_heads[i]\n#define POINT(i) in_points[i]\n#define TILE(i) in_tiles[i]\n"
    "#define TEXEL(i) in_texels[i]\n#define CUT(i) in_cuts[i]\n#define VRAM(i) in_memory[i]\n"
    "#define AS_FLOAT(u) asfloat(u)\n#define LOOP [loop]\n"
#include "raster_shader.h"
    "\n[numthreads(8, 8, 1)] void draw(uint3 at : SV_DispatchThreadID)\n"
    "{ if (at.x < PARAM(0) && at.y < PARAM(1)) out_made[at.y * PARAM(0) + at.x] = draw_at((int)at.x, (int)at.y); }\n"
    "[numthreads(8, 8, 1)] void make(uint3 at : SV_DispatchThreadID)\n"
    "{ out_made[PARAM(12) + at.y * PARAM(15) + at.x] = texel_of(PARAM(13), PARAM(14), (int)at.x, (int)at.y); }\n"
    "[numthreads(8, 8, 1)] void cut(uint3 at : SV_DispatchThreadID)\n"
    "{ out_made[PARAM(12) + at.y * PARAM(15) + at.x] = cuts_of(PARAM(13), (int)PARAM(12), (int)at.x, (int)at.y); }\n"
