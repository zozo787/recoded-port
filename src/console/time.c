/*
 * DS time from the host clock: the LCD line counter (VCOUNT, DISPSTAT), the
 * VBlank at 59.83 Hz, the V-count match, and the four timers with their
 * interrupts.
 *
 * With KH_FAST=1 a halt jumps the clock to the next display event instead
 * of sleeping, so the game runs as fast as the host allows. KH_FAST=2 does
 * so without reading the host's clock at all: each look at the clock takes a
 * fixed time, and two runs with the same input are the same run.
 *
 * Registers are host memory, so they move when kh_time_update() runs: at every
 * halt, interrupt poll and wait. A write by the game to IF (acknowledge) or to
 * a timer counter (reload value) is recognised at the next update, by comparing
 * the register with what the host last stored there.
 */
#include "host.h"

#define ARM9_BUS_HZ 33513982ull
#define CYCLES_PER_LINE 2130ull
#define LINES 263ull
#define CYCLES_PER_FRAME (CYCLES_PER_LINE * LINES)

static kh_u64 boot_ns;
static kh_u64 skipped_ns; /* KH_FAST: time jumped over instead of slept */
static int fast;
static int fixed; /* KH_FAST=2: the host's clock is not read at all */
#define FIXED_STEP_NS 200 /* what a look at the clock takes */
#define LONGEST_NS 500000000ull /* between two looks */
#define FRAME_NS 16714000ull
static kh_u64 last_cycles;
static kh_u32 if_bits;       /* authoritative IF */
static kh_u32 if_shadow;     /* what the host last wrote to REG_IF */

static struct {
    kh_u32 counter;    /* 16.16: counter value with sub-tick fraction */
    kh_u16 reload;
    kh_u16 shadow;     /* last value the host stored in TMxCNT_L */
    kh_u16 control;
} timers[4];

static const kh_u32 prescale[4] = {1, 64, 256, 1024};

/* DS time in nanoseconds since boot: host time plus what KH_FAST skipped. It
   does not run while the computer sleeps, or the program is stopped: the sound
   of a whole night would be made at once when it comes back. */
kh_u64 kh_ds_ns(void)
{
    static kh_u64 last;
    if (fixed)
        return skipped_ns += FIXED_STEP_NS;
    kh_u64 now = kh_now_ns();
    if (last && now > last + LONGEST_NS)
        boot_ns += now - last - FRAME_NS;
    last = now;
    return now - boot_ns + skipped_ns;
}

kh_u64 kh_cycles(void)
{
    kh_u64 ns = kh_ds_ns();
    return ns / 1000000000ull * ARM9_BUS_HZ + ns % 1000000000ull * ARM9_BUS_HZ / 1000000000ull;
}

kh_u32 kh_frame_count(void)
{
    return (kh_u32)(last_cycles / CYCLES_PER_FRAME);
}

static void sync_if(void)
{
    kh_u32 seen = KH_REG32(0x04000214);
    if (seen != if_shadow)
        if_bits &= ~seen; /* the game wrote 1s to acknowledge */
    KH_REG32(0x04000214) = if_bits;
    if_shadow = if_bits;
}

kh_u32 kh_if_pending(void)
{
    sync_if();
    return if_bits;
}

void kh_if_ack(kh_u32 bits)
{
    sync_if();
    if_bits &= ~bits;
    KH_REG32(0x04000214) = if_bits;
    if_shadow = if_bits;
}

void kh_if_raise(kh_u32 bits)
{
    sync_if();
    if_bits |= bits;
    KH_REG32(0x04000214) = if_bits;
    if_shadow = if_bits;
}

