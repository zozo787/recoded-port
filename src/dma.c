/*
 * The four DMA channels. A transfer happens when the game writes its control
 * register, which host memory cannot see, so the shell replaces the SDK
 * routines that start, wait for and stop a transfer
 * (MIi_DmaSetParameters, MI_WaitDma, MI_StopDma).
 *
 * Immediate, geometry FIFO and one-shot timed transfers are done at once, and
 * the channel is idle when the call returns. A repeating transfer timed on
 * HBlank or the display stays armed without transferring: this game's pictures
 * need none.
 */
#include "host.h"

#define DMA_BASE 0x040000B0
#define DMA_FILL 0x040000E0
#define CNT_ENABLE 0x80000000u
#define CNT_IRQ 0x40000000u
#define CNT_32BIT 0x04000000u
#define CNT_REPEAT 0x02000000u

static void transfer(int channel, kh_u32 src, kh_u32 dst, kh_u32 control)
{
    kh_u32 count = control & 0x1FFFFF;
    int unit = (control & CNT_32BIT) ? 4 : 2;
    int dst_mode = (control >> 21) & 3, src_mode = (control >> 23) & 3;
    int dst_step = dst_mode == 1 ? -unit : dst_mode == 2 ? 0 : unit;
    int src_step = src_mode == 1 ? -unit : src_mode == 2 ? 0 : unit;
    unsigned char *s = kh_ptr(src), *d = kh_ptr(dst);
    if (!count)
        count = 0x200000;
    if (kh_trace("dma"))
        kh_log("[dma] %d: %p -> %p, %u x %d bytes, control %08x\n", channel, s, d, count, unit, control);
    if (dst - KH_IO_PAGE < 0x1000u) {
        /* Into a register (the geometry FIFO): each word acts. */
        for (; count--; s += src_step, dst += (kh_u32)dst_step)
            kh_io_store32(dst, unit == 4 ? *(volatile kh_u32 *)s : *(volatile kh_u16 *)s);
        return;
    }
    while (count--) {
        if (unit == 4)
            *(volatile kh_u32 *)d = *(volatile kh_u32 *)s;
        else
            *(volatile kh_u16 *)d = *(volatile kh_u16 *)s;
        s += src_step;
        d += dst_step;
    }
}

void MIi_DmaSetParameters(kh_u32 channel, kh_u32 src, kh_u32 dest, kh_u32 control, kh_u32 mode)
{
    volatile kh_u32 *regs = (volatile kh_u32 *)kh_host_addr(DMA_BASE + channel * 12);
    /* Fill transfers read a fill word the SDK stores beside the channels. */
    if (mode & 0x10) {
        volatile kh_u32 *fill = (volatile kh_u32 *)kh_host_addr(DMA_FILL + channel * 4);
        *fill = src;
        src = (kh_u32)(unsigned long)fill;
    } else if (mode & 0x20) {
        volatile kh_u16 *fill = (volatile kh_u16 *)kh_host_addr(DMA_FILL + channel * 4);
        *fill = (kh_u16)src;
        src = (kh_u32)(unsigned long)fill;
    }
    regs[0] = src;
    regs[1] = dest;
    regs[2] = control;
    if (!(control & CNT_ENABLE))
        return;
    int timing = (control >> 27) & 7;
    if ((control & CNT_REPEAT) && (timing == 2 || timing == 3 || timing == 1)) {
        if (kh_trace("dma"))
            kh_log("[dma] %d: repeating transfer (timing %d) left armed\n", (int)channel, timing);
        return;
    }
    transfer((int)channel, src, dest, control);
    regs[2] = control & ~CNT_ENABLE;
    if (control & CNT_IRQ)
        kh_if_raise(KH_IRQ_DMA0 << channel);
}

void MI_WaitDma(kh_u32 channel)
{
    volatile kh_u32 *regs = (volatile kh_u32 *)kh_host_addr(DMA_BASE + channel * 12);
    regs[2] &= ~CNT_ENABLE;
}

void MI_StopDma(kh_u32 channel)
{
    volatile kh_u32 *regs = (volatile kh_u32 *)kh_host_addr(DMA_BASE + channel * 12);
    regs[2] &= ~(CNT_ENABLE | 0x3A000000u);
}

/*
 * Geometry command lists sent in the background. The SDK feeds the geometry
 * FIFO from its "less than half full" interrupt (or a FIFO-timed DMA) and
 * calls back when the list is in. The host FIFO drains as it is written, so
 * the list goes in at once and the callback follows; game loops that spin on
 * the callback's flag then never wait for an interrupt.
 */
static void send_gx_now(const void *src, kh_u32 size, void (*callback)(void *), void *arg)
{
    const unsigned char *s = kh_ptr((kh_u32)(unsigned long)src);
    if (kh_trace("dma"))
        kh_log("[dma] gx list %p, %u bytes\n", s, size);
    for (kh_u32 i = 0; i + 4 <= size; i += 4)
        kh_io_store32(0x04000400, *(const volatile kh_u32 *)(s + i));
    if (callback)
        callback(arg);
}

void MI_SendGXCommandAsync(kh_u32 channel, const void *src, kh_u32 size, void (*callback)(void *), void *arg)
{
    (void)channel;
    send_gx_now(src, size, callback, arg);
}

void MI_SendGXCommandAsyncFast(kh_u32 channel, const void *src, kh_u32 size, void (*callback)(void *), void *arg)
{
    (void)channel;
    send_gx_now(src, size, callback, arg);
}
