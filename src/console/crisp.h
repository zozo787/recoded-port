/*
 * Pixel pictures drawn larger without steps along their slanted lines.
 *
 * Nothing is blurred and no colour is made: where a slanted line passes by a
 * pixel, the pixel's corner beyond the line takes the colour of the neighbour
 * there. What runs straight, as the strokes of letters and their right angles,
 * stays as it is.
 *
 * Which corners, by the weights of the two diagonals around each: the idea of
 * the pixel art filters of the xBR family, written anew, with stricter rules
 * for right angles. Shared by the textures (raster.c), the 2D layers over the
 * 3D (video.c) and the window (../common/picture.c).
 */
#ifndef KH_HOST_CRISP_H
#define KH_HOST_CRISP_H

/* How a corner is cut: 0 not; else along a slope of 1, and further where the
   line is nearer to flat or to steep. */
enum { KH_CUT = 1, KH_CUT_FLAT = 2, KH_CUT_STEEP = 4, KH_CUT_BELOW = 8 /* takes the colour of the neighbour below or above, not beside */ };

/* How far apart two colours are, 0x??BBGGRR, seen by an eye; pictures whose
   high bytes differ (another opacity) always are. */
static inline int kh_apart(unsigned a, unsigned b)
{
    if (a == b)
        return 0;
    if ((a ^ b) >> 24)
        return 4000 * 2560;
    int r = (int)(a & 255) - (int)(b & 255), g = (int)(a >> 8 & 255) - (int)(b >> 8 & 255),
        l = (int)(a >> 16 & 255) - (int)(b >> 16 & 255);
    int y = 77 * r + 150 * g + 29 * l, u = -43 * r - 85 * g + 128 * l, v = 128 * r - 107 * g - 21 * l;
    return 40 * (y < 0 ? -y : y) + 7 * (u < 0 ? -u : u) + 6 * (v < 0 ? -v : v);
}

static inline int kh_like(unsigned a, unsigned b)
{
    return kh_apart(a, b) < 60 * 2560;
}

/* The corner of pixel (x, y) towards (u, v), each 1 or -1. at(ctx, x, y) gives
   the picture's colours, two pixels around too. */
static inline int kh_cut(unsigned (*at)(const void *ctx, int x, int y), const void *ctx, int x, int y, int u, int v)
{
#define AT(i, j) at(ctx, x + (i) * u, y + (j) * v)
    unsigned here = AT(0, 0), beside = AT(1, 0), below = AT(0, 1);
    if (kh_like(here, beside) || kh_like(here, below))
        return 0;
    unsigned up = AT(1, -1), down = AT(-1, 1); /* where a slanted line of this pixel's colour goes on */
    int goes_up = kh_like(here, up), goes_down = kh_like(here, down);
    if (!goes_up && !goes_down)
        return 0;
    unsigned above = AT(0, -1), behind = AT(-1, 0);
    if (kh_like(beside, above) || kh_like(below, behind))
        return 0;
    unsigned across = AT(1, 1);
    /* An inner angle, as where the bar of a t meets its stroke: only if the
       stair goes on beyond it. */
    if (kh_like(across, beside) && kh_like(across, below) && !(goes_up && kh_like(beside, AT(2, -1)))
        && !(goes_down && kh_like(below, AT(-1, 2))))
        return 0;
    if (goes_up != goes_down && kh_like(here, above) && kh_like(here, behind) && !kh_like(here, AT(-1, -1)))
        return 0;
    int along = kh_apart(here, up) + kh_apart(here, down) + kh_apart(across, AT(0, 2)) + kh_apart(across, AT(2, 0))
                + 4 * kh_apart(below, beside);
    int athwart = kh_apart(below, behind) + kh_apart(below, AT(1, 2)) + kh_apart(beside, AT(2, 1)) + kh_apart(beside, above)
                  + 4 * kh_apart(here, across);
#undef AT
    if (along >= athwart)
        return 0;
    int flat = kh_apart(beside, down), steep = kh_apart(below, up);
    return KH_CUT | (2 * flat <= steep && !goes_down && !kh_like(behind, down) ? KH_CUT_FLAT : 0)
           | (flat >= 2 * steep && !goes_up && !kh_like(above, up) ? KH_CUT_STEEP : 0)
           | (kh_apart(here, beside) <= kh_apart(here, below) ? 0 : KH_CUT_BELOW);
}

/* Whether a point of the pixel is beyond the line: p and q from 0 to 1, towards
   the corner. */
static inline int kh_beyond(int cut, float p, float q)
{
    return cut && (p + q > 1.5f || ((cut & KH_CUT_FLAT) && q + p / 2 > 1) || ((cut & KH_CUT_STEEP) && q / 2 + p > 1));
}

#endif
