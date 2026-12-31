/* Declarations shared by the files of the host shell. */
#ifndef KH_HOST_HOST_H
#define KH_HOST_HOST_H

#include "kh_hw.h"
#include "told.h"

typedef unsigned char kh_u8;
typedef unsigned short kh_u16;
typedef unsigned int kh_u32;
typedef unsigned long long kh_u64;
typedef __UINTPTR_TYPE__ kh_address; /* on Windows a long is shorter than a pointer */
typedef signed char kh_s8;
typedef short kh_s16;
typedef int kh_s32;
typedef long long kh_s64;

/* The ARM9 I/O page: the game's view of it is trapped (io.c); the shell
   reads and writes it through kh_io_alias, which is not. */
#define KH_IO_PAGE 0x04000000u
/* Where the shell sees the I/O page without stops (see io.c). */
#define KH_IO_ALIAS 0x04400000u
extern kh_u8 *kh_io_alias;
static inline kh_address kh_host_addr(kh_address a)
{
    if (a - KH_IO_PAGE < 0x1000u && kh_io_alias)
        return (kh_address)kh_io_alias + (a - KH_IO_PAGE);
    return KH_HW(a);
}

/* A DS register or shared-area word, as host memory. */
#define KH_REG8(a) (*(volatile kh_u8 *)kh_host_addr(a))
#define KH_REG16(a) (*(volatile kh_u16 *)kh_host_addr(a))
#define KH_REG32(a) (*(volatile kh_u32 *)kh_host_addr(a))

/* A DS address held as a number (a pointer the game built from an address
   it read, a table entry) to a host pointer, and back. The executable is
   linked above 0x10000000, so no host pointer falls in the DS range. */
static inline void *kh_ptr(kh_u32 a)
{
    if (a - 0x02000000u < 0x06000000u)
        return (void *)kh_host_addr(a);
    return (void *)(kh_address)a;
}
static inline kh_u32 kh_ds_address(const void *p)
{
    kh_address off = (kh_address)p - (kh_address)kh_ds_space;
    return off < KH_DS_SIZE ? (kh_u32)(off + 0x02000000u) : (kh_u32)(kh_address)p;
}

/* platform_*.c: the only file that talks to the operating system. */
int kh_main(int argc, char **argv);
void kh_log(const char *fmt, ...);
void kh_fatal(const char *fmt, ...) __attribute__((noreturn));
void kh_exit(int code) __attribute__((noreturn));
int kh_format(char *buf, int size, const char *fmt, ...);
int kh_env_flag(const char *name);
const char *kh_getenv(const char *name);
int kh_file_open(const char *path, int writable);
void kh_file_close(int fd);
int kh_file_read(int fd, kh_u64 offset, void *dst, kh_u32 size);
int kh_file_write(int fd, kh_u64 offset, const void *src, kh_u32 size);
kh_u64 kh_file_size(int fd);
int kh_file_truncate(int fd, kh_u32 size);
int kh_stream_write(int fd, const void *src, kh_u32 size);
int kh_spawn_writer(const char *command);
/* A window, when the program has one (common): the pictures it shows,
   what the player holds, the sound it plays. */
void kh_told(const Told *is); /* once for each frame the game sends to be drawn */
void kh_paused(int how);      /* when the game's pause begins, changes or ends (told.h) */
void kh_menu(int page);       /* when the game's menu opens, turns to another page or closes (told.h) */
int kh_window_open(void);
/* Each 256x192 times its own scale both ways (see kh_gx_scale), in BGR555; in
   0x00BBGGRR, of 32 bits, where KH_FINE (raster.h) is added to the scale. */
void kh_window_picture(const void *top, int top_scale, const void *bottom, int bottom_scale);
int kh_window_scale(void); /* the 3D scale the player chose, with KH_FINE, KH_CRISP and KH_SMOOTH (raster.h); 0 without a window */
kh_u32 kh_window_input(void); /* bits 0-11 keys (input.c), 12 the stylus, 16-23 its x, 24-31 its y */
void kh_window_sound(const kh_s16 *samples, kh_u32 frames); /* stereo, 32768 Hz */
kh_u64 kh_now_ns(void);
void kh_platform_start_tick(void);
void kh_sleep_ns(kh_u64 ns);
void kh_restart(kh_u32 parameter) __attribute__((noreturn)); /* the game from its start, as after a reset of the console */
kh_u32 kh_restart_parameter(void); /* what the game left for itself then, 0 the first time */

/* runtime.c */
int kh_trace(const char *what);
void kh_trace_reset(void);
void kh_trace_frame(kh_u32 frame);
void kh_trace_place(Told *is);
int kh_placeholder(const char *name);
void *kh_memcpy(void *dst, const void *src, kh_u32 n);
void *kh_memset(void *dst, int c, kh_u32 n);

