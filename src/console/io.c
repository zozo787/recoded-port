/*
 * The ARM9 I/O page (0x04000000-0x04000FFF) as registers that act.
 *
 * Some registers do something when the game reads or writes them: the
 * divider and the square root compute, the geometry engine takes commands,
 * the line counter and the timers move. Host memory cannot do that, so every
 * game access runs between kh_io_before() (the register gets its current
 * value) and, for a write, kh_io_after_write(). Most of the game's accesses
 * are instructions with a fixed address, which the build turns into calls
 * (see kh_io_stubs below); the platform keeps the page's game view without
 * access rights, so that any other access stops and is handled the same way.
 *
 * The shell's own code reaches the same memory through kh_io_alias, mapped
 * at the fixed address KH_HW(KH_IO_ALIAS), which never stops (host.h:
 * KH_REG*, kh_ptr).
 */
#include "host.h"

#if !defined(__wasm__)
extern unsigned char kh_io_stubs[];
#endif

kh_u8 *kh_io_alias;

#define IO(off) (kh_io_alias + (off))
#define R16(off) (*(volatile kh_u16 *)IO(off))
#define R32(off) (*(volatile kh_u32 *)IO(off))
#define R64(off) (*(volatile kh_u64 *)IO(off))

void kh_io_init(void)
{
    kh_io_alias = kh_platform_trap_page((void *)KH_HW(KH_IO_PAGE), 0x1000, (void *)KH_HW(KH_IO_ALIAS));
    if (!kh_io_alias)
        kh_log("kh_eu: the I/O page cannot be trapped; the divider and 3D will not work\n");
#if !defined(__wasm__)
    if (kh_trace("io"))
        kh_log("[io] stubs at %p\n", (void *)kh_io_stubs);
#endif
}

static int overlaps(kh_u32 off, int size, kh_u32 lo, kh_u32 hi)
{
    return off < hi && off + (kh_u32)size > lo;
}

/* --- Divider and square root (0x280-0x2BF) -------------------------------- */

static void divide(void)
{
    kh_u16 cnt = R16(0x280);
    int mode = cnt & 3;
    kh_s64 num = (kh_s64)R64(0x290), den = (kh_s64)R64(0x298);
    if (mode == 0) {
        num = (kh_s32)(kh_u32)num;
        den = (kh_s32)(kh_u32)den;
    } else if (mode == 1) {
        den = (kh_s32)(kh_u32)den;
    }
    cnt &= ~0xC000;
    if (R64(0x298) == 0)
        cnt |= 0x4000;
    kh_s64 quot, rem;
    if (den == 0) {
        quot = num >= 0 ? -1 : 1;
        rem = num;
        if (mode == 0)
            quot ^= (kh_s64)0xFFFFFFFF00000000ull;
    } else if (num == (kh_s64)0x8000000000000000ull && den == -1) {
        quot = num;
        rem = 0;
    } else if (mode == 0 && num == -0x80000000ll && den == -1) {
        quot = 0x80000000ll;
        rem = 0;
    } else {
        quot = num / den;
        rem = num % den;
    }
    R64(0x2A0) = (kh_u64)quot;
    R64(0x2A8) = (kh_u64)rem;
    R16(0x280) = cnt;
}

static void square_root(void)
{
    kh_u16 cnt = R16(0x2B0);
    kh_u64 v = R64(0x2B8);
    if (!(cnt & 1))
        v &= 0xFFFFFFFFu;
    kh_u64 r = 0, bit = 1ull << 62;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    R32(0x2B4) = (kh_u32)r;
    R16(0x2B0) = cnt & ~0x8000;
}

/* CP_SaveContext / CPi_RestoreContext: the divider and square-root inputs
   and modes, around code that may interrupt a calculation. */
typedef struct {
    kh_u64 div_numer, div_denom, sqrt_param;
    kh_u16 div_mode, sqrt_mode;
} CPContext;

void CP_SaveContext(CPContext *c)
{
    c->div_numer = R64(0x290);
    c->div_denom = R64(0x298);
    c->sqrt_param = R64(0x2B8);
    c->div_mode = R16(0x280) & 3;
    c->sqrt_mode = R16(0x2B0) & 1;
}

