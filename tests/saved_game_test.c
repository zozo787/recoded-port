/*
 * Tests of what is said of a saved game (../src/saved_game.c), with a small ROM
 * made here: it has the three files that are read, with names of our own.
 * Then the same ROM damaged at random: any answer is right, but there is one.
 *
 *   saved_game_test ROM     (a file it may write)
 */
#include "check.h"
#include "files.h"
#include "runtime_native.h"
#include "saved_game.h"
#include "words.h"

enum { COPY = 0x3c18, ROM = 0xC000 };
static unsigned char rom[ROM], save[SAVE_SIZE];
static const char *path;

FILE *khn_fopen(const char *name, const char *mode) { return fopen(name, mode); }
int khn_put_in_place(const char *from, const char *to) { return 0; }

static void put(unsigned char *at, unsigned value, int bytes)
{
    for (int i = 0; i < bytes; i++)
        at[i] = (unsigned char)(value >> 8 * i);
}

/* Packed: letters as they are, and what is the same as just before by its length. */
static unsigned pack(unsigned char *to, const unsigned char *from, unsigned size)
{
    unsigned at = 4, flags = 0, n = 0;
    put(to, 0x11 | size << 8, 4);
    for (unsigned i = 0; i < size; n++) {
        if (n % 8 == 0)
            to[flags = at++] = 0;
        unsigned same = 0;
        while (i && i + same < size && same < 5000 && from[i + same] == from[i - 1])
            same++;
        if (same < 3) {
            to[at++] = from[i++];
            continue;
        }
        to[flags] |= 0x80 >> n % 8;
        if (same <= 16)
            to[at++] = (unsigned char)((same - 1) << 4), to[at++] = 0;
        else if (same <= 0x110)
            to[at++] = (unsigned char)((same - 0x11) >> 4), to[at++] = (unsigned char)((same - 0x11) << 4), to[at++] = 0;
        else
            put(to + at, 0x10 | (same - 0x111) >> 12, 1), to[at + 1] = (unsigned char)((same - 0x111) >> 4),
                to[at + 2] = (unsigned char)((same - 0x111) << 4), to[at + 3] = 0, at += 4;
        i += same;
    }
    return at;
}

static unsigned add_file(int number, unsigned at, unsigned size)
{
    put(rom + 0x800 + number * 8, at, 4);
    put(rom + 0x804 + number * 8, at + size, 4);
    return at + size;
}

/* A .p2 file with count parts, the last one being this, packed. */
static unsigned add_parts(int number, unsigned at, int count, const unsigned char *part, unsigned size)
{
    unsigned char *p = rom + at;
    unsigned packed = pack(p + 0x200, part, size);
    put(p, 'P' | '2' << 8, 2);
    put(p + 2, count, 2);
    put(p + 12, 0x200, 4);
    put(p + 16 + (count + 1) / 2 * 4 + (count - 1) * 4, packed | 0x80000000u, 4);
    return add_file(number, at, 0x200 + packed);
}

static void make_rom(void)
{
    static const unsigned char folders[] = {
        24, 0, 0, 0, 0, 0, 3, 0, 33, 0, 0, 0, 0, 0, 0, 0xF0, 56, 0, 0, 0, 3, 0, 0, 0xF0,
        0x82, 'd', 'b', 1, 0xF0, 0x82, 'u', 'i', 2, 0xF0, 0};
    static unsigned char work[0x9000];
    unsigned at;
    memset(rom, 0, sizeof rom);
    put(rom + 0x40, 0x400, 4), put(rom + 0x44, 0x200, 4), put(rom + 0x48, 0x800, 4);
    memcpy(rom + 0x400, folders, sizeof folders);
    put(rom + 0x408, 64, 4), put(rom + 0x410, 96, 4);
    memcpy(rom + 0x400 + 64, "\5fr.p2\5en.p2\5db.p2", 19);
    memcpy(rom + 0x400 + 96, "\11smx_map.z", 11);

    memset(work, 0, 0x400); /* ten numbers, then the names: the worlds "W0" to "W9", the areas "é0"... */
    for (int i = 0; i < 10; i++)
        put(work + i * 4, 10 + i * 5, 4);
    for (int i = 0; i < 60; i++)
        put(work + 40 + i * 8, i < 10 ? 'W' : 0xE9, 2), put(work + 42 + i * 8, i < 10 ? '0' + i : 'A' + i - 10, 2);
    for (int i = 0, to = 40; i < 60; i++, to += 6)
        memmove(work + to, work + 40 + i * 8, 6);
    at = add_parts(0, 0x1000, 3, work, 40 + 60 * 6);
    at = add_parts(1, (at + 511) / 512 * 512, 3, work, 40 + 60 * 6);

    memset(work, 0, sizeof work); /* the chips: 0x90 adds a level, 0x91 three, 0x92 something else */
    for (int i = 0; i < 0x200; i++)
        put(work + i * 0x48 + 0x20, 0xFFFFFFFF, 4);
    work[0x90 * 0x48 + 0x1a] = 1;
    work[0x91 * 0x48 + 0x1a] = 3;
    work[0x92 * 0x48 + 0x1a] = 9;
    put(work + 0x92 * 0x48 + 0x20, 2, 4);
    at = add_parts(2, (at + 511) / 512 * 512, 1, work, sizeof work);

    memset(work, 0, 0x400); /* the matrix: places of the kinds 1 (which has a group), 2, 3 (takes nothing) and 5 */
    put(work + 4, 40, 2);
    for (int i = 0; i < 40; i++)
        work[8 + i * 20 + 2] = "\1\2\3\5"[i % 4], put(work + 8 + i * 20 + 6, i / 4, 2);
    at = (at + 511) / 512 * 512;
    add_file(3, at, pack(rom + at, work, 8 + 40 * 20));
}

