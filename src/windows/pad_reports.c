/*
 * What controllers send, turned into what controls.c takes. Most describe
 * themselves: their buttons and axes have numbers, and a list (pads.txt) says
 * which is which for each model. Some of Sony's and Nintendo's also send
 * reports they do not describe.
 */
#include "pad_reports.h"

#include <stdlib.h>
#include <string.h>

static const char *const items[MAP_ITEMS] = {"a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
                                             "start", "back", "leftstick", "rightstick", "dpup", "dpdown", "dpleft", "dpright",
                                             "leftx", "lefty", "rightx", "righty"};
enum { AXES_FROM = PAD_REAL_BUTTONS + 4 };

/* "dpup:h0.1", "leftx:a0", "lefttrigger:+a2", "righty:a3~" */
static void take_item(PadMap *map, const char *s, unsigned length)
{
    const char *colon = memchr(s, ':', length), *end = s + length;
    if (!colon)
        return;
    for (int i = 0; i < MAP_ITEMS; i++) {
        if (strlen(items[i]) != (unsigned long)(colon - s) || memcmp(items[i], s, (unsigned long)(colon - s)))
            continue;
        const char *p = colon + 1;
        int half = p < end && *p == '+' ? 1 : p < end && *p == '-' ? -1 : 0;
        p += half != 0;
        if (p >= end || !strchr("abh", *p))
            return;
        map->from[i].kind = *p;
        map->from[i].half = (signed char)half;
        const char *dot = *p == 'h' ? memchr(p, '.', (unsigned long)(end - p)) : 0;
        map->from[i].number = (signed char)atoi(dot ? dot + 1 : p + 1);
        map->from[i].turned = end[-1] == '~';
    }
}

/* SDL writes a number's low byte first. */
static unsigned number_at(const char *s)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int c = s[i], digit = c >= '0' && c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
        v = v << 4 | ((unsigned)digit & 15);
    }
    return v >> 8 | (v & 255) << 8;
}

int pad_map_find(const char *list, unsigned long size, unsigned maker, unsigned model, PadMap *map, char *name, unsigned room)
{
    for (const char *s = list, *end = list + size, *next; s < end; s = next) {
        const char *stop = memchr(s, '\n', (unsigned long)(end - s));
        stop = stop ? stop : end;
        next = stop + 1;
        if (stop - s < 12 || *s == '#' || number_at(s) != maker || number_at(s + 5) != model)
            continue;
        memset(map, 0, sizeof *map);
        s += 10;
        for (int field = 0; s < stop; field++) {
            const char *comma = memchr(s, ',', (unsigned long)(stop - s));
            comma = comma ? comma : stop;
            unsigned length = (unsigned)(comma - s);
            if (field) {
                take_item(map, s, length);
            } else if (room) {
                length = length < room ? length : room - 1;
                memcpy(name, s, length);
                name[length] = 0;
            }
            s = comma + 1;
        }
        /* Both triggers on one axis: when the list says it of one only, the other has the other half. */
        __typeof__(map->from[0]) *l = &map->from[6], *r = &map->from[7];
        if (l->kind == 'a' && r->kind == 'a' && l->number == r->number) {
            l->half = l->half ? l->half : (signed char)-r->half;
            r->half = r->half ? r->half : (signed char)-l->half;
        }
        return 1;
    }
    return 0;
}

/* One nobody described: the order most of them have. The player can set each
   button in the choice of keys. */
void pad_map_guess(PadMap *map, int axes, int has_hat)
{
    static const signed char order[PAD_REAL_BUTTONS] = {1, 2, 0, 3, 4, 5, 6, 7, 9, 8, 10, 11};
    memset(map, 0, sizeof *map);
    for (int i = 0; i < PAD_REAL_BUTTONS; i++) {
        map->from[i].kind = 'b';
        map->from[i].number = order[i];
    }
    static const signed char ways[4] = {1, 4, 8, 2};
    for (int i = 0; i < 4; i++) {
        map->from[PAD_REAL_BUTTONS + i].kind = has_hat ? 'h' : axes < 4 ? 'a' : 'b';
        map->from[PAD_REAL_BUTTONS + i].number = has_hat ? ways[i] : axes < 4 ? i < 2 : (signed char)(12 + i);
        map->from[PAD_REAL_BUTTONS + i].half = has_hat || axes >= 4 ? 0 : i & 1 ? 1 : -1;
    }
    for (int i = 0; i < 4 && i < axes; i++) {
        map->from[AXES_FROM + i].kind = 'a';
        map->from[AXES_FROM + i].number = (signed char)(i == 3 && axes >= 6 ? 5 : i); /* Rx and Ry are then the triggers */
    }
}

