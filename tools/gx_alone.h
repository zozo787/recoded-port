/*
 * The shell's 3D (../src/gx3d.c, ../src/raster.c) by itself, without the game
 * nor the rest of the platform: for gx_replay.c and ../tests/between_test.c.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/gx3d.c"
#if defined(KH_NOT_DRAWN) /* the frames asked for are only looked at */
static Raster drawn_now, begun_ahead;
void kh_raster(const Raster *r) { drawn_now = *r; }
int kh_raster_ahead(const Raster *r)
{
    begun_ahead = r ? *r : begun_ahead;
    return 1;
}
#else /* linked below 4 GB (-no-pie): what is static has a 32-bit address */
#include "../src/raster.c"
int kh_raster_ahead(const Raster *r) { (void)r; return 0; }
#endif

kh_u8 kh_ds_space[KH_DS_SIZE] __attribute__((aligned(4096)));
kh_u8 *kh_io_alias = kh_ds_space + 0x02400000;
static kh_u8 images[4][0x20000], palettes[8][0x4000];

const kh_u8 *kh_vram_slot(int kind, int slot) { return kind == KH_TEX_IMAGE ? images[slot] : kind == KH_TEX_PALETTE ? palettes[slot] : 0; }
const kh_u8 *kh_vram_palette_slot(int kind, int slot) { return kh_vram_slot(kind, slot); }
static Told told_now;
void kh_told(const Told *is) { told_now = *is; }
void kh_trace_place(Told *is) { is->mission = -1; }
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
int NNS_G3dGlb_cameraMtx[12];
void MTX_Copy43To33(const kh_s32 *from, kh_s32 *to) { (void)from; (void)to; }
void kh_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}
