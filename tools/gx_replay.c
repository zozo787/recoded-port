/*
 * Draws the 3D frames KH_GX_DUMP=1 saved, outside the game, with the shell's
 * own renderer (../src/console/raster.c). Built and run by gx_replay.py.
 *
 * gx_replay [-a] [-s] [-x scale] [-f] [-c] [-r times] dump.bin out.ppm: -a without
 * anti-aliasing, -s without shadow polygons, -x 2 or 4 times as large, -f with
 * finer colours, -c with slanted lines without steps, -r to time the drawing.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Linked below 4 GB (-no-pie): what is static has a 32-bit address. */
#include "../src/console/gx3d.c"
#include "../src/console/raster.c"

kh_u8 kh_ds_space[KH_DS_SIZE] __attribute__((aligned(4096)));
kh_u8 *kh_io_alias = kh_ds_space + 0x02400000;
static kh_u8 images[4][0x20000], palettes[8][0x4000];

const kh_u8 *kh_vram_slot(int kind, int slot) { return kind == KH_TEX_IMAGE ? images[slot] : 0; }
const kh_u8 *kh_vram_palette_slot(int kind, int slot) { return kind == KH_TEX_PALETTE ? palettes[slot] : 0; }
int kh_trace(const char *what) { return !strcmp(what, "gxfx"); }
kh_u32 kh_frame_count(void) { return 0; }
void *kh_memcpy(void *d, const void *s, kh_u32 n) { return memcpy(d, s, n); }
void *kh_memset(void *d, int c, kh_u32 n) { return memset(d, c, n); }
int kh_file_open(const char *path, int writable) { (void)path; (void)writable; return -1; }
int kh_file_write(int fd, kh_u64 at, const void *p, kh_u32 n) { (void)fd; (void)at; (void)p; (void)n; return -1; }
void kh_file_close(int fd) { (void)fd; }
void kh_if_raise(kh_u32 bits) { (void)bits; }
kh_u32 kh_if_pending(void) { return 0; }
void kh_tick(void) {}
static int asked_scale = 1;
int kh_window_scale(void) { return asked_scale; }
int kh_env_flag(const char *name) { (void)name; return 0; }
const char *kh_getenv(const char *name) { (void)name; return 0; }
kh_u32 kh_vram_texture_loads(void) { return 0; }
void kh_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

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
