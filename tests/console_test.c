/*
 * Tests of what stands for the console's own routines (../src/lib.c, ../src/sha1.c):
 * decompression, checksums, division, roots, sorting, copies. What is compressed
 * is made up here.
 */
#include "../src/lib.c"
#include "../src/sha1.c"

#include "check.h"

/* What those files ask of the others. */
unsigned char kh_ds_space[1];
unsigned char *kh_io_alias;
void kh_fatal(const char *text, ...) { printf("FAILED: %s\n", text); exit(1); }
void kh_io_before(kh_u32 a, int size) { (void)a, (void)size; }
void kh_io_store32(kh_u32 a, kh_u32 v) { (void)a, (void)v; }
void OS_Halt(void) {}
void kh_time_update(void) {}
kh_u32 OS_DisableInterrupts(void) { return 0; }
kh_u32 OS_RestoreInterrupts(kh_u32 state) { return state; }
void *kh_memcpy(void *to, const void *from, kh_u32 n) { return memcpy(to, from, n); }
void *kh_memset(void *to, int c, kh_u32 n) { return memset(to, c, n); }

enum { ROOM = 20000 };
static kh_u8 plain[ROOM], packed_[ROOM * 2 + 64], out[ROOM * 2 + 64];

/* Bytes that repeat themselves now and then. */
static int make_plain(void)
{
    int n = 1 + (int)any(ROOM - 1);
    for (int i = 0; i < n;) {
        int again = i > 3 && any(3), length = 1 + (int)any(40), from = again ? 1 + (int)any(i < 4000 ? (unsigned)i : 4000) : 0;
        unsigned char one = (unsigned char)any(256);
        for (; length-- && i < n; i++)
            plain[i] = again ? plain[i - from] : any(2) ? one : (unsigned char)any(256);
    }
    return n;
}

/* The longest repetition before i (or after it, going down), at least `nearest` away. */
static int repeated(const kh_u8 *p, int i, int n, int nearest, int farthest, int *away)
{
    int best = 0;
    for (int tries = 0; tries < 200; tries++) {
        int d = nearest + (tries < 40 ? tries : (int)any(4000)), length = 0;
        if (d > i || d > farthest)
            continue;
        while (length < 18 && i + length < n && p[i + length] == p[i + length - d])
            length++;
        if (length > best)
            best = length, *away = d;
    }
    return best;
}

static int pack(kh_u8 *to, const kh_u8 *p, int n, int nearest)
{
    int at = 0;
    for (int i = 0; i < n;) {
        kh_u8 *flags = &to[at++];
        *flags = 0;
        for (int bit = 0; bit < 8 && i < n; bit++) {
            int away = 0, length = repeated(p, i, n, nearest, 4096 + nearest - 1, &away);
            if (length >= 3) {
                *flags |= (kh_u8)(0x80 >> bit);
                to[at++] = (kh_u8)((length - 3) << 4 | (away - nearest) >> 8);
                to[at++] = (kh_u8)(away - nearest);
                i += length;
            } else {
                to[at++] = p[i++];
            }
        }
    }
    return at;
}

static int untouched(const kh_u8 *p) /* 32 bytes after the end */
{
    int ok = 1;
    for (int i = 0; i < 32; i++)
        ok &= p[i] == 0xA5;
    return ok;
}

static int no_start(const kh_u8 *from, void *to, const void *with) { (void)to, (void)with; return (int)*(const kh_u32 *)from; }
static int no_end(const kh_u8 *from) { (void)from; return 0; }
static kh_u8 a_byte(const kh_u8 *from) { return *from; }

