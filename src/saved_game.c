/*
 * What a save holds: see saved_game.h.
 *
 * The ROM may be damaged: nothing here trusts a number it reads in it.
 */
#include "saved_game.h"

#include "files.h"
#include "runtime_native.h"
#include "words.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *at;
    uint32_t size;
} Bytes;

enum { MOST = 1 << 20 }; /* more than any of these files */

static uint32_t number(Bytes b, uint32_t at, int bytes)
{
    uint32_t value = 0;
    if (at > b.size || b.size - at < (uint32_t)bytes)
        return 0;
    for (int i = 0; i < bytes; i++)
        value |= (uint32_t)b.at[at + i] << (8 * i);
    return value;
}

/* --- Files in the ROM ---------------------------------------------------------- */

static Bytes read_part(FILE *rom, uint32_t from, uint32_t size)
{
    Bytes b = {0, 0};
    if (from > 0x10000000 || size == 0 || size > MOST || !(b.at = malloc(size)))
        return b;
    if (!fseek(rom, (long)from, SEEK_SET) && fread(b.at, 1, size, rom) == size)
        b.size = size;
    return b;
}

/* The console's cartridge file system: directories with their files' names, and
   where each file is, by its number. */
static Bytes read_file(FILE *rom, const char *path)
{
    Bytes header = read_part(rom, 0, 0x200), names = read_part(rom, number(header, 0x40, 4), number(header, 0x44, 4)), none = {0, 0};
    uint32_t places = number(header, 0x48, 4), folder = 0;
    int file = -1;
    while (*path) {
        uint32_t length = (uint32_t)strcspn(path, "/"), at = number(names, folder * 8, 4), id = number(names, folder * 8 + 4, 2), found = 0;
        for (uint32_t kind; !found && (kind = number(names, at, 1)); at += 1 + (kind & 127) + (kind >> 7) * 2) {
            uint32_t here = kind & 127;
            found = here == length && at + 1 + here <= names.size && !memcmp(names.at + at + 1, path, length) && (kind >> 7) == (path[length] == '/');
            if (found && kind >> 7)
                folder = number(names, at + 1 + here, 2) & 0xFFF;
            else if (found)
                file = (int)id;
            else if (!(kind >> 7))
                id++;
        }
        if (!found)
            break;
        path += length + (path[length] == '/');
    }
    free(header.at);
    free(names.at);
    if (*path || file < 0)
        return none;
    Bytes place = read_part(rom, places + (uint32_t)file * 8, 8);
    uint32_t from = number(place, 0, 4), to = number(place, 4, 4);
    free(place.at);
    return to > from ? read_part(rom, from, to - from) : none;
}

/* LZ77 with lengths of three sizes, kind 0x11 of the console's; in is freed. */
static Bytes unpack(Bytes in)
{
    Bytes out = {0, 0};
    uint32_t size = number(in, 1, 3), at = 4, flags = 0;
    if (number(in, 0, 1) == 0x11 && size && size <= MOST && (out.at = malloc(size)))
        for (int left = 0; out.size < size && at < in.size; left--) {
            if (!left) {
                flags = number(in, at++, 1);
                left = 8;
            }
            if (flags & 1 << (left - 1)) {
                uint32_t a = number(in, at, 1), b = number(in, at + 1, 1), c = number(in, at + 2, 1), d = number(in, at + 3, 1), length, back;
                if (a >> 4 == 0)
                    length = (a << 4 | b >> 4) + 0x11, back = (b & 15) << 8 | c, at += 3;
                else if (a >> 4 == 1)
                    length = ((a & 15) << 12 | b << 4 | c >> 4) + 0x111, back = (c & 15) << 8 | d, at += 4;
                else
                    length = (a >> 4) + 1, back = (a & 15) << 8 | b, at += 2;
                if (back++ >= out.size)
                    break;
                for (; length && out.size < size; length--, out.size++)
                    out.at[out.size] = out.at[out.size - back];
            } else {
                out.at[out.size++] = (unsigned char)number(in, at++, 1);
            }
        }
    free(in.at);
    if (out.size != size)
        out.size = 0;
    return out;
}

/* One part of a .p2 file, itself packed or not; in is freed. */
static Bytes part_of(Bytes in, uint32_t which)
{
    Bytes out = {0, 0};
    uint32_t count = number(in, 2, 2) & 0x1FF, size = number(in, 16 + (count + 1) / 2 * 4 + which * 4, 4);
    uint32_t from = number(in, 12, 4) + number(in, 16 + which * 2, 2) * 512, bytes = size & 0x7FFFFFFF;
    if (which < count && from < in.size && bytes && bytes <= in.size - from && (out.at = malloc(bytes))) {
        memcpy(out.at, in.at + from, bytes);
        out.size = bytes;
    }
    free(in.at);
    return size >> 31 ? unpack(out) : out;
}

