/*
 * The platform of the converted build (tools/wasm_build.py): the shell's
 * calls to the operating system, passed to the native program around the
 * converted game (runtime_native.c) through the imports named "khn". It takes the
 * place of platform_linux.c.
 */
#include "host.h"
#include "raster.h"

#define KHN(name) __attribute__((import_module("khn"), import_name(#name)))
KHN(write) void khn_write(const void *p, kh_u32 n);
KHN(exit) __attribute__((noreturn)) void khn_exit(int code);
KHN(restart) __attribute__((noreturn)) void khn_restart(kh_u32 parameter);
KHN(restart_parameter) kh_u32 khn_restart_parameter(void);
KHN(env) int khn_env(const char *name, char *out, kh_u32 size); /* length, or -1 */
KHN(arg) int khn_arg(int i, char *out, kh_u32 size);
KHN(open) int khn_open(const char *path, int writable);
KHN(close) void khn_close(int fd);
KHN(read_at) int khn_read_at(int fd, kh_u64 at, void *p, kh_u32 n);
KHN(write_at) int khn_write_at(int fd, kh_u64 at, const void *p, kh_u32 n);
KHN(file_size) kh_u64 khn_file_size(int fd);
KHN(truncate) int khn_truncate(int fd, kh_u32 n);
KHN(now_ns) kh_u64 khn_now_ns(void);
KHN(wall_seconds) kh_s64 khn_wall_seconds(void);
KHN(sleep_ns) void khn_sleep_ns(kh_u64 ns);
KHN(told) void khn_told(const Told *is);
KHN(paused) void khn_paused(int how);
KHN(menu) void khn_menu(int page);
KHN(window_open) int khn_window_open(void);
KHN(window_picture) void khn_window_picture(const void *top, int top_scale, const void *bottom, int bottom_scale);
KHN(window_scale) int khn_window_scale(void);
KHN(raster) void khn_raster(const Raster *frame);
KHN(raster_ahead) int khn_raster_ahead(const Raster *frame);
KHN(window_input) kh_u32 khn_window_input(void);
KHN(window_sound) void khn_window_sound(const kh_s16 *samples, kh_u32 frames);

int kh_vformat(char *buf, int size, const char *fmt, __builtin_va_list ap);

void kh_log(const char *fmt, ...)
{
    char buf[1024];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = kh_vformat(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    khn_write(buf, n < (int)sizeof buf ? (kh_u32)n : (kh_u32)sizeof buf - 1);
}

void kh_fatal(const char *fmt, ...)
{
    char buf[1024];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = kh_vformat(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    khn_write("kh_eu: ", 7);
    khn_write(buf, n < (int)sizeof buf ? (kh_u32)n : (kh_u32)sizeof buf - 1);
    khn_write("\n", 1);
    khn_exit(1);
}

void kh_exit(int code)
{
    khn_exit(code);
}

void kh_restart(kh_u32 parameter) { khn_restart(parameter); }
kh_u32 kh_restart_parameter(void) { return khn_restart_parameter(); }

/* The variables asked for so far: the caller keeps the pointer. */
const char *kh_getenv(const char *name)
{
    static struct {
        const char *name;
        const char *value;
    } seen[64];
    static char text[1 << 18];
    static kh_u32 used;
    static int count;
    for (int i = 0; i < count; i++) {
        int k = 0;
        while (name[k] && name[k] == seen[i].name[k])
            k++;
        if (name[k] == seen[i].name[k])
            return seen[i].value;
    }
    int n = khn_env(name, text + used, (kh_u32)sizeof text - used);
    const char *value = n < 0 ? 0 : text + used;
    if (n >= 0)
        used += (kh_u32)n + 1;
    if (count < 64) {
        seen[count].name = name;
        seen[count++].value = value;
    }
    return value;
}

int kh_env_flag(const char *name)
{
    const char *v = kh_getenv(name);
    return v && *v && *v != '0';
}

int kh_file_open(const char *path, int writable) { return khn_open(path, writable); }
void kh_file_close(int fd) { khn_close(fd); }
int kh_file_read(int fd, kh_u64 at, void *p, kh_u32 n) { return khn_read_at(fd, at, p, n); }
int kh_file_write(int fd, kh_u64 at, const void *p, kh_u32 n) { return khn_write_at(fd, at, p, n); }
kh_u64 kh_file_size(int fd) { return khn_file_size(fd); }
int kh_file_truncate(int fd, kh_u32 n) { return khn_truncate(fd, n); }
int kh_stream_write(int fd, const void *p, kh_u32 n) { (void)fd; (void)p; (void)n; return -1; }
int kh_spawn_writer(const char *command) { (void)command; return -1; }

void kh_told(const Told *is) { khn_told(is); } /* journal.c */
void kh_paused(int how) { khn_paused(how); }
void kh_menu(int page) { khn_menu(page); }
int kh_window_open(void) { return khn_window_open(); }
void kh_window_picture(const void *top, int top_scale, const void *bottom, int bottom_scale)
{
    khn_window_picture(top, top_scale, bottom, bottom_scale);
}
int kh_window_scale(void) { return khn_window_scale(); }
void kh_raster(const Raster *frame) { khn_raster(frame); } /* raster_native.c */
int kh_raster_ahead(const Raster *frame) { return khn_raster_ahead(frame); }
kh_u32 kh_window_input(void) { return khn_window_input(); }
void kh_window_sound(const kh_s16 *samples, kh_u32 frames) { khn_window_sound(samples, frames); }

kh_u64 kh_now_ns(void) { return khn_now_ns(); }
kh_s64 kh_wall_seconds(void) { return khn_wall_seconds(); }
void kh_sleep_ns(kh_u64 ns) { khn_sleep_ns(ns); }
void kh_platform_start_tick(void) {} /* registers are brought up to date when read */

void kh_platform_serve(const char *fifo)
{
    (void)fifo;
    kh_fatal("KH_CHECKPOINT needs the Linux build");
}

/* The I/O page needs no trap: hooks.h checks every access the game makes. */
void *kh_platform_trap_page(void *page, unsigned long size, void *alias)
{
    (void)page; /* still all zero */
    (void)size;
    return alias;
}

/* Stacks for the threads' C variables that live in memory (the native side
   has the rest). */
static kh_u8 shadow[32][0x40000] __attribute__((aligned(16)));

__attribute__((export_name("kh_shadow_top"))) kh_u32 kh_shadow_top(int slot)
{
    if (slot < 0 || slot >= 32)
        kh_fatal("too many threads");
    return (kh_u32)(shadow[slot] + sizeof shadow[slot]);
}

__attribute__((export_name("kh_start"))) int kh_start(void)
{
    static char text[2][512];
    static char *argv[3];
    int argc = 0;
    while (argc < 2 && khn_arg(argc, text[argc], sizeof text[0]) >= 0) {
        argv[argc] = text[argc];
        argc++;
    }
    return kh_main(argc, argv);
}

/* Where the I/O page is, for hooks.h to be checked against. */
__attribute__((export_name("kh_check_layout"))) kh_u32 kh_check_layout(void)
{
    return (kh_u32)KH_HW(KH_IO_PAGE);
}
