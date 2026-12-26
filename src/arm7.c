/*
 * The ARM7 as the ARM9 sees it, behind the PXI FIFO.
 *
 * The FIFO registers act when written, which host memory cannot do, so the
 * shell replaces the three PXI routines that touch them: PXI_InitFifo (no
 * handshake to wait for), PXI_SendWordByFifo (the word goes straight to the
 * ARM7 model) and PXIi_HandlerRecvFifoNotEmpty (replies queued by the model
 * are handed to the callbacks the game registered). A reply raises the
 * receive interrupt, so callbacks run from the interrupt side as on the DS.
 *
 * Touch panel, real-time clock, sound (sound.c), save (backup.c) and radio
 * (wireless.c) are answered. Every tag is announced as ready on the ARM7 side. The others get no
 * reply; KH_TRACE=pxi shows what the game sends.
 */
#include "host.h"

typedef void (*PxiCallback)(int tag, kh_u32 data, int err);
extern kh_u16 FifoCtrlInit;
extern PxiCallback FifoRecvCallbackTable[32];
extern void OS_SetIrqFunction(kh_u32 mask, void (*fn)(void));
extern kh_u32 OS_EnableIrqMask(kh_u32 mask);
extern kh_u32 OS_ResetRequestIrqMask(kh_u32 mask);
void PXIi_HandlerRecvFifoNotEmpty(void);
extern void TP_GetCalibratedPoint(void *out, const void *in);

#define PXI_CALLBACK_MASK_ARM9 0x027FFF88
#define PXI_CALLBACK_MASK_ARM7 0x027FFF8C

static const char *const tag_names[32] = {
    "EX", "USER_0", "USER_1", "SYSTEM", "NVRAM", "RTC", "TOUCHPANEL", "SOUND",
    "PM", "MIC", "WM", "FS", "OS", "CTRDG", "CARD", "WVR", "CTRDG_Ex", "CTRDG_PHI",
};

#define QUEUE 256
static struct {
    kh_u32 data;
    kh_u8 tag, err;
} replies[QUEUE];
static int reply_head, reply_tail;

static void reply(int tag, kh_u32 data, int err)
{
    int next = (reply_tail + 1) % QUEUE;
    if (next == reply_head)
        kh_fatal("ARM7 reply queue full");
    replies[reply_tail].data = data;
    replies[reply_tail].tag = (kh_u8)tag;
    replies[reply_tail].err = err != 0;
    reply_tail = next;
    kh_if_raise(KH_IRQ_FIFO_RECV);
}

static void report_unmodeled(int tag, kh_u32 data)
{
    static kh_u32 reported;
    if (!(reported & (1u << tag)) || kh_trace("pxi")) {
        reported |= 1u << tag;
        kh_log("kh_eu: ARM7 %s (tag %d) not modeled: command word 0x%07x\n",
               tag_names[tag] ? tag_names[tag] : "?", tag, data);
    }
}

/* SPI-style commands (touch panel, power management): a command spans one
   or more words; bit 25 starts it, bit 24 ends it, bits 8-14 of the first
   word name it. The ARM7 answers END | command << 8 | result. */
#define SPI_START (1u << 25)
#define SPI_END (1u << 24)

static kh_u32 spi_first[32];

static int spi_command(int tag, kh_u32 data)
{
    if (data & SPI_START)
        spi_first[tag] = data;
    if (!(data & SPI_END))
        return -1;
    return (int)((spi_first[tag] >> 8) & 0x7F);
}

/* The touch panel. The ARM7 leaves a sample at 0x027FFFAA as the SPI word
   x (12 bits) | y << 12 | touch << 24 | validity << 25 (0: valid), in raw
   ADC units. The stylus comes from the input script (input.c) in screen
   pixels, turned into raw units through the owner's calibration points at
   0x027FFC80 + 0x58, aiming at the middle of the pixel so the game's own
   calibration lands on it. Automatic sampling writes a sample `frequency`
   times a frame, each announced as command 0x10. */
static int auto_sampling, auto_frequency;
static kh_u32 auto_frame;