/* What an item has: 0 or 1 for a button, -1 to 1 for an axis. */
static double value_of(const PadMap *map, int item, const RawPad *raw)
{
    int n = map->from[item].number;
    double v;
    switch (map->from[item].kind) {
    case 'b': return n >= 0 && n < 64 && raw->buttons >> n & 1;
    case 'h': return (raw->hat & n) != 0;
    case 'a':
        if (n < 0 || n >= raw->axes)
            return 0;
        v = raw->axis[n];
        return map->from[item].turned ? -v : v;
    }
    return 0;
}

PadState pad_map_apply(const PadMap *map, const RawPad *raw)
{
    PadState out = {0};
    for (int i = 0; i < AXES_FROM; i++) {
        double v = value_of(map, i, raw);
        int half = map->from[i].half, on = v > 0.5;
        if (map->from[i].kind == 'a') /* a trigger goes from -1, or from the middle when it has half an axis */
            on = half ? v * half > 0.5 : raw->axes > map->from[i].number && v > -0.4;
        if (on)
            out.buttons |= 1u << (i < PAD_REAL_BUTTONS ? i : PAD_CROSS + i - PAD_REAL_BUTTONS);
    }
    for (int s = 0; s < 2; s++) {
        out.x[s] = value_of(map, AXES_FROM + 2 * s, raw);
        out.y[s] = -value_of(map, AXES_FROM + 2 * s + 1, raw); /* they count down */
    }
    return out;
}

/* --- Sony's by Bluetooth ------------------------------------------------------ */

enum { BOTTOM, RIGHT_ONE, LEFT_ONE, TOP, L1, R1, L2, R2, MENU, OPTIONS, L3, R3 }; /* controls_pad's order */
static const unsigned char hats[8] = {1, 1 | 8, 8, 8 | 2, 2, 2 | 4, 4, 4 | 1}; /* clockwise from up, in PAD_CROSS's order */

static double of_byte(int v) { return (v - 127.5) / 127.5; }

/* A DualShock 4 or a DualSense by Bluetooth first sends the short report it
   describes, then, once another program has spoken to it, this long one. */
int pad_sony_report(const unsigned char *report, unsigned size, unsigned model, PadState *out)
{
    int is_five = model == 0x0CE6 || model == 0x0DF2;
    if (size < 16 || report[0] != (is_five ? 0x31 : 0x11))
        return 0;
    const unsigned char *at = report + (is_five ? 2 : 3), *b = at + (is_five ? 7 : 4);
    memset(out, 0, sizeof *out);
    out->x[0] = of_byte(at[0]);
    out->y[0] = -of_byte(at[1]);
    out->x[1] = of_byte(at[2]);
    out->y[1] = -of_byte(at[3]);
    static const unsigned char first[4] = {LEFT_ONE, BOTTOM, RIGHT_ONE, TOP}, second[8] = {L1, R1, L2, R2, OPTIONS, MENU, L3, R3};
    for (int i = 0; i < 4; i++)
        out->buttons |= (unsigned)(b[0] >> (4 + i) & 1) << first[i];
    for (int i = 0; i < 8; i++)
        out->buttons |= (unsigned)(b[1] >> i & 1) << second[i];
    if ((b[0] & 15) < 8)
        out->buttons |= (unsigned)hats[b[0] & 15] << PAD_CROSS;
    return 1;
}

/* --- Nintendo's ---------------------------------------------------------------- */

static double of_stick(unsigned v)
{
    double d = ((double)v - 2048) / 1400;
    return d > 1 ? 1 : d < -1 ? -1 : d;
}

/* The full report of a Switch Pro Controller or a Joy-Con. A Joy-Con leaves
   the other one's half empty. */
int pad_nintendo_report(const unsigned char *report, unsigned size, PadState *out)
{
    if (size < 12 || report[0] != 0x30)
        return 0;
    static const signed char right[8] = {LEFT_ONE, TOP, BOTTOM, RIGHT_ONE, -1, -1, R1, R2}; /* Y X B A, SR SL, R ZR */
    static const signed char middle[8] = {OPTIONS, MENU, R3, L3, -1, -1, -1, -1};
    static const signed char left[8] = {PAD_CROSS + 1, PAD_CROSS, PAD_CROSS + 3, PAD_CROSS + 2, -1, -1, L1, L2};
    const signed char *const three[3] = {right, middle, left};
    memset(out, 0, sizeof *out);
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 8; i++)
            if (report[3 + k] >> i & 1 && three[k][i] >= 0)
                out->buttons |= 1u << three[k][i];
    for (int s = 0; s < 2; s++) {
        const unsigned char *p = report + 6 + 3 * s;
        unsigned x = p[0] | (p[1] & 15u) << 8, y = p[1] >> 4 | (unsigned)p[2] << 4;
        if (x || y) { /* the stick a Joy-Con does not have */
            out->x[s] = of_stick(x);
            out->y[s] = of_stick(y);
        }
    }
    return 1;
}
