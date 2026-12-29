/*
 * What the game's side tells of each frame it sends to be drawn, for the
 * journal (journal.c): both sides have this, so numbers of 32 bits only.
 */
#ifndef KH_TOLD_H
#define KH_TOLD_H

typedef struct {
    unsigned frame;            /* the display's, since the start */
    unsigned polygons, vertices; /* what is in view of it */
    /* since the start: */
    unsigned refused;          /* polygons there was no room for */
    unsigned unseen;           /* frames that another one replaced before the display had them */
    unsigned made, cuts;       /* moments made between two frames, and those that could not be */
    unsigned shapes, pairs;    /* in them: shapes in view, and those found in both frames */
    int sight[3];              /* where the camera looks, 4096 for 1 */
    int mission, entry, world, room; /* -1: not in one */
    int place[3];              /* the player's, in thousandths */
} Told;

#endif