static void decompression(void)
{
    static const KhUncompCallbacks stream = {no_start, no_end, a_byte, 0, 0};
    for (int round = 0; round < 60; round++) {
        int n = make_plain(), size;
        *(kh_u32 *)packed_ = (kh_u32)n << 8 | 0x10;
        size = 4 + pack(packed_ + 4, plain, n, 1);
        memset(out, 0xA5, sizeof out);
        LZ77UnCompReadNormalWrite8bit(packed_, out);
        T(!memcmp(out, plain, n) && untouched(out + n));

        /* In pieces of any size, as files come. */
        KhUncompContextLZ c = {0};
        memset(out, 0xA5, sizeof out);
        c.destp = out, c.destCount = n, c.lengthFlg = 3;
        kh_s32 left = n;
        for (int at = 4; at < size;) {
            int piece = 1 + (int)any(300);
            piece = piece > size - at ? size - at : piece;
            left = MI_ReadUncompLZ8(&c, packed_ + at, (kh_u32)piece);
            at += piece;
        }
        T(left == 0 && !memcmp(out, plain, n) && untouched(out + n));

        /* 16 bits at a time, for the video memory. */
        memset(out, 0xA5, sizeof out);
        T(LZ77UnCompReadByCallbackWrite16bit(packed_, out, 0, &stream) == n);
        T(!memcmp(out, plain, n) && untouched(out + n + 1));

        /* Runs of one byte. */
        kh_u8 *to = packed_ + 4;
        for (int i = 0; i < n;) {
            int run = 1;
            while (run < 130 && i + run < n && plain[i + run] == plain[i])
                run++;
            if (run >= 3) {
                *to++ = (kh_u8)(0x80 | (run - 3)), *to++ = plain[i];
                i += run;
            } else {
                int some = n - i < 20 ? n - i : 20;
                *to++ = (kh_u8)(some - 1);
                memcpy(to, plain + i, some);
                to += some, i += some;
            }
        }
        memset(out, 0xA5, sizeof out);
        RLUnCompReadNormalWrite8bit(packed_, out);
        T(!memcmp(out, plain, n) && untouched(out + n));
        memset(out, 0xA5, sizeof out);
        T(RLUnCompReadByCallbackWrite16bit(packed_, out, 0, &stream) == n && !memcmp(out, plain, n));

        /* From the end down, over itself, as the overlays are. */
        static kh_u8 turned[ROOM], back[ROOM * 2];
        for (int i = 0; i < n; i++)
            turned[i] = plain[n - 1 - i];
        size = pack(back, turned, n, 3);
        int start = n / 8 + 16; /* far enough not to write over what is still to be read */
        memset(out, 0xA5, sizeof out);
        for (int i = 0; i < size; i++)
            out[size - 1 - i] = back[i];
        kh_u8 *foot = out + size;
        kh_u32 offsets[2] = {8u << 24 | (kh_u32)(size + 8), (kh_u32)(start + n - size - 8)};
        memcpy(foot, offsets, 8);
        MIi_UncompressBackward(foot + 8);
        T(!memcmp(out + start, plain, n));
    }
}

static int by_key(const void *a, const void *b) { return ((const int *)a)[0] < ((const int *)b)[0] ? -1 : ((const int *)a)[0] > ((const int *)b)[0]; }