/* --- What is kept of them ---------------------------------------------------------- */

static Bytes names, chips, matrix;
static int in_language;

void saved_games_name(const char *rom, int its_language)
{
    static char last[800];
    char path[32];
    if (!strcmp(last, rom) && in_language == its_language)
        return;
    snprintf(last, sizeof last, "%s", rom);
    in_language = its_language;
    free(names.at), free(chips.at), free(matrix.at);
    names = chips = matrix = (Bytes){0, 0};
    FILE *f = *rom ? khn_fopen(rom, "rb") : 0;
    if (!f)
        return;
    snprintf(path, sizeof path, "db/%s.p2", language_codes[its_language]);
    names = part_of(read_file(f, path), 2);
    chips = part_of(read_file(f, "db/db.p2"), 0);
    matrix = unpack(read_file(f, "ui/smx_map.z"));
    fclose(f);
}

/* A name of the table of places, in UTF-8: GetGridTableValue. Ten numbers, where
   the areas of each world begin among the names, then the names. */
static void add_name(int which, char *out, size_t size)
{
    uint32_t at = 40, letter;
    size_t n = strlen(out);
    for (; which > 0 && at < names.size; at += 2)
        which -= !number(names, at, 2);
    for (; which == 0 && (letter = number(names, at, 2)) && n + 4 < size; at += 2) {
        if (letter < 0x80) {
            out[n++] = (char)letter;
        } else if (letter < 0x800) {
            out[n++] = (char)(0xC0 | letter >> 6);
            out[n++] = (char)(0x80 | (letter & 63));
        } else {
            out[n++] = (char)(0xE0 | letter >> 12);
            out[n++] = (char)(0x80 | (letter >> 6 & 63));
            out[n++] = (char)(0x80 | (letter & 63));
        }
    }
    out[n] = 0;
}

/* FormatSaveLocationLabel */
static void say_place(int world, int area, char *out, size_t size)
{
    if (!names.size || world < 0 || world > 9 || area < 0)
        return;
    if (!(world == 0 && area >= 1 && area <= 3) && !(world == 2 && area >= 10 && area <= 12 && in_language >= ITALIAN)) {
        add_name(world, out, size);
        strncat(out, in_language == FRENCH ? " : " : ": ", size - strlen(out) - 1);
    }
    add_name((int)number(names, (uint32_t)world * 4, 4) + area, out, size);
}

/* ReadPackedBitField, for a field that is in one word: the first bit is the highest. */
static unsigned bits(Bytes data, uint32_t from, int width)
{
    return number(data, from / 32 * 4, 4) >> (32 - from % 32 - width) & ((1u << width) - 1);
}

/* ComputePlayerStats: the level is what the chips in the stat matrix add to it.
   The save has a chip, or none, for each place of the matrix that takes one. */
static int level_of(Bytes data)
{
    uint32_t doubled = number(data, 0x2c60, 2), place = 0x2c6d, count = number(matrix, 4, 2);
    unsigned level = 0;
    if (!count || !chips.size)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t cell = 8 + i * 20, kind = number(matrix, cell + 2, 1);
        if (kind == 3 || (kind >= 6 && kind != 0xFF))
            continue;
        int chip = (signed char)number(data, place++, 1);
        if (chip < 0 || (kind != 1 && kind != 2))
            continue;
        uint32_t record = (uint32_t)(chip + 0x90) * 0x48;
        if (number(chips, record + 0x20, 4) >> 31) /* the others change something else */
            level += number(chips, record + 0x1a, 1) << (kind == 1 && doubled >> (number(matrix, cell + 6, 2) & 15) & 1);
    }
    if (level > 98)
        level = 98;
    if (number(data, 0x28d4, 1) == 6) { /* ScaleStatsByPercent: Riku's data take from it */
        unsigned stage = bits(data, 0x1a00, 2);
        if (stage != 3)
            level = level * bits(data, stage * 0xf00 + 0x3700, 16) / 100;
    }
    return (int)level + 1;
}

void saved_game_look(const unsigned char *save, int game, SavedGame *out)
{
    const unsigned char *found;
    memset(out, 0, sizeof *out);
    out->is = files_judge_game(save, game, &found);
    if (!found)
        return;
    Bytes data = {(unsigned char *)found, SAVE_GAME_SIZE};
    say_place((signed char)number(data, 0x28d4, 1), (signed char)number(data, 0x28d5, 1), out->place, sizeof out->place);
    out->level = level_of(data);
    out->seconds = number(data, 0x28c8, 4);
    out->munny = number(data, 0x28d0, 4);
    out->difficulty = (int)number(data, 0x2c62, 1) & 3;
    out->finished = (int)bits(data, 0xbea, 1);
}
