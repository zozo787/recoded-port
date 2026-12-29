/*
 * Between the geometry engine (gx3d.c) and the renderer (raster.c): one frame
 * to draw. The native 64-bit program compiles the renderer outside the
 * converted game (raster_native.c), so what the two share holds
 * the game's memory as 32-bit addresses.
 */
#ifndef KH_HOST_RASTER_H
#define KH_HOST_RASTER_H

#define MAX_POLY_VERTS 10
#define MAX_POLYS 2048
#define KH_MAX_SCALE 4 /* a DS pixel is drawn as up to 4 x 4 */
/* Added to a scale above 1: colours of 8 bits a channel (0x00BBGGRR) instead
   of 5 (BGR555), so that light and shade make no steps. */
#define KH_FINE 16
/* Added too: the slanted lines of the textures and of the 2D layers over the 3D
   are drawn without the steps of their pixels (crisp.h). */
#define KH_CRISP 32
/* Added too, for gx3d.c alone: 60 pictures a second, one halfway between two of
   the game's frames. */
#define KH_SMOOTH 64
/* Added too: a picture of 16:9, for which the view goes on KH_SIDE pixels of the
   DS beyond the left and the right of its screen. */
#define KH_WIDE 128
#define KH_SIDE 43
#define KH_WIDTH (256 + 2 * KH_SIDE)
/* Added to a picture for the window, to count them: the 3D is seen in it; it is
   another moment of the 3D than the picture before. */
#define KH_SEEN 256
#define KH_MOVED 512
#define KH_SCALE 15 /* the scale alone */

typedef struct {
    float x, y;             /* screen */
    float depth;            /* 24-bit units */
    float iw;               /* 1 / w */
    float r, g, b, s, t;    /* divided by w */
} ScreenVertex;

typedef struct {
    int count;
    ScreenVertex v[MAX_POLY_VERTS];
    kh_u32 attr, texparam, palbase;
    int translucent;
    float ymin, ymax;
    int wbuffer;
    float moved; /* by kh_spread */
} Polygon;

typedef struct {
    int scale;                      /* 1, 2 or 4 */
    int width;                      /* in pixels of the DS: 256, or KH_WIDTH */
    int fine;                       /* colours of 8 bits a channel */
    int crisp;                      /* the textures' slanted lines without steps */
    int count;
    kh_u32 polygons;                /* the list */
    kh_u32 order;                   /* 16-bit indices in it, in the order to draw */
    kh_u32 textures[4], palettes[8]; /* the slots' banks, 0 none */
    kh_u32 color, alpha;            /* where the picture goes: 16 bits a pixel (32 if fine) and 8, width * scale a line */
    kh_u32 clear;                   /* CLEAR_COLOR */
    kh_u16 clear_depth, control;    /* CLEAR_DEPTH, DISP3DCNT */
    kh_u16 alpha_ref;
    kh_u16 toon[32];
    kh_u32 number, loads;           /* which list of the game it is, and which textures: to know a frame again */
} Raster;

/* 0x00BBGGRR of BGR555. */
static inline kh_u32 fine_color(kh_u32 c)
{
    kh_u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16;
}

/* In a wide picture, how far to move what the game placed on the DS's screen
   from one pixel to another: to the left if it stood near the left border (the
   commands), to the right if near the right one (Sora's face), not at all in
   the middle. Little by little, so that what slides in does not jump. */
static inline int kh_spread(int from, int to)
{
    int left = from, right = 255 - to, least = left < right ? left : right;
    int pull = (left - right) * KH_SIDE / 48, hold = least > 112 ? 0 : least < 92 ? 20 : 112 - least;
    pull = pull > KH_SIDE ? KH_SIDE : pull < -KH_SIDE ? -KH_SIDE : pull;
    return pull * hold / 20;
}

void kh_raster(const Raster *frame);
/* Begins a frame that kh_raster is to be asked for next, if the graphics chip
   draws: it works while the game does. Without one, says whether that is of use. */
int kh_raster_ahead(const Raster *frame);

#endif