void CPi_RestoreContext(const CPContext *c)
{
    R64(0x290) = c->div_numer;
    R64(0x298) = c->div_denom;
    R16(0x280) = c->div_mode;
    R16(0x2B0) = c->sqrt_mode;
    R64(0x2B8) = c->sqrt_param;
    divide();
    square_root();
}

/* --- Hooks ----------------------------------------------------------------- */

static kh_u32 counts[0x400]; /* KH_TRACE=io: accesses per register word */
static kh_u32 last_report;

static void count(kh_u32 off)
{
    counts[off >> 2]++;
    kh_u32 frame = kh_frame_count();
    if (frame - last_report < 600)
        return;
    kh_u32 total = 0;
    for (int i = 0; i < 0x400; i++)
        total += counts[i];
    kh_log("[io] frames %u-%u: %u accesses", last_report, frame, total);
    for (int n = 0; n < 6; n++) {
        int best = 0;
        for (int i = 1; i < 0x400; i++)
            if (counts[i] > counts[best])
                best = i;
        if (!counts[best])
            break;
        kh_log(", 0x%03x x%u", best * 4, counts[best]);
        counts[best] = 0;
    }
    kh_log("\n");
    for (int i = 0; i < 0x400; i++)
        counts[i] = 0;
    last_report = frame;
}

void kh_io_before(kh_u32 addr, int size)
{
    kh_u32 off = addr - KH_IO_PAGE;
    if (kh_trace("io"))
        count(off);
    if (overlaps(off, size, 0x004, 0x008) || overlaps(off, size, 0x100, 0x110))
        kh_tick();
    if (overlaps(off, size, 0x600, 0x6A4) || overlaps(off, size, 0x320, 0x324))
        kh_gx_before_read(addr, size);
}

void kh_io_after_write(kh_u32 addr, int size)
{
    kh_u32 off = addr - KH_IO_PAGE;
    if (overlaps(off, size, 0x100, 0x110))
        kh_timer_write(off, size);
    if (overlaps(off, size, 0x060, 0x062))
        R16(0x060) &= 0xCFFF; /* underflow and overflow flags: written to clear them */
    if (overlaps(off, size, 0x240, 0x24A))
        kh_vram_remap();
    if (overlaps(off, size, 0x280, 0x2A0))
        divide();
    if (overlaps(off, size, 0x2B0, 0x2C0))
        square_root();
    if (overlaps(off, size, 0x400, 0x5D0) || overlaps(off, size, 0x600, 0x604)) {
        for (kh_u32 a = off & ~3u; a < off + (kh_u32)size; a += 4)
            kh_gx_write(KH_IO_PAGE + a, R32(a));
    }
}

#if !defined(__wasm__) /* there every access is checked: common/hooks.h */
/*
 * Direct calls instead of stops. After the link, host_build.py rewrites each
 * game instruction whose memory operand is a fixed address in the page (mov,
 * movzx, cmp, test, imul, and, or...) into a call to a stub generated in
 * kh_io_stubs. The stub calls kh_io_stub_before, runs the instruction itself
 * on the alias (at the fixed address KH_HW(KH_IO_ALIAS)), then, if it writes,
 * calls kh_io_stub_after; it keeps every register and flag the instruction
 * does not set.
 */
__asm__(".section .text.kh_io_stubs,\"ax\",@progbits\n"
        ".globl kh_io_stubs\n"
        ".p2align 4\n"
        "kh_io_stubs:\n"
        ".fill 262144,1,0xcc\n"
        ".previous\n");

__attribute__((force_align_arg_pointer)) void kh_io_stub_before(kh_u32 size, kh_u32 addr)
{
    kh_io_before(addr, (int)size);
}

__attribute__((force_align_arg_pointer)) void kh_io_stub_after(kh_u32 size, kh_u32 addr)
{
    kh_io_after_write(addr, (int)size);
}
#endif

/* A store the shell makes for the game (a DMA or copy routine into the page). */
void kh_io_store32(kh_u32 addr, kh_u32 value)
{
    R32(addr - KH_IO_PAGE) = value;
    kh_io_after_write(addr, 4);
}