static void update_display(kh_u64 from, kh_u64 to)
{
    kh_u16 dispstat = KH_REG16(0x04000004);
    kh_u32 match = (dispstat >> 8) | ((dispstat & 0x80) << 1);
    /* Events crossed since the last update: VBlank start (line 192) and the
       V-count match line, once per frame each; at most two frames' worth. */
    kh_u64 first = from / CYCLES_PER_FRAME, last = to / CYCLES_PER_FRAME;
    if (last - first > 2)
        first = last - 2;
    for (kh_u64 f = first; f <= last; f++) {
        kh_u64 base = f * CYCLES_PER_FRAME;
        kh_u64 vblank = base + 192 * CYCLES_PER_LINE;
        kh_u64 vmatch = base + match * CYCLES_PER_LINE;
        if (base > from && base <= to) {
            kh_checkpoint_frame((kh_u32)f);
            kh_input_frame((kh_u32)f);
            kh_trace_frame((kh_u32)f);
            kh_video_frame((kh_u32)f);
        }
        if (vblank > from && vblank <= to) {
            if (dispstat & 0x08)
                kh_if_raise(KH_IRQ_VBLANK);
            kh_gx_vblank();
            kh_vblank();
        }
        if (match < LINES && vmatch > from && vmatch <= to && (dispstat & 0x20))
            kh_if_raise(KH_IRQ_VCOUNT);
    }
    kh_u32 line = (kh_u32)(to % CYCLES_PER_FRAME / CYCLES_PER_LINE);
    kh_u32 dot = (kh_u32)(to % CYCLES_PER_LINE);
    dispstat &= ~7;
    if (line >= 192 && line < 262)
        dispstat |= 1;
    if (dot >= 1606)
        dispstat |= 2;
    if (line == match)
        dispstat |= 4;
    KH_REG16(0x04000004) = dispstat;
    KH_REG16(0x04000006) = (kh_u16)line;
}

static void update_timers(kh_u64 elapsed)
{
    kh_u32 overflows_prev = 0;
    for (int t = 0; t < 4; t++) {
        kh_u32 base = 0x04000100 + 4 * t;
        kh_u16 control = KH_REG16(base + 2);
        kh_u16 low = KH_REG16(base);
        if (low != timers[t].shadow)
            timers[t].reload = low; /* the game wrote a reload value */
        if ((control & 0x80) && !(timers[t].control & 0x80))
            timers[t].counter = (kh_u32)timers[t].reload << 16;
        timers[t].control = control;
        kh_u32 overflows = 0;
        if (control & 0x80) {
            kh_u64 ticks;
            if ((control & 4) && t > 0)
                ticks = (kh_u64)overflows_prev << 16;
            else
                ticks = (elapsed << 16) / prescale[control & 3];
            kh_u64 value = (kh_u64)timers[t].counter + ticks;
            kh_u64 period = (kh_u64)(0x10000 - timers[t].reload) << 16;
            if (value >= 0x100000000ull) {
                kh_u64 over = value - 0x100000000ull;
                overflows = 1 + (kh_u32)(over / period);
                value = ((kh_u64)timers[t].reload << 16) + over % period;
                if (control & 0x40)
                    kh_if_raise(KH_IRQ_TIMER0 << t);
            }
            timers[t].counter = (kh_u32)value;
        }
        overflows_prev = overflows;
        timers[t].shadow = (kh_u16)(timers[t].counter >> 16);
        KH_REG16(base) = timers[t].shadow;
    }
}

/* A game write to TMxCNT_L or TMxCNT_H (from kh_io_after_write; the page was
   brought up to date just before it). The low half is the reload value; the
   counter keeps showing there. Setting the enable bit loads the counter, even
   when the game stopped and restarted the timer between two updates. */
void kh_timer_write(kh_u32 off, int size)
{
    for (int t = 0; t < 4; t++) {
        kh_u32 lo = 0x100 + 4 * t;
        kh_u32 base = 0x04000000 + lo;
        if (off < lo + 2 && off + (kh_u32)size > lo) {
            timers[t].reload = KH_REG16(base);
            KH_REG16(base) = timers[t].shadow;
        }
        if (off < lo + 4 && off + (kh_u32)size > lo + 2) {
            kh_u16 control = KH_REG16(base + 2);
            if ((control & 0x80) && !(timers[t].control & 0x80)) {
                timers[t].counter = (kh_u32)timers[t].reload << 16;
                timers[t].shadow = timers[t].reload;
                KH_REG16(base) = timers[t].shadow;
            }
            timers[t].control = control;
        }
        if (kh_trace("timer") && off < lo + 4 && off + (kh_u32)size > lo)
            kh_log("[timer] %d: reload %04x control %04x counter %08x\n", t, timers[t].reload,
                   timers[t].control, timers[t].counter);
    }
}

