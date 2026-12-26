/*
 * kh_ds_space, the placeholder hook, tracing, and the few C library routines
 * Clang emits calls to (memcpy, memmove, memset for structure copies and
 * clears). The game's own MSL provides everything else it calls.
 */
#include "host.h"

/* Aligned on 16 MB: the game packs main RAM addresses into 24-bit file IDs,
   ((address + 0x8000) & 0xFFFFFC) << 7, and unpacks them by adding 0x01FF8000.
   With this alignment a host pointer into kh_ds_space packs to the same bits
   as its DS address, so only the two unpacking routines need a host form. */
unsigned char kh_ds_space[KH_DS_SIZE] __attribute__((aligned(0x1000000)));

/* KH_TRACE=boot,irq,thread,pxi,dma,rom,overlay (or "all"). */
static int trace_read;

/* Read KH_TRACE again (checkpoint.c). */
void kh_trace_reset(void)
{
    trace_read = 0;
}

int kh_trace(const char *what)
{
    static const char *spec;
    if (!trace_read) {
        spec = kh_getenv("KH_TRACE");
        trace_read = 1;
    }
    if (!spec)
        return 0;
    for (const char *p = spec; *p;) {
        const char *a = what, *b = p;
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if ((!*a && (*b == ',' || !*b)) || (p[0] == 'a' && p[1] == 'l' && p[2] == 'l'))
            return 1;
        while (*p && *p != ',')
            p++;
        if (*p == ',')
            p++;
    }
    return 0;
}

int kh_placeholder(const char *name)
{
    kh_log("kh_eu: placeholder called: %s\n", name);
    if (!kh_env_flag("KH_KEEP_GOING"))
        kh_fatal("stopped at a placeholder (KH_KEEP_GOING=1 continues past it)");
    return 0;
}

void *kh_memcpy(void *dst, const void *src, kh_u32 n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (!(((unsigned long)d | (unsigned long)s | n) & 3)) {
        for (; n; n -= 4, d += 4, s += 4)
            *(kh_u32 *)d = *(const kh_u32 *)s;
        return dst;
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

void *kh_memset(void *dst, int c, kh_u32 n)
{
    unsigned char *d = dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
}

void *memcpy(void *dst, const void *src, unsigned n) { return kh_memcpy(dst, src, n); }
void *memset(void *dst, int c, unsigned n) { return kh_memset(dst, c, n); }

void *memmove(void *dst, const void *src, unsigned n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s || d >= s + n)
        return kh_memcpy(dst, src, n);
    while (n--)
        d[n] = s[n];
    return dst;
}