static void checksums(void)
{
    static const kh_u32 start[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    static const kh_u32 abc[5] = {0xA9993E36, 0x4706816A, 0xBA3E2571, 0x7850C26C, 0x9CD0D89D};     /* the standard's examples */
    static const kh_u32 two[5] = {0x84983E44, 0x1C3BD26E, 0xBAAE4AA1, 0xF95129E5, 0xE54670F1};
    Sha1Context c;
    memcpy(c.hash, start, 20);
    memset(c.block, 0, 64);
    memcpy(c.block, "abc\x80", 4), c.block[63] = 24;
    MATHi_SHA1ProcessBlock(&c);
    T(!memcmp(c.hash, abc, 20));
    memcpy(c.hash, start, 20);
    memset(c.block, 0, 64);
    memcpy(c.block, "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq\x80", 57);
    MATHi_SHA1ProcessBlock(&c);
    memset(c.block, 0, 64);
    c.block[62] = 448 >> 8, c.block[63] = 448 & 255;
    MATHi_SHA1ProcessBlock(&c);
    T(!memcmp(c.hash, two, 20));
    T(GetCRC16(0, "123456789", 9) == 0xBB3D && GetCRC16(0xFFFF, "123456789", 9) == 0x4B37);
}

static void numbers(void)
{
    for (int i = 0; i < 20000; i++) {
        kh_s32 n = (kh_s32)(any(65536) << 16 | any(65536)) >> any(20), d = (kh_s32)(any(65536) << 16 | any(65536)) >> any(30);
        if (!d || (d == -1 && n == (kh_s32)0x80000000))
            continue;
        kh_u64 both = Div(n, d);
        T((kh_s32)both == n / d && (kh_s32)(both >> 32) == n % d && Mod(n, d) == n % d);
        kh_u32 x = (kh_u32)n, r = Sqrt(x);
        T((kh_u64)r * r <= x && (kh_u64)(r + 1) * (r + 1) > x);
        kh_u64 whole = _u32_div_f((kh_u32)n, (kh_u32)d);
        T((kh_u32)whole == (kh_u32)n / (kh_u32)d && (kh_u32)(whole >> 32) == (kh_u32)n % (kh_u32)d);
        T(_ll_mul(n, d) == (kh_s64)n * d);
    }
    T(Sqrt(0) == 0 && Sqrt(1) == 1 && Sqrt(0xFFFFFFFFu) == 0xFFFF);
    T(_ffix(_fflt(-1234)) == -1234 && _ffix(_fadd(_fflt(2), _fmul(_fflt(3), _fflt(4)))) == 14);
    T(MSL_Sqrt(144.0) == 12.0 && MSL_Sqrt(2.0) > 1.41421356 && MSL_Sqrt(2.0) < 1.41421357);
}

static void sorting(void)
{
    static int list[3000][3];
    for (int round = 0; round < 60; round++) {
        int n = (int)any(round < 20 ? 6 : 3000), keys = 1 + (int)any(5000), ok = 1;
        long long sum = 0, after = 0;
        for (int i = 0; i < n; i++)
            list[i][0] = (int)any(keys), list[i][1] = i, list[i][2] = list[i][0] * 7 + i, sum += list[i][2];
        func_0200dc4c(list, (kh_u32)n, sizeof list[0], by_key, 0);
        for (int i = 0; i < n; i++) {
            ok &= !i || list[i - 1][0] <= list[i][0];
            ok &= list[i][2] == list[i][0] * 7 + list[i][1]; /* each stays whole */
            after += list[i][2];
        }
        T(ok && sum == after);
    }
}

static void copies(void)
{
    static kh_u8 area[4096] __attribute__((aligned(8))), kept[4096];
    for (int round = 0; round < 2000; round++) {
        int from = (int)any(1000), to = 2048 + (int)any(1000), n = (int)any(900), four = n & ~3;
        for (int i = 0; i < 4096; i++)
            area[i] = kept[i] = (kh_u8)any(256);
        MI_CpuCopy8(area + from, area + to, (kh_u32)n);
        memcpy(kept + to, kept + from, n);
        T(!memcmp(area, kept, sizeof area));
        MI_CpuFill8(area + from, 0x3C, (kh_u32)n);
        memset(kept + from, 0x3C, n);
        T(!memcmp(area, kept, sizeof area));
        MIi_CpuCopy32(area + (to & ~3), area + (from & ~3), (kh_u32)four);
        memcpy(kept + (from & ~3), kept + (to & ~3), four);
        T(!memcmp(area, kept, sizeof area));
        MIi_CpuClear32(0x01020304, area + (to & ~3), (kh_u32)four);
        for (int i = 0; i < four; i++)
            kept[(to & ~3) + i] = (kh_u8)(4 - (i & 3));
        T(!memcmp(area, kept, sizeof area));
    }
}

int main(void)
{
    decompression();
    checksums();
    numbers();
    sorting();
    copies();
    return result();
}
