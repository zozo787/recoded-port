/*
 * Draws the 3D frames KH_GX_DUMP=1 saved, outside the game, with the shell's
 * own renderer (../src/raster.c). Built and run by gx_replay.py.
 *
 * gx_replay [-a] [-s] [-x scale] [-f] [-c] [-r times] dump.bin out.ppm: -a without
 * anti-aliasing, -s without shadow polygons, -x 2 or 4 times as large, -f with
 * finer colours, -c with slanted lines without steps, -r to time the drawing.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gx_alone.h"

int main(int argc, char **argv)
{
    int flat = 0, bare = 0, times = 1, i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        flat |= argv[i][1] == 'a';
        bare |= argv[i][1] == 's';
        if (argv[i][1] == 'r')
            times = atoi(argv[++i]);
        else if (argv[i][1] == 'x')
            asked_scale = (asked_scale & ~KH_SCALE) + atoi(argv[++i]);
        else if (argv[i][1] == 'f')
            asked_scale |= KH_FINE;
        else if (argv[i][1] == 'c')
            asked_scale |= KH_CRISP;
    }
    FILE *f = i + 1 < argc ? fopen(argv[i], "rb") : 0;
    kh_u32 head[4];
    kh_u8 *io = (kh_u8 *)KH_HW(KH_IO_ALIAS);
    if (!f || fread(head, 4, 4, f) != 4 || head[0] != 0x31584750 || head[2] != sizeof(Polygon)
        || fread(io, 1, 0x1000, f) != 0x1000 || fread(images, 1, sizeof images, f) != sizeof images
        || fread(palettes, 1, sizeof palettes, f) != sizeof palettes) {
        fprintf(stderr, "not a dump of this build\n");
        return 1;
    }
    static Polygon saved[MAX_POLYS];
    int n = (int)fread(saved, sizeof(Polygon), head[1], f), kept = 0;
    for (int k = 0; k < n; k++)
        if (!bare || (saved[k].attr >> 4 & 3) != 3)
            saved[kept++] = saved[k];
    if (flat)
        *(kh_u16 *)(io + 0x60) &= (kh_u16)~0x10;
    drawn_param = head[3];
    drawn_list = saved;
    drawn_count = kept;
    clock_t begin = clock();
    for (int k = 0; k < times; k++)
        draw_list(drawn_list, drawn_count, 0);
    if (times > 1)
        printf("%.2f ms per frame\n", 1000.0 * (double)(clock() - begin) / CLOCKS_PER_SEC / times);
    FILE *o = fopen(argv[i + 1], "wb");
    if (!o)
        return 1;
    int scale = kh_gx_scale();
    fprintf(o, "P6 %d %d 255\n", 256 * scale, 192 * scale);
    const kh_u16 *c = kh_gx_color();
    const kh_u32 *finer = kh_gx_color();
    const kh_u8 *a = kh_gx_alpha();
    for (int k = 0; k < 256 * 192 * scale * scale; k++)
        for (int n = 0; n < 3; n++) {
            int v = kh_gx_fine() ? (int)(finer[k] >> n * 8 & 255) : (c[k] >> n * 5 & 31) * 255 / 31;
            fputc((v * a[k] + 96 * (31 - a[k])) / 31, o); /* over grey */
        }
    return fclose(o);
}