static kh_u32 to_raw(int pixel, int raw1, int raw2, int dot1, int dot2)
{
    if (dot2 == dot1)
        return (kh_u32)raw1;
    int v = raw1 + ((2 * pixel + 1 - 2 * dot1) * (raw2 - raw1)) / (2 * (dot2 - dot1));
    return (kh_u32)(v < 0 ? 0 : v > 0xFFF ? 0xFFF : v);
}

static void touch_sample(void)
{
    int x, y;
    kh_u32 word = 0;
    if (kh_input_touch(&x, &y)) {
        const kh_u32 c = 0x027FFC80 + 0x58;
        kh_u32 rx = to_raw(x, KH_REG16(c), KH_REG16(c + 6), KH_REG8(c + 4), KH_REG8(c + 10));
        kh_u32 ry = to_raw(y, KH_REG16(c + 2), KH_REG16(c + 8), KH_REG8(c + 5), KH_REG8(c + 11));
        word = rx | ry << 12 | 1u << 24;
    }
    KH_REG16(0x027FFFAA) = (kh_u16)word;
    KH_REG16(0x027FFFAC) = (kh_u16)(word >> 16);
    if (kh_trace("touch") && (word >> 24 & 1)) {
        struct { kh_u16 x, y, touch, validity; } raw = {(kh_u16)(word & 0xFFF), (kh_u16)(word >> 12 & 0xFFF), 1, 0}, out;
        TP_GetCalibratedPoint(&out, &raw);
        kh_log("[touch] frame %u: pixel %d,%d raw %03x,%03x -> the game reads %u,%u\n",
               kh_frame_count(), x, y, raw.x, raw.y, out.x, out.y);
    }
}

static void touch_panel(kh_u32 data)
{
    int command = spi_command(6, data);
    if (command < 0)
        return;
    switch (command) {
    case 0: /* one sample */
        touch_sample();
        break;
    case 1: /* automatic sampling: frequency in the first word, V-count in the last */
        auto_frequency = (int)(spi_first[6] & 0xFF);
        if (auto_frequency < 1)
            auto_frequency = 1;
        auto_sampling = 1;
        auto_frame = kh_frame_count();
        if (kh_trace("touch"))
            kh_log("[touch] frame %u: automatic sampling, %d a frame\n", auto_frame, auto_frequency);
        break;
    case 2:
        auto_sampling = 0;
        if (kh_trace("touch"))
            kh_log("[touch] frame %u: automatic sampling stops\n", kh_frame_count());
        break;
    default: /* 3: stability set-up */
        break;
    }
    reply(6, SPI_END | ((kh_u32)command << 8) | 0 /* success */, 0);
}

/* Once a frame while automatic sampling runs (from the halt loop, like the
   rest of the ARM7, never from the tick signal). */
static void touch_update(void)
{
    if (!auto_sampling)
        return;
    kh_u32 frame = kh_frame_count();
    if (frame == auto_frame)
        return;
    auto_frame = frame;
    touch_sample();
    for (int i = 0; i < auto_frequency; i++)
        reply(6, 0x10u << 8, 0);
}

/* The real-time clock: the ARM9 sends a command (bits 8-14); the ARM7
   leaves the date and time in BCD at 0x027FFDE8 and answers
   command << 8 | result. The time is the host's, in UTC shifted by
   KH_UTC_OFFSET minutes. */
static kh_u32 bcd(int v)
{
    return (kh_u32)((v / 10) << 4 | v % 10);
}