static volatile int updating;

/* From the platform's periodic signal: advance unless an update is running. */
void kh_tick(void)
{
    if (!updating)
        kh_time_update();
}

static kh_u32 looks; /* at the clock */

void kh_time_update(void)
{
    looks++;
    updating = 1;
    __asm__ volatile("" ::: "memory");
    kh_u64 now = kh_cycles();
    if (now <= last_cycles) {
        sync_if();
        updating = 0;
        return;
    }
    kh_u64 elapsed = now - last_cycles;
    update_display(last_cycles, now);
    update_timers(elapsed);
    last_cycles = now;
    sync_if();
    __asm__ volatile("" ::: "memory");
    updating = 0;
}

/* Cycles until the first overflow of a running, interrupting timer that
   counts the bus clock (the OS tick and alarms); ~0 if none. */
static kh_u64 next_timer_irq(void)
{
    kh_u64 best = ~0ull;
    for (int t = 0; t < 4; t++) {
        kh_u16 control = timers[t].control;
        if (!(control & 0x80) || !(control & 0x40) || ((control & 4) && t > 0))
            continue;
        kh_u64 left = 0x100000000ull - timers[t].counter;
        kh_u64 cycles = (left * prescale[control & 3] + 0xFFFF) >> 16;
        if (cycles < best)
            best = cycles;
    }
    return best;
}

/* Sleep until the next display event or about a millisecond. With
   KH_FAST, jump the clock to that event or the next timer interrupt. */
void kh_time_wait_event(void)
{
    kh_u64 now = kh_cycles();
    kh_u64 next = (now / CYCLES_PER_FRAME) * CYCLES_PER_FRAME + 192 * CYCLES_PER_LINE;
    if (next <= now)
        next += CYCLES_PER_FRAME;
    if (fast) {
        kh_u64 timer = next_timer_irq();
        if (timer < next - now)
            next = now + timer;
        /* The sound driver's alarms refill stream buffers: none is skipped. */
        kh_u64 alarm = kh_sound_next_event();
        if (alarm > now && alarm < next)
            next = alarm;
    }
    kh_u64 wait = (next - now) * 1000000000ull / ARM9_BUS_HZ;
    if (fast) {
        skipped_ns += wait + 1000;
        return;
    }
    if (wait > 1000000)
        wait = 1000000;
    kh_sleep_ns(wait + 1000);
}

/* Every turn of the game's loops that could wait (tools/wasm_build.py
   puts the calls in): one that never looks at the clock, halts or talks to
   the ARM7 would never see the interrupt it waits for. */
void kh_loop(void)
{
    static kh_u32 turns, seen;
    if (++turns < 50000)
        return;
    turns = 0;
    if (looks != seen) {
        seen = looks;
        return;
    }
    if (kh_trace("loop"))
        kh_log("[loop] frame %u: an interrupt let into a loop\n", kh_frame_count());
    if (fast)
        kh_time_wait_event();
    kh_irq_poll();
    seen = looks;
}

/* The date for the real-time clock: the host's, or a fixed one with the
   fixed clock (1 January 2011, noon). */
kh_s64 kh_time_date(void)
{
    if (fixed)
        return 1293883200 + (kh_s64)(skipped_ns / 1000000000ull);
    return kh_wall_seconds();
}

int kh_time_fixed(void)
{
    return fixed;
}

/* The program was stopped that long (checkpoint.c): DS time did not run. */
void kh_time_stopped(kh_u64 ns)
{
    if (!fixed)
        boot_ns += ns;
}

void kh_time_init(void)
{
    boot_ns = kh_now_ns();
    skipped_ns = 0;
    const char *v = kh_getenv("KH_FAST");
    fixed = v && v[0] == '2';
    fast = fixed || (v && v[0] == '1');
    last_cycles = 0;
    if_bits = if_shadow = 0;
    KH_REG32(0x04000214) = 0;
}
