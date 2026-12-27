/*
 * Tests of ../src/windows/pad_reports.c: every controller of pads.txt is
 * understood, one that is not in it gets a usable guess, and the reports of
 * Sony's and Nintendo's are read right.
 *
 *   pads_test src/windows/pads.txt
 */
#include "../src/windows/pad_reports.c"

#include "check.h"

FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }

static void the_list(const char *path)
{
    FILE *f = fopen(path, "rb");
    T(f != 0);
    if (!f)
        return;
    static char list[400000], name[64];
    unsigned long size = fread(list, 1, sizeof list, f);
    fclose(f);
    int count = 0;
    for (const char *s = list; s < list + size; s = (const char *)memchr(s, '\n', list + size - s) + 1) {
        if (*s == '#' || *s == '\n' || *s == '\r')
            continue;
        PadMap map;
        int buttons = 0, wrong_number = 0;
        T(pad_map_find(list, size, number_at(s), number_at(s + 5), &map, name, sizeof name) && name[0]);
        for (int i = 0; i < MAP_ITEMS; i++) {
            buttons += map.from[i].kind != 0;
            wrong_number |= map.from[i].kind == 'a' ? map.from[i].number >= RAW_AXES : map.from[i].kind == 'b' ? map.from[i].number >= 64 : 0;
        }
        T(buttons >= 3 && !wrong_number);
        /* At rest nothing is held. */
        RawPad still = {0};
        still.axes = RAW_AXES;
        for (int i = 0; i < PAD_REAL_BUTTONS + 4; i++)
            if (map.from[i].kind == 'a' && !map.from[i].half) /* a trigger rests at one end */
                still.axis[map.from[i].number] = map.from[i].turned ? 1 : -1;
        T(!pad_map_apply(&map, &still).buttons);
        count++;
        if (!memchr(s, '\n', list + size - s))
            break;
    }
    T(count > 500);
    PadMap map;
    T(!pad_map_find(list, size, 0xFFFF, 0xFFFF, &map, name, sizeof name));
    T(pad_map_find(list, size, 0x8000, 0x1002, &map, name, sizeof name) && !strcmp(name, "8BitDo F30"));
    T(pad_map_find(list, size, 0x1A34, 0x0802, &map, name, sizeof name)); /* its triggers share an axis */
    RawPad pulled = {0};
    pulled.axes = RAW_AXES;
    pulled.axis[4] = -1;
    T(pad_map_apply(&map, &pulled).buttons == 1u << 6);
    pulled.axis[4] = 1;
    T(pad_map_apply(&map, &pulled).buttons == 1u << 7);
    char small[5];
    T(pad_map_find(list, size, 0x8000, 0x1002, &map, small, sizeof small) && !strcmp(small, "8Bit"));
}

static void guesses(void)
{
    for (int axes = 0; axes <= RAW_AXES; axes++)
        for (int hat = 0; hat < 2; hat++) {
            PadMap map;
            pad_map_guess(&map, axes, hat);
            RawPad raw = {0};
            raw.axes = axes;
            unsigned seen = 0;
            T(!pad_map_apply(&map, &raw).buttons);
            for (int b = 0; b < 16; b++) {
                raw.buttons = 1ull << b;
                seen |= pad_map_apply(&map, &raw).buttons;
            }
            raw.buttons = 0;
            for (raw.hat = 1; raw.hat < 16; raw.hat *= 2)
                seen |= pad_map_apply(&map, &raw).buttons;
            raw.hat = 0;
            for (int a = 0; a < axes; a++)
                for (raw.axis[a] = -1; raw.axis[a] <= 1; raw.axis[a] += 2)
                    seen |= pad_map_apply(&map, &raw).buttons;
            if (axes >= 2 || hat)
                T(seen == ((1u << PAD_REAL_BUTTONS) - 1 | 15u << PAD_CROSS)); /* every button can be reached */
        }
}

static void sony(void)
{
    static const unsigned models[] = {0x05C4, 0x09CC, 0x0CE6, 0x0DF2};
    for (int m = 0; m < 4; m++) {
        int five = m > 1, at = five ? 2 : 3, keys = at + (five ? 7 : 4);
        unsigned char r[78] = {0};
        PadState s;
        r[0] = five ? 0x31 : 0x11;
        r[at] = r[at + 1] = r[at + 2] = r[at + 3] = 128;
        r[keys] = 8; /* the cross at rest */
        T(pad_sony_report(r, sizeof r, models[m], &s) && !s.buttons && s.x[0] * s.x[0] < 0.001 && s.y[1] * s.y[1] < 0.001);
        r[at] = 255, r[at + 1] = 0;
        T(pad_sony_report(r, sizeof r, models[m], &s) && s.x[0] == 1 && s.y[0] == 1);
        unsigned all = 0;
        for (int b = 4; b < 16; b++) {
            r[keys] = (unsigned char)(8 | (1 << b & 0xF0)), r[keys + 1] = (unsigned char)(1 << b >> 8);
            pad_sony_report(r, sizeof r, models[m], &s);
            T(s.buttons && !(s.buttons & s.buttons - 1) && !(all & s.buttons)); /* one, and another each time */
            all |= s.buttons;
        }
        T(all == (1u << PAD_REAL_BUTTONS) - 1);
        r[keys + 1] = 0;
        for (int way = 0; way < 8; way++) {
            r[keys] = (unsigned char)way;
            pad_sony_report(r, sizeof r, models[m], &s);
            unsigned cross = s.buttons >> PAD_CROSS;
            T(cross && (way & 1 ? cross & cross - 1 : !(cross & cross - 1)));
        }
        T(!pad_sony_report(r, 10, models[m], &s));
        r[0] = 1;
        T(!pad_sony_report(r, sizeof r, models[m], &s));
    }
}

static void nintendo(void)
{
    unsigned char r[64] = {0x30};
    PadState s;
    T(pad_nintendo_report(r, sizeof r, &s) && !s.buttons && !s.x[0] && !s.y[1]);
    unsigned all = 0;
    for (int b = 0; b < 24; b++) {
        r[3] = r[4] = r[5] = 0;
        r[3 + b / 8] = (unsigned char)(1 << b % 8);
        pad_nintendo_report(r, sizeof r, &s);
        T(!(s.buttons & s.buttons - 1) && !(all & s.buttons));
        all |= s.buttons;
    }
    T(all == ((1u << PAD_REAL_BUTTONS) - 1 | 15u << PAD_CROSS));
    r[5] = 0;
    r[6] = 0x00, r[7] = 0x08, r[8] = 0x80; /* 2048 and 2048: the middle */
    T(pad_nintendo_report(r, sizeof r, &s) && !s.x[0] && !s.y[0]);
    r[6] = 0xFF, r[7] = 0xFF, r[8] = 0xFF;
    T(pad_nintendo_report(r, sizeof r, &s) && s.x[0] == 1 && s.y[0] == 1);
    T(!pad_nintendo_report(r, 8, &s));
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    the_list(argv[1]);
    guesses();
    sony();
    nintendo();
    return result();
}