static void rtc(kh_u32 data)
{
    int command = (int)((data >> 8) & 0x7F);
    kh_s64 t = kh_time_date();
    const char *offset = kh_getenv("KH_UTC_OFFSET");
    if (offset) {
        int sign = *offset == '-' ? -1 : 1, minutes = 0;
        for (const char *c = offset + (*offset == '-' || *offset == '+'); *c >= '0' && *c <= '9'; c++)
            minutes = minutes * 10 + (*c - '0');
        t += (kh_s64)sign * minutes * 60;
    }
    kh_s64 days = t / 86400;
    int secs = (int)(t % 86400);
    /* Civil date from days since 1970-01-01. */
    kh_s64 z = days + 719468, era = z / 146097;
    int doe = (int)(z - era * 146097);
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    int day = doy - (153 * mp + 2) / 5 + 1;
    int month = mp < 10 ? mp + 3 : mp - 9;
    int year = (int)(yoe + era * 400) + (month <= 2);
    int week = (int)((days + 4) % 7); /* 1970-01-01 was a Thursday; 0 = Sunday */
    int hour = secs / 3600, minute = secs / 60 % 60, second = secs % 60;
    kh_u32 date = bcd(year % 100) | bcd(month) << 8 | bcd(day) << 16 | (kh_u32)week << 24;
    kh_u32 time = bcd(hour) | (hour >= 12 ? 0x40u : 0) | bcd(minute) << 8 | bcd(second) << 16;
    switch (command) {
    case 0x10: /* date and time */
        KH_REG32(0x027FFDE8) = date;
        KH_REG32(0x027FFDEC) = time;
        break;
    case 0x11:
        KH_REG32(0x027FFDE8) = date;
        break;
    case 0x12: /* the time part only */
        KH_REG32(0x027FFDEC) = time;
        break;
    default:
        break;
    }
    reply(5, (kh_u32)command << 8, 0);
}

/* What the ARM7 does with one word from the ARM9. */
static void arm7_receive(int tag, kh_u32 data, int err)
{
    if (kh_trace("pxi"))
        kh_log("[pxi] -> %s data 0x%07x%s\n", tag_names[tag] ? tag_names[tag] : "?", data,
               err ? " err" : "");
    switch (tag) {
    case 5:
        rtc(data);
        break;
    case 6:
        touch_panel(data);
        break;
    case 7:
        kh_sound_receive(data);
        break;
    case 10:
        kh_wireless_receive(data);
        break;
    case 11:
        if (kh_backup_receive(data))
            reply(11, 0, 1);
        break;
    default:
        report_unmodeled(tag, data);
        break;
    }
}

void PXI_InitFifo(void)
{
    kh_u32 state = OS_DisableInterrupts();
    if (!FifoCtrlInit) {
        FifoCtrlInit = 1;
        KH_REG32(PXI_CALLBACK_MASK_ARM9) = 0;
        for (int i = 0; i < 32; i++)
            FifoRecvCallbackTable[i] = 0;
        /* Send and receive FIFOs empty, receive interrupt enabled. */
        KH_REG16(0x04000184) = 0xC408 | 0x0101;
        OS_ResetRequestIrqMask(KH_IRQ_FIFO_RECV);
        OS_SetIrqFunction(KH_IRQ_FIFO_RECV, PXIi_HandlerRecvFifoNotEmpty);
        OS_EnableIrqMask(KH_IRQ_FIFO_RECV);
    }
    OS_RestoreInterrupts(state);
}

kh_s32 PXI_SendWordByFifo(kh_u32 tag, kh_u32 data, kh_u32 err)
{
    /* The data field is 26 bits on the DS, which holds any main RAM
       address; the model takes the whole word, which holds a host one. */
    arm7_receive((int)(tag & 31), data, (int)err);
    /* The answer comes right after the word on the DS: the game may wait
       for it in a loop that never halts, so it is taken here. */
    kh_irq_poll();
    return 0;
}

void PXIi_HandlerRecvFifoNotEmpty(void)
{
    while (reply_head != reply_tail) {
        int tag = replies[reply_head].tag, err = replies[reply_head].err;
        kh_u32 data = replies[reply_head].data;
        reply_head = (reply_head + 1) % QUEUE;
        if (kh_trace("pxi"))
            kh_log("[pxi] <- %s data 0x%07x\n", tag_names[tag] ? tag_names[tag] : "?", data);
        if (FifoRecvCallbackTable[tag])
            FifoRecvCallbackTable[tag](tag, data, err);
    }
}

void kh_arm7_init(void)
{
    /* Every ARM7 subsystem announces its callback. */
    KH_REG32(PXI_CALLBACK_MASK_ARM7) = 0xFFFFFFFE;
}

void kh_arm7_update(void)
{
    touch_update();
    kh_wireless_update(reply);
    kh_sound_update(reply);
}

void kh_vblank(void)
{
    KH_REG32(0x027FFC3C) += 1;
}
