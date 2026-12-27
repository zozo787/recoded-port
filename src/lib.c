/*
 * The game's assembly routines, in C: MI copies and fills, the ITCM memory
 * routines, the BIOS calls (CpuSet, decompression, waits, division), the MSL
 * integer and soft-float helpers, matrices, sorting.
 *
 * Calling conventions follow the declarations the game's C uses. Where the
 * DS returns two words in r0:r1 (_s32_div_f, Div: quotient and remainder), the
 * host returns a 64-bit value: i686 returns it in edx:eax, so callers that
 * declare an int read the quotient and those that declare a 64-bit value read
 * both.
 */
#include "host.h"

/* ------------------------------------------------------------------ */
/* MI */

/* Offset of a game pointer in the I/O page, or 0x1000 and above. Copies to
   or from registers go to the I/O hooks directly: through the page's trap
   each word would cost a signal. */
static kh_u32 io_offset(const volatile void *p)
{
    return (kh_u32)((unsigned long)p - KH_HW(KH_IO_PAGE));
}

void MIi_CpuCopy32(const void *src, void *dst, kh_u32 size)
{
    const kh_u32 *s = src;
    kh_u32 *d = dst;
    kh_u32 from = io_offset(src), to = io_offset(dst);
    size &= ~3u;
    if (from < 0x1000u) {
        kh_io_before(KH_IO_PAGE + from, (int)size);
        s = (const kh_u32 *)kh_host_addr(KH_IO_PAGE + from);
    }
    if (to < 0x1000u) {
        for (kh_u32 i = 0; i < size; i += 4)
            kh_io_store32(KH_IO_PAGE + to + i, *s++);
        return;
    }
    for (; size; size -= 4)
        *d++ = *s++;
}

void MIi_CpuClear32(kh_u32 data, void *dst, kh_u32 size)
{
    kh_u32 *d = dst;
    for (size &= ~3u; size; size -= 4)
        *d++ = data;
}

void MIi_CpuCopyFast(const void *src, void *dst, kh_u32 size) { MIi_CpuCopy32(src, dst, size); }
void MIi_CpuClearFast(kh_u32 data, void *dst, kh_u32 size) { MIi_CpuClear32(data, dst, size); }

void MIi_CpuSend32(const void *src, volatile void *dst, kh_u32 size)
{
    const kh_u32 *s = src;
    volatile kh_u32 *d = dst;
    kh_u32 io = io_offset(dst);
    if (io < 0x1000u) {
        /* A register (the geometry FIFO): straight to its hooks, no trap. */
        for (size &= ~3u; size; size -= 4)
            kh_io_store32(KH_IO_PAGE + io, *s++);
        return;
    }
    for (size &= ~3u; size; size -= 4)
        *d = *s++;
}

void MIi_CpuCopy16Backward(const void *src, void *dst, kh_u32 size)
{
    const kh_u16 *s = (const kh_u16 *)((const char *)src + (size & ~1u));
    kh_u16 *d = (kh_u16 *)((char *)dst + (size & ~1u));
    for (size &= ~1u; size; size -= 2)
        *--d = *--s;
}

void MI_CpuFill8(void *dst, kh_u8 value, kh_u32 size)
{
    kh_u8 *d = dst;
    while (size--)
        *d++ = value;
}

void MI_CpuCopy8(const void *src, void *dst, kh_u32 size)
{
    const kh_u8 *s = src;
    kh_u8 *d = dst;
    if (d > s && d < s + size) {
        while (size--)
            d[size] = s[size];
        return;
    }
    while (size--)
        *d++ = *s++;
}

void MI_Copy36B(const void *src, void *dst) { MIi_CpuCopy32(src, dst, 36); }
void MI_Copy48B(const void *src, void *dst) { MIi_CpuCopy32(src, dst, 48); }
void MI_Copy64B(const void *src, void *dst) { MIi_CpuCopy32(src, dst, 64); }
void MI_Zero36B(void *dst) { MIi_CpuClear32(0, dst, 36); }