/* cpu.c */
kh_u32 OS_DisableInterrupts(void);
kh_u32 OS_RestoreInterrupts(kh_u32 state);
extern kh_u32 kh_cpsr;
void kh_irq_poll(void);
void kh_crash_context(void);

/* time.c */
kh_u64 kh_cycles(void);
kh_u64 kh_ds_ns(void);
kh_u32 kh_frame_count(void);
void kh_time_init(void);
void kh_time_update(void);
void kh_tick(void);
void kh_timer_write(kh_u32 off, int size);
void kh_time_stopped(kh_u64 ns);
kh_s64 kh_time_date(void);
int kh_time_fixed(void);
void kh_time_wait_event(void);
kh_u32 kh_if_pending(void);
void kh_if_ack(kh_u32 bits);
void kh_if_raise(kh_u32 bits);

/* arm7.c */
void kh_vblank(void);
void kh_arm7_init(void);
void kh_arm7_update(void);

/* platform_*.c, io.c, vram.c, gx3d.c, video.c, input.c, checkpoint.c */
kh_s64 kh_wall_seconds(void);
void *kh_platform_trap_page(void *page, unsigned long size, void *alias_at);
void kh_vram_init(void);
void kh_vram_remap(void);
kh_u32 kh_vram_texture_loads(void);
const kh_u8 *kh_vram_bank(int bank);
int kh_vram_kept(kh_u32 address, kh_u32 size, kh_u8 *copy);
int kh_kept(void *copy, const void *from, kh_u32 size);
const kh_u8 *kh_vram_slot(int kind, int slot);
const kh_u8 *kh_vram_palette_slot(int kind, int slot);
enum { KH_TEX_IMAGE, KH_TEX_PALETTE, KH_BG_EXT_MAIN, KH_BG_EXT_SUB, KH_OBJ_EXT };
void kh_io_init(void);
void *kh_code_redirect(unsigned long target);
void kh_io_before(kh_u32 addr, int size);
void kh_io_after_write(kh_u32 addr, int size);
void kh_io_store32(kh_u32 addr, kh_u32 value);
void kh_gx_write(kh_u32 addr, kh_u32 value);
void kh_gx_before_read(kh_u32 addr, int size);
void kh_gx_init(void);
void kh_gx_vblank(void);
void kh_gx_refresh(void);
const void *kh_gx_color(void);
const kh_u8 *kh_gx_alpha(void);
int kh_gx_scale(void);
int kh_gx_fine(void);
int kh_gx_crisp(void);
int kh_gx_width(void);
int kh_gx_scenic(void);
kh_u32 kh_gx_frames(void);
kh_u32 kh_gx_moments(void); /* those shown: with KH_SMOOTH, the ones between two frames too */
void kh_gx_dump(const char *path);
void kh_video_frame(kh_u32 frame);
void kh_input_frame(kh_u32 frame);
void kh_input_reset(void);
void kh_input_enemy(int known, int x, int z);
void kh_input_field(int x, int z, int yaw, int answer);
int kh_input_jump(int at[3]);
int kh_input_strong(void);
void kh_video_reset(void);
void kh_checkpoint_frame(kh_u32 frame);
void kh_platform_serve(const char *fifo);
int kh_input_touch(int *x, int *y);
void kh_video_draw(void);
int kh_video_write_png(const char *path);

/* rom.c, backup.c, sound.c */
int kh_rom_open(const char *path);
void kh_backup_set_rom_path(const char *rom);
void kh_backup_reset(void);
int kh_backup_receive(kh_u32 data);
void kh_wireless_receive(kh_u32 address);
void kh_wireless_update(void (*reply)(int tag, kh_u32 data, int err));
void kh_sound_receive(kh_u32 data);
void kh_sound_update(void (*reply)(int tag, kh_u32 data, int err));
kh_u64 kh_sound_next_event(void);
void kh_sound_reset(void);
int kh_rom_present(void);
int kh_rom_read(kh_u32 offset, void *dst, kh_u32 size);

/* card.c */
void kh_defer(void (*fn)(void *), void *arg);
int kh_deferred_pending(void);
void kh_deferred_run(void);

/* overlay.c */
void kh_overlay_init(void);

/* IRQ bits of IE/IF. */
#define KH_IRQ_VBLANK (1u << 0)
#define KH_IRQ_HBLANK (1u << 1)
#define KH_IRQ_VCOUNT (1u << 2)
#define KH_IRQ_TIMER0 (1u << 3)
#define KH_IRQ_DMA0 (1u << 8)
#define KH_IRQ_IPC_SYNC (1u << 16)
#define KH_IRQ_FIFO_SEND (1u << 17)
#define KH_IRQ_FIFO_RECV (1u << 18)
#define KH_IRQ_CARD (1u << 19)
#define KH_IRQ_GXFIFO (1u << 21)
#endif
