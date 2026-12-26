/*
 * MATHi_SHA1ProcessBlock: the SDK's hand-written ARM SHA-1 compression
 * function, which the save data's check goes through. Written from the
 * standard (FIPS 180-4, 6.1). The context holds the five words of the hash,
 * then the 64-byte block; the callers keep the count after it.
 */
#include "host.h"

typedef struct {
    kh_u32 hash[5];
    kh_u8 block[64];
} Sha1Context;

static kh_u32 rotl(kh_u32 x, int n)
{
    return x << n | x >> (32 - n);
}

void MATHi_SHA1ProcessBlock(Sha1Context *ctx)
{
    kh_u32 w[80];
    for (int t = 0; t < 16; t++) {
        const kh_u8 *p = ctx->block + 4 * t;
        w[t] = (kh_u32)p[0] << 24 | (kh_u32)p[1] << 16 | (kh_u32)p[2] << 8 | p[3];
    }
    for (int t = 16; t < 80; t++)
        w[t] = rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);

    kh_u32 a = ctx->hash[0], b = ctx->hash[1], c = ctx->hash[2], d = ctx->hash[3], e = ctx->hash[4];
    for (int t = 0; t < 80; t++) {
        kh_u32 f, k;
        if (t < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (t < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (t < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        kh_u32 next = rotl(a, 5) + f + e + k + w[t];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = next;
    }
    ctx->hash[0] += a;
    ctx->hash[1] += b;
    ctx->hash[2] += c;
    ctx->hash[3] += d;
    ctx->hash[4] += e;
}
