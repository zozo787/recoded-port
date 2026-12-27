/*
 * Tests of the player's files (../src/files.c): which file is a save of the
 * game, and what is left when one cannot be written.
 *
 *   files_test PATH [ROM [SAVE...]]    (the beginning of names of files it may write)
 *
 * With the original ROM, also whether it is known, and one byte changed seen;
 * with saves the game has made, that they are found good.
 */
#include "check.h"
#include "files.h"
#include "runtime_native.h"

FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }

int khn_put_in_place(const char *from, const char *to)
{
    if (to) {
        remove(to); /* Windows's rename does not replace */
        if (!rename(from, to))
            return 1;
    }
    remove(from);
    return 0;
}

static unsigned char save[SAVE_SIZE + 200], got[SAVE_SIZE];

static int is(const char *path, size_t size)
{
    FILE *f = fopen(path, "wb");
    fwrite(save, 1, size, f);
    fclose(f);
    return files_read_save(path, got);
}

/* The game's own SHA-1 of data that follow a rule, known from another program. */
static const unsigned char known[20] = {0x62, 0xca, 0xab, 0xa7, 0x0e, 0x09, 0x5b, 0xf7, 0xb8, 0x31,
                                        0x8b, 0x56, 0x58, 0xf2, 0x69, 0xc5, 0xf1, 0xa3, 0x90, 0xfd};
enum { COPY = 0x3c18 };

static void put_game(int game, int copy) /* a good one */
{
    unsigned char *at = save + 0x20 + (game * 2 + copy) * COPY;
    memcpy(at, "\xa3\x93\xf7\xc3", 4);
    memcpy(at + 4, known, 20);
    for (int i = 0; i < 0x3760; i++)
        at[0x18 + i] = (unsigned char)(i * 7 + (i >> 8));
}

static void judge(void)
{
    memset(save, 0, SAVE_SIZE);
    T(files_judge_save(save) == SAVE_EMPTY);
    for (int game = 0; game < 2; game++) {
        for (int with_other = 0; with_other < 2; with_other++) {
            memset(save, 0, SAVE_SIZE);
            put_game(game, 0);
            T(files_judge_save(save) == SAVE_ONE_COPY);
            put_game(game, 1);
            T(files_judge_save(save) == SAVE_GOOD);
            if (with_other)
                put_game(!game, 0), put_game(!game, 1);
            T(files_judge_save(save) == SAVE_GOOD);
            for (int i = 0; i < 200; i++) { /* any bit of what counts */
                int at = i < 24 ? i : any(0x18 + 0x3760), bit = 1 << any(8), copy = any(2);
                unsigned char *first = save + 0x20 + (game * 2 + copy) * COPY, *second = save + 0x20 + (game * 2 + !copy) * COPY;
                first[at] ^= bit;
                T(files_judge_save(save) == SAVE_ONE_COPY);
                second[at] ^= bit;
                T(files_judge_save(save) == SAVE_DAMAGED);
                first[at] ^= bit;
                T(files_judge_save(save) == SAVE_ONE_COPY);
                second[at] ^= bit;
            }
            T(files_judge_save(save) == SAVE_GOOD);
        }
    }
}

static void copy(const char *from, const char *to, long size, long changed)
{
    static unsigned char piece[1 << 20];
    FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
    for (long at = 0; at < size; at += sizeof piece) {
        size_t n = fread(piece, 1, size - at < (long)sizeof piece ? size - at : sizeof piece, in);
        if (changed >= at && changed < at + (long)n)
            piece[changed - at] ^= 1;
        fwrite(piece, 1, n, out);
    }
    fclose(in);
    fclose(out);
}

int main(int count, char **words)
{
    char path[900], other[900], none[1000];
    snprintf(path, sizeof path, "%s.sav", words[1]);
    snprintf(other, sizeof other, "%s-2.sav", words[1]);
    snprintf(none, sizeof none, "%s-none/there.sav", words[1]);

    for (int i = 0; i < (int)sizeof save; i++)
        save[i] = i < 32 ? "KHRECODE"[i % 8] : any(256);
    T(is(path, SAVE_SIZE) == 0 && !memcmp(save, got, SAVE_SIZE));
    T(is(path, SAVE_SIZE + 122) == 0 && !memcmp(save, got, SAVE_SIZE)); /* what DeSmuME adds */
    T(is(path, SAVE_SIZE - 1) == 2);
    T(is(path, 0) == 2);
    T(files_read_save(none, got) == 1);
    for (int i = 0; i < 32; i++) {
        save[i] ^= 1;
        T(is(path, SAVE_SIZE) == 2);
        save[i] ^= 1;
    }

    T(is(path, SAVE_SIZE) == 0);
    remove(other);
    T(files_write(other, save, SAVE_SIZE) && files_read_save(other, got) == 0 && !memcmp(save, got, SAVE_SIZE));
    save[5000] ^= 1; /* over another one */
    T(files_write(other, save, SAVE_SIZE) && files_read_save(other, got) == 0 && !memcmp(save, got, SAVE_SIZE));
    snprintf(none, sizeof none, "%s.new", other);
    T(!fopen(none, "rb")); /* nothing left beside it */
    snprintf(none, sizeof none, "%s-none/there.sav", words[1]);
    T(!files_write(none, save, SAVE_SIZE));

    judge();

    T(!files_rom_is_original(none));
    T(!files_rom_is_original(path));
    if (count > 2) {
        T(files_rom_is_original(words[2]));
        copy(words[2], other, 0xe364e88, -1); /* without its empty end */
        T(files_rom_is_original(other));
        copy(words[2], other, 0xe364e88, 0x9000001);
        T(!files_rom_is_original(other));
        copy(words[2], other, 0x8000000, -1); /* half of it */
        T(!files_rom_is_original(other));
    }
    for (int i = 3; i < count; i++) {
        int good = !files_read_save(words[i], got) && files_judge_save(got) <= SAVE_GOOD;
        if (!good)
            printf("%s\n", words[i]);
        T(good);
    }
    remove(path);
    remove(other);
    return result();
}