static void write_rom(void)
{
    FILE *f = fopen(path, "wb");
    fwrite(rom, 1, sizeof rom, f);
    fclose(f);
    saved_games_name("", FRENCH); /* the last ones are forgotten */
}

int main(int count, char **words)
{
    path = words[1];
    unsigned char *game = save + 0x20 + 2 * COPY, *data = game + 0x18;
    SavedGame is;
    memcpy(save, "KHRECODEKHRECODEKHRECODEKHRECODE", 32);
    memcpy(game, "\xa3\x93\xf7\xc3", 4);
    memset(data + 0x2c6d, 0xFF, 200);
    data[0x28d4] = 4, data[0x28d5] = 2, data[0x2c62] = 2;
    put(data + 0x28c8, 8524, 4), put(data + 0x28d0, 7232, 4);
    put(data + 0xbea / 32 * 4, 1u << (31 - 0xbea % 32), 4);
    /* places for chips: three for each four of the matrix */
    data[0x2c6d + 0] = 0; /* kind 1, group 0 */
    data[0x2c6d + 1] = 1; /* kind 2 */
    data[0x2c6d + 2] = 1; /* kind 5: for nothing */
    data[0x2c6d + 3] = 0; /* kind 1, group 1: doubled */
    data[0x2c6d + 4] = 2; /* changes something else */
    put(data + 0x2c60, 2, 2);

    make_rom();
    write_rom();
    saved_game_look(save, 0, &is);
    T(is.is == SAVE_EMPTY && !*is.place);
    saved_game_look(save, 1, &is);
    T(is.is == SAVE_DAMAGED && !is.seconds); /* its SHA-1 is not there yet */
    static const unsigned char digest[20] = {0x98, 0xb9, 0x6b, 0xea, 0x0d, 0x79, 0xc5, 0x9c, 0x26, 0x78,
                                             0x42, 0x60, 0xb1, 0xb5, 0x10, 0xcf, 0x6d, 0xeb, 0x79, 0xc1};
    memcpy(game + 4, digest, 20);
    saved_game_look(save, 1, &is);
    T(is.is == SAVE_ONE_COPY && !*is.place && !is.level);
    T(is.seconds == 8524 && is.munny == 7232 && is.difficulty == 2 && is.finished);
    memcpy(game + COPY, game, COPY);
    game[100] ^= 1; /* the second copy is read */
    saved_games_name(path, FRENCH);
    saved_game_look(save, 1, &is);
    T(is.is == SAVE_ONE_COPY && !strcmp(is.place, "W4 : éW"));
    T(is.level == 1 + 1 + 3 + 2);
    game[100] ^= 1;
    saved_games_name(path, ENGLISH);
    saved_game_look(save, 1, &is);
    T(is.is == SAVE_GOOD && !strcmp(is.place, "W4: éW") && is.level == 7);
    saved_games_name(path, GERMAN); /* not in this ROM */
    saved_game_look(save, 1, &is);
    T(!*is.place && is.level == 7);
    saved_games_name(words[0], FRENCH); /* not a ROM at all */
    saved_game_look(save, 1, &is);
    T(!*is.place && !is.level && is.seconds == 8524);

    for (int turn = 0; turn < 1500; turn++) {
        make_rom();
        int where = turn % 3; /* anywhere, among the places of the files, in what is packed */
        for (int i = any(12) + 1; i; i--)
            rom[where == 0 ? any(ROM) : where == 1 ? 0x40 + any(0x7E0) : 0x1000 + any(0x1200)] = (unsigned char)any(256);
        write_rom();
        saved_games_name(path, FRENCH);
        saved_game_look(save, 1, &is);
        T(is.level >= 0 && is.level <= 99 && strlen(is.place) < sizeof is.place);
    }
    remove(path);
    return result();
}