/* ITCM memory routines: fill, forward copy, overlapping copy (bytes). */
void func_01ff88c4(void *dst, int value, kh_u32 size) { MI_CpuFill8(dst, (kh_u8)value, size); }
void func_01ff8ad8(const void *src, void *dst, kh_u32 size) { MI_CpuCopy8(src, dst, size); }
void func_01ff8dc8(const void *src, void *dst, kh_u32 size) { MI_CpuCopy8(src, dst, size); }

/* Backward LZ of the static module and the overlays (NitroSDK
   MIi_UncompressBackward): the footer below `bottom` gives the compressed
   span and the size it grows by; decoding runs downwards in place. */
void MIi_UncompressBackward(void *bottom_)
{
    kh_u8 *bottom = bottom_;
    if (!bottom)
        return;
    kh_u32 offsets = *(kh_u32 *)(bottom - 8);
    kh_u32 extra = *(kh_u32 *)(bottom - 4);
    kh_u8 *in = bottom - (offsets >> 24);
    kh_u8 *top = bottom - (offsets & 0xFFFFFF);
    kh_u8 *out = bottom + extra;
    while (in > top) {
        kh_u8 flags = *--in;
        for (int i = 0; i < 8 && in > top; i++, flags <<= 1) {
            if (!(flags & 0x80)) {
                *--out = *--in;
            } else {
                kh_u32 v = (kh_u32)*--in << 8;
                v |= *--in;
                kh_u32 len = (v >> 12) + 3;
                kh_u32 disp = (v & 0xFFF) + 3;
                while (len--) {
                    out--;
                    *out = out[disp];
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* BIOS */

void CpuSet(const void *src, void *dst, kh_u32 control)
{
    kh_u32 count = control & 0x1FFFFF;
    int fill = (control >> 24) & 1;
    if (control & (1u << 26)) {
        const kh_u32 *s = src;
        kh_u32 *d = dst, v = *s;
        while (count--)
            *d++ = fill ? v : *s++;
    } else {
        const kh_u16 *s = src;
        kh_u16 *d = dst, v = *s;
        while (count--)
            *d++ = fill ? v : *s++;
    }
}

void CpuFastSet(const void *src, void *dst, kh_u32 control)
{
    kh_u32 count = ((control & 0x1FFFFF) + 7) & ~7u;
    const kh_u32 *s = src;
    kh_u32 *d = dst, v = *s;
    int fill = (control >> 24) & 1;
    while (count--)
        *d++ = fill ? v : *s++;
}

void WaitByLoop(kh_s32 count)
{
    (void)count;
    kh_time_update();
}

extern void OS_Halt(void);

void Halt(void) { OS_Halt(); }

/* IntrWait(discard, mask): wait until the IRQ handler sets one of `mask` in
   the interrupt check word at the top of the data TCM. */
void IntrWait(int discard, kh_u32 mask)
{
    volatile kh_u32 *check = (volatile kh_u32 *)KH_HW(0x027E3FF8);
    if (discard)
        *check &= ~mask;
    for (;;) {
        if (*check & mask) {
            *check &= ~mask;
            return;
        }
        OS_Halt();
    }
}

void VBlankIntrWait(void) { IntrWait(1, 1); }

kh_u64 Div(kh_s32 n, kh_s32 d)
{
    kh_s32 q = d ? n / d : (n < 0 ? 1 : -1);
    kh_s32 r = d ? n % d : n;
    return (kh_u32)q | ((kh_u64)(kh_u32)r << 32);
}

kh_s32 Mod(kh_s32 n, kh_s32 d) { return d ? n % d : n; }

kh_u16 Sqrt(kh_u32 x)
{
    kh_u32 r = 0, bit = 1u << 30;
    while (bit > x)
        bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (kh_u16)r;
}

kh_u16 GetCRC16(kh_u16 crc, const void *data, kh_u32 size)
{
    const kh_u8 *p = data;
    for (kh_u32 i = 0; i < size; i++) {
        crc ^= p[i];
        for (int j = 0; j < 8; j++)
            crc = (kh_u16)(crc & 1 ? crc >> 1 ^ 0xA001 : crc >> 1);
    }
    return crc;
}

int IsDebugger(void) { return 0; }

void SoftReset(void) { kh_fatal("the game asked for a soft reset (not modeled)"); }

/* Decompression into 8-bit writable memory, from memory. */
void LZ77UnCompReadNormalWrite8bit(const void *src, void *dst)
{
    const kh_u8 *s = src;
    kh_u8 *d = dst;
    kh_u32 size = *(const kh_u32 *)s >> 8;
    s += 4;
    while (size) {
        kh_u8 flags = *s++;
        for (int i = 0; i < 8 && size; i++, flags <<= 1) {
            if (flags & 0x80) {
                kh_u32 len = (s[0] >> 4) + 3;
                kh_u32 disp = (((s[0] & 0xF) << 8) | s[1]) + 1;
                s += 2;
                while (len-- && size) {
                    *d = *(d - disp);
                    d++;
                    size--;
                }
            } else {
                *d++ = *s++;
                size--;
            }
        }
    }
}

void RLUnCompReadNormalWrite8bit(const void *src, void *dst)
{
    const kh_u8 *s = src;
    kh_u8 *d = dst;
    kh_u32 size = *(const kh_u32 *)s >> 8;
    s += 4;
    while (size) {
        kh_u8 flag = *s++;
        kh_u32 len;
        if (flag & 0x80) {
            len = (flag & 0x7F) + 3;
            kh_u8 v = *s++;
            while (len-- && size) {
                *d++ = v;
                size--;
            }
        } else {
            len = (flag & 0x7F) + 1;
            while (len-- && size) {
                *d++ = *s++;
                size--;
            }
        }
    }
}

/* Callback-stream variants write 16 bits at a time (VRAM-safe). */
typedef struct {
    int (*initStream)(const kh_u8 *src, void *dst, const void *param);
    int (*terminateStream)(const kh_u8 *src);
    kh_u8 (*readByte)(const kh_u8 *src);
    kh_u16 (*readShort)(const kh_u8 *src);
    kh_u32 (*readWord)(const kh_u8 *src);
} KhUncompCallbacks;

static void write_byte16(kh_u8 *base, kh_u32 at, kh_u8 v)
{
    kh_u16 *h = (kh_u16 *)(base + (at & ~1u));
    *h = (at & 1) ? (kh_u16)((*h & 0x00FF) | (v << 8)) : (kh_u16)((*h & 0xFF00) | v);
}

static kh_u8 read_byte16(const kh_u8 *base, kh_u32 at)
{
    kh_u16 h = *(const kh_u16 *)(base + (at & ~1u));
    return (at & 1) ? (kh_u8)(h >> 8) : (kh_u8)h;
}

int LZ77UnCompReadByCallbackWrite16bit(const kh_u8 *src, void *dst, const void *param,
                                       const KhUncompCallbacks *cb)
{
    kh_u32 header = (kh_u32)cb->initStream(src, dst, param);
    kh_u32 size = header >> 8, out = 0;
    src += 4;
    while (out < size) {
        kh_u8 flags = cb->readByte(src++);
        for (int i = 0; i < 8 && out < size; i++, flags <<= 1) {
            if (flags & 0x80) {
                kh_u8 a = cb->readByte(src++), b = cb->readByte(src++);
                kh_u32 len = (a >> 4) + 3, disp = (((a & 0xF) << 8) | b) + 1;
                while (len-- && out < size) {
                    write_byte16(dst, out, read_byte16(dst, out - disp));
                    out++;
                }
            } else {
                write_byte16(dst, out++, cb->readByte(src++));
            }
        }
    }
    if (cb->terminateStream)
        cb->terminateStream(src);
    return (int)size;
}

int RLUnCompReadByCallbackWrite16bit(const kh_u8 *src, void *dst, const void *param,
                                     const KhUncompCallbacks *cb)
{
    kh_u32 header = (kh_u32)cb->initStream(src, dst, param);
    kh_u32 size = header >> 8, out = 0;
    src += 4;
    while (out < size) {
        kh_u8 flag = cb->readByte(src++);
        if (flag & 0x80) {
            kh_u32 len = (flag & 0x7F) + 3;
            kh_u8 v = cb->readByte(src++);
            while (len-- && out < size)
                write_byte16(dst, out++, v);
        } else {
            kh_u32 len = (flag & 0x7F) + 1;
            while (len-- && out < size)
                write_byte16(dst, out++, cb->readByte(src++));
        }
    }
    if (cb->terminateStream)
        cb->terminateStream(src);
    return (int)size;
}

/* ------------------------------------------------------------------ */
/* MSL integer helpers */

kh_u64 _s32_div_f(kh_s32 n, kh_s32 d)
{
    if (!d) /* the ARM helpers leave the dividend as quotient, remainder 0 */
        return (kh_u32)n;
    if (n == (kh_s32)0x80000000 && d == -1)
        return 0x80000000u;
    return (kh_u32)(n / d) | ((kh_u64)(kh_u32)(n % d) << 32);
}

kh_u64 _u32_div_f(kh_u32 n, kh_u32 d)
{
    if (!d)
        return n;
    return (n / d) | ((kh_u64)(n % d) << 32);
}

kh_s64 _ll_mul(kh_s64 a, kh_s64 b) { return (kh_s64)((kh_u64)a * (kh_u64)b); }
kh_s64 _ll_sdiv(kh_s64 a, kh_s64 b) { return b ? a / b : a; }
kh_u64 _ll_udiv(kh_u64 a, kh_u64 b) { return b ? a / b : a; }
kh_s64 _ll_mod(kh_s64 a, kh_s64 b) { return b ? a % b : a; }
kh_u64 _ull_mod(kh_u64 a, kh_u64 b) { return b ? a % b : a; }

/* Soft-float helpers the game calls by name. Single precision ones take and
   return IEEE bit patterns (the game declares them with u32). */
static float f_of(kh_u32 bits)
{
    union { kh_u32 u; float f; } v = {bits};
    return v.f;
}
static kh_u32 bits_of(float f)
{
    union { float f; kh_u32 u; } v = {f};
    return v.u;
}

kh_u32 _fadd(kh_u32 a, kh_u32 b) { return bits_of(f_of(a) + f_of(b)); }
kh_u32 _fsub(kh_u32 a, kh_u32 b) { return bits_of(f_of(a) - f_of(b)); }
kh_u32 _fmul(kh_u32 a, kh_u32 b) { return bits_of(f_of(a) * f_of(b)); }
kh_u32 _fflt(int x) { return bits_of((float)x); }
/* Towards zero; from 2^31 on (and for a NaN) the end of the range its sign
   gives, as the DS routine. */
int _ffix(kh_u32 a)
{
    if ((a >> 23 & 0xFF) >= 0x9E)
        return a >> 31 ? -0x7FFFFFFF - 1 : 0x7FFFFFFF;
    return (int)f_of(a);
}
float _d2f(double x) { return (float)x; }
double _dflt(int x) { return (double)x; }
double _dsub(double a, double b) { return a - b; }

double MSL_Sqrt(double x)
{
#if defined(__i386__) /* the 32-bit program has no library to ask */
    double r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
#else
    return __builtin_sqrt(x);
#endif
}

/* ------------------------------------------------------------------ */
/* Matrices (fx32, row vectors as in NitroSDK). */

typedef kh_s32 fx;

void MTX_Identity22_(fx *m) { m[0] = 0x1000; m[1] = 0; m[2] = 0; m[3] = 0x1000; }

void MTX_Identity33_(fx *m)
{
    for (int i = 0; i < 9; i++)
        m[i] = (i % 4 == 0) ? 0x1000 : 0;
}

void MTX_Identity43_(fx *m)
{
    for (int i = 0; i < 12; i++)
        m[i] = 0;
    m[0] = m[4] = m[8] = 0x1000;
}

void MTX_Identity44_(fx *m)
{
    for (int i = 0; i < 16; i++)
        m[i] = (i % 5 == 0) ? 0x1000 : 0;
}

void MTX_Copy43To44_(const fx *s, fx *d)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++)
            d[r * 4 + c] = s[r * 3 + c];
        d[r * 4 + 3] = r == 3 ? 0x1000 : 0;
    }
}

void MTX_Copy44To43_(const fx *s, fx *d)
{
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            d[r * 3 + c] = s[r * 4 + c];
}

void MTX_Copy33To43(const fx *s, fx *d)
{
    for (int i = 0; i < 9; i++)
        d[i] = s[i];
    d[9] = d[10] = d[11] = 0;
}

/* Rows become columns, whatever the name says: the inverse of a rotation. */
void MTX_Copy43To33(const fx *s, fx *d)
{
    fx t[9];
    for (int i = 0; i < 9; i++)
        t[i / 3 + i % 3 * 3] = s[i];
    for (int i = 0; i < 9; i++)
        d[i] = t[i];
}

void MTX_RotX43_(fx *m, fx s, fx c)
{
    MTX_Identity43_(m);
    m[4] = c; m[5] = s;
    m[7] = -s; m[8] = c;
}

void MTX_RotY43_(fx *m, fx s, fx c)
{
    MTX_Identity43_(m);
    m[0] = c; m[2] = -s;
    m[6] = s; m[8] = c;
}

void MTX_RotY33_(fx *m, fx s, fx c)
{
    MTX_Identity33_(m);
    m[0] = c; m[2] = -s;
    m[6] = s; m[8] = c;
}

void MTX_RotZ33_(fx *m, fx s, fx c)
{
    MTX_Identity33_(m);
    m[0] = c; m[1] = s;
    m[3] = -s; m[4] = c;
}

/* ------------------------------------------------------------------ */
/* The geometry FIFO, given as a host pointer into the game's view of the
   I/O page. */

static kh_u32 fifo_address(const volatile void *p)
{
    return kh_ds_address((const void *)p);
}

void GX_SendFifo48B(const void *src, void *dst)
{
    const kh_u32 *s = src;
    kh_u32 a = fifo_address(dst);
    for (int i = 0; i < 12; i++)
        kh_io_store32(a, s[i]);
}

void GXi_NopClearFifo128_(volatile kh_u32 *fifo)
{
    kh_u32 a = fifo_address(fifo);
    for (int i = 0; i < 32; i++)
        kh_io_store32(a, 0);
}

/* ------------------------------------------------------------------ */
/* MATH_QSort (func_0200dc4c): sort `num` elements of `width` bytes. */

typedef int (*KhCompare)(const void *, const void *);

static void swap_bytes(kh_u8 *a, kh_u8 *b, kh_u32 width)
{
    while (width--) {
        kh_u8 t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

/* The DS routine's own steps, so that equal elements end in the same order:
   a quicksort around the middle element, the shorter side first. */
void func_0200dc4c(void *head, kh_u32 num, kh_u32 width, KhCompare compare, void *work)
{
    kh_u8 *stack[2 * 34], *base = head;
    int depth = 0;
    (void)work;
    if ((kh_s32)num <= 1)
        return;
    int shift = 32 - __builtin_clz(width);
    stack[depth++] = base;
    stack[depth++] = base + (num - 1) * width;
    while (depth) {
        kh_u8 *hi = stack[--depth], *lo = stack[--depth];
        if ((kh_u32)(hi - lo) == width) {
            if (compare(lo, hi) > 0)
                swap_bytes(lo, hi, width);
            continue;
        }
        swap_bytes(lo + ((kh_u32)(hi - lo) >> shift) * width, lo, width);
        kh_u8 *l = lo + width, *r = hi;
        for (;;) {
            while (l < hi && compare(l, lo) < 0)
                l += width;
            while (compare(r, lo) > 0)
                r -= width;
            if (l >= r)
                break;
            swap_bytes(l, r, width);
            l += width;
            r -= width;
            if (l > r)
                break;
        }
        swap_bytes(lo, r, width);
        int left_longer = r - lo > hi - r;
        for (int i = 0; i < 2; i++) {
            if ((i == 0) == left_longer) {
                if (lo < r - width) {
                    stack[depth++] = lo;
                    stack[depth++] = r - width;
                }
            } else if (r + width < hi) {
                stack[depth++] = r + width;
                stack[depth++] = hi;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* MI_ReadUncompLZ8: NitroSDK's streaming LZ77 decoder, fed piece by piece.
   A line-for-line transcription of the ARM routine; the context keeps the
   decoder state between calls. Returns the bytes still to produce. */

typedef struct {
    kh_u8 *destp;
    kh_s32 destCount;
    kh_u32 length;
    kh_u16 destTmp;
    kh_u8 destTmpCnt;
    kh_u8 flags;
    kh_u8 flagIndex;
    kh_u8 lengthFlg;
    kh_u8 exFormat;
    kh_u8 padding;
} KhUncompContextLZ;

kh_s32 MI_ReadUncompLZ8(KhUncompContextLZ *c, const kh_u8 *data, kh_u32 len)
{
    kh_u8 *d = c->destp;
    kh_s32 count = c->destCount;
    kh_u32 flags = c->flags, index = c->flagIndex;
    kh_u32 length = c->length, lengthFlg = c->lengthFlg, ex = c->exFormat;

top:
    if (count <= 0)
        goto done;
    if (index == 0)
        goto next_flags;
block:
    if (len == 0)
        goto done;
    if (!(flags & 0x80)) {
        *d++ = *data++;
        count--;
        len--;
        goto advance;
    }
reference:
    if (lengthFlg == 0)
        goto displacement;
    if (ex == 1) {
        lengthFlg--;
        if (lengthFlg == 0) {
            length += *data++;
            goto length_done;
        }
        if (lengthFlg == 1) {
            length += (kh_u32)*data++ << 8;
            goto length_more;
        }
        length = *data++;
        if (length & 0xE0) {
            length += 0x10;
            lengthFlg = 0;
            goto length_done;
        }
        if (length & 0x10) {
            length = 0x1110 + ((length & 0xF) << 16);
        } else {
            length = 0x110 + ((length & 0xF) << 8);
            lengthFlg = 1;
        }
    length_more:
        if (--len == 0)
            goto done;
        goto reference;
    }
    length = *data++ + 0x30;
    lengthFlg = 0;
length_done:
    if (--len == 0)
        goto done;
displacement: {
        kh_u32 disp = (((length & 0xF) << 8) | *data++) + 1;
        kh_s32 n;
        lengthFlg = 3;
        len--;
        n = (kh_s32)length >> 4;
        length = (kh_u32)n;
        while (n > 0) {
            *d = *(d - disp);
            d++;
            count--;
            n--;
        }
        length = 0;
    }
advance:
    if (count == 0)
        goto done;
    flags <<= 1;
    if (--index)
        goto block;
next_flags:
    if (len == 0)
        goto done;
    flags = *data++;
    index = 8;
    len--;
    goto top;
done:
    c->destp = d;
    c->destCount = count;
    c->flags = (kh_u8)flags;
    c->flagIndex = (kh_u8)index;
    c->length = length;
    c->lengthFlg = (kh_u8)lengthFlg;
    c->exFormat = (kh_u8)ex;
    return count;
}
