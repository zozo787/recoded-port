/*
 * The player's own files: see files.h.
 */
#include "files.h"

#include "runtime_native.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The European cartridge, whole: 256 MB, whose SHA-1 the decompilation gives
   (eu/CONTRIBUTING.md). Its CRC-32 is enough to see a damaged file, and quick. */
enum { ROM_SIZE = 0x10000000, PIECE = 1 << 20 };
#define ROM_CRC 0x3bba1498u

static uint32_t table[8][256];

static uint32_t crc_of(uint32_t crc, const unsigned char *p, size_t n) /* n: a multiple of 8 */
{
    for (const unsigned char *end = p + n; p < end; p += 8) {
        crc ^= p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        crc = table[7][crc & 255] ^ table[6][crc >> 8 & 255] ^ table[5][crc >> 16 & 255] ^ table[4][crc >> 24]
            ^ table[3][p[4]] ^ table[2][p[5]] ^ table[1][p[6]] ^ table[0][p[7]];
    }
    return crc;
}

int files_rom_is_original(const char *path)
{
    for (int i = 0; i < 256; i++) {
        uint32_t c = (uint32_t)i;
        for (int bit = 0; bit < 8; bit++)
            c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
        table[0][i] = c;
    }
    for (int i = 0; i < 256; i++)
        for (int k = 1; k < 8; k++)
            table[k][i] = table[k - 1][i] >> 8 ^ table[0][table[k - 1][i] & 255];

    FILE *f = khn_fopen(path, "rb");
    unsigned char *piece = malloc(PIECE);
    uint32_t crc = 0xFFFFFFFFu;
    int right = f && piece;
    for (int at = 0; right && at < ROM_SIZE; at += PIECE) {
        size_t n = fread(piece, 1, PIECE, f);
        right = !ferror(f);
        memset(piece + n, 0xFF, PIECE - n); /* the empty end, which some tools cut off */
        crc = crc_of(crc, piece, PIECE);
    }
    right = right && fgetc(f) == EOF && ~crc == ROM_CRC;
    free(piece);
    if (f)
        fclose(f);
    return right;
}

/* What the game writes at the very beginning of its save. */
static const char mark[] = "KHRECODEKHRECODEKHRECODEKHRECODE";

int files_read_save(const char *path, unsigned char save[SAVE_SIZE])
{
    FILE *f = khn_fopen(path, "rb");
    if (!f)
        return 1;
    size_t n = fread(save, 1, SAVE_SIZE, f); /* some emulators add their own lines after it */
    int failed = ferror(f);
    fclose(f);
    return failed ? 1 : n != SAVE_SIZE || memcmp(save, mark, sizeof mark - 1) ? 2 : 0;
}

static uint32_t turn(uint32_t x, int n)
{
    return x << n | x >> (32 - n);
}

static void sha1(const unsigned char *data, size_t size, unsigned char out[20])
{
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    for (size_t at = 0; at < size + 9; at += 64) { /* a 1, zeros and the length in bits come after the data */
        uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = 0;
            for (size_t k = at + i * 4; k < at + i * 4 + 4; k++)
                w[i] = w[i] << 8 | (k < size ? data[k] : k == size ? 0x80 : 0);
        }
        if (at + 64 >= size + 9)
            w[15] = (uint32_t)size * 8;
        for (int i = 16; i < 80; i++)
            w[i] = turn(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f = i < 20   ? (b & c | ~b & d) + 0x5A827999
                         : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1
                         : i < 60 ? (b & c | b & d | c & d) + 0x8F1BBCDC
                                  : (b ^ c ^ d) + 0xCA62C1D6;
            f += turn(a, 5) + e + w[i];
            e = d, d = c, c = turn(b, 30), b = a, a = f;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
    for (int i = 0; i < 20; i++)
        out[i] = (unsigned char)(h[i / 4] >> (24 - i % 4 * 8));
}

/* The decompilation's VerifySha1Signature and PollCardThreadResult: a copy is a
   signature, the SHA-1 of the data, the data. */
enum { COPIES_AT = 0x20, COPY_SIZE = 0x3c18, DATA_AT = 0x18 };

static int copy_is_good(const unsigned char *copy)
{
    unsigned char digest[20];
    sha1(copy + DATA_AT, SAVE_GAME_SIZE, digest);
    return !memcmp(copy, "\xa3\x93\xf7\xc3", 4) && !memcmp(copy + 4, digest, sizeof digest);
}

int files_judge_game(const unsigned char save[SAVE_SIZE], int game, const unsigned char **data)
{
    static const unsigned char nothing[32];
    const unsigned char *copy = save + COPIES_AT + game * 2 * COPY_SIZE;
    *data = 0;
    if (!memcmp(copy, nothing, sizeof nothing))
        return SAVE_EMPTY;
    int first = copy_is_good(copy), second = copy_is_good(copy + COPY_SIZE);
    if (first || second)
        *data = copy + (first ? 0 : COPY_SIZE) + DATA_AT;
    return first && second ? SAVE_GOOD : *data ? SAVE_ONE_COPY : SAVE_DAMAGED;
}

int files_judge_save(const unsigned char save[SAVE_SIZE])
{
    const unsigned char *data;
    int first = files_judge_game(save, 0, &data), second = files_judge_game(save, 1, &data);
    return first > second ? first : second;
}

int files_write(const char *path, const void *data, size_t size)
{
    char beside[1024];
    if (snprintf(beside, sizeof beside, "%s.new", path) >= (int)sizeof beside)
        return 0;
    FILE *f = khn_fopen(beside, "wb");
    if (!f)
        return 0;
    int written = fwrite(data, 1, size, f) == size;
    written = !fclose(f) && written;
    return khn_put_in_place(beside, written ? path : 0);
}
