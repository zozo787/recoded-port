/* What controllers send, turned into what controls.c takes (pad_reports.c). */
#ifndef KHN_PAD_REPORTS_H
#define KHN_PAD_REPORTS_H

#include "controls.h"

/* A controller as its own description gives it, by numbers only. */
enum { RAW_AXES = 12 };
typedef struct {
    unsigned long long buttons;
    double axis[RAW_AXES]; /* -1 to 1: X Y Z Rx Ry Rz, sliders..., without those it does not have */
    int axes;
    int hat; /* 1 up, 2 right, 4 down, 8 left */
} RawPad;

/* Which of them is which. */
enum { MAP_ITEMS = PAD_REAL_BUTTONS + 4 + 4 }; /* the real buttons, the cross, the sticks' axes */
typedef struct {
    struct {
        char kind; /* 0 nothing, 'b', 'a', 'h' */
        signed char number, half; /* half: -1 or 1, one side of an axis only */
        char turned;
    } from[MAP_ITEMS];
} PadMap;

/* The line of a list (pads.txt) for a maker and a model, 0 when it has none;
   its name goes to name. */
int pad_map_find(const char *list, unsigned long size, unsigned maker, unsigned model, PadMap *map, char *name, unsigned room);
void pad_map_guess(PadMap *map, int axes, int has_hat);
PadState pad_map_apply(const PadMap *map, const RawPad *raw);

/* Reports with a layout of their own; 0 when it is not one of those. */
int pad_sony_report(const unsigned char *report, unsigned size, unsigned model, PadState *out);
int pad_nintendo_report(const unsigned char *report, unsigned size, PadState *out);

#endif
