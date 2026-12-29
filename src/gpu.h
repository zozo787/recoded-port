/* A 3D frame given to the graphics chip (raster_gpu.h), and what gives it: the
   system's own way, Metal on a Mac and Direct3D 11 on Windows, or Vulkan. */
#ifndef KH_GPU_H
#define KH_GPU_H

#define GPU_MEMORY (0x80000 + 0x20000) /* the console's textures, then its palettes */
#define GPU_TEXELS (3u << 20)
#define GPU_PARAMS 48
/* The most there is of each list, in numbers of 32 bits. */
#define GPU_HEADS (2048 * 12)
#define GPU_POINTS (2048 * 10 * 12)
#define GPU_TILES (1 << 18)
#define GPU_TEXTURES 1024 /* to make for one frame */

typedef struct {
    unsigned at, param, palbase, width, height;
} GpuTexture;

typedef struct {
    unsigned params[GPU_PARAMS];
    const unsigned *heads, *points, *tiles;
    unsigned head_count, point_count, tile_count; /* numbers of 32 bits */
    const unsigned char *memory;                  /* when there are textures to make */
    const GpuTexture *textures;
    int texture_count, width, height;
} GpuFrame;

typedef struct {
    const char *name;
    /* 1 when there is a chip that can; what says which one, or why not. */
    int (*open)(char *what, unsigned size);
    /* Begins a frame, which is the chip's until `end`: its pixels, colour and
       opacity << 24, until the next one. 0 if the chip has failed: it is not
       asked again. */
    int (*begin)(const GpuFrame *frame);
    const unsigned *(*end)(void);
    double (*took)(void); /* the seconds the chip worked on the last one, 0 when it does not say; may be 0 */
} GpuEngine;
extern const GpuEngine gpu_system; /* mac/gpu_metal.c, windows/gpu_direct3d.c */
extern const GpuEngine gpu_vulkan; /* gpu_vulkan.c */

#endif
