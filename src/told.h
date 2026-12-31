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
    unsigned jumps;            /* of these, those the camera's jump forbade: the others had too few shapes in common */
    unsigned shapes, pairs;    /* in them: shapes in view, and those found in both frames */
    int sight[3];              /* where the camera looks, 4096 for 1 */
    int eye[3];                /* where it is, in thousandths */
    int mission, entry, world, room; /* -1: not in one */
    int place[3];              /* the player's, in thousandths */
    int health, full_health;   /* the player's */
    int progress, objective;   /* how far the story of this world is, and the text that says what to do; -1: none */
    int rift;                  /* how the last one went, once out of it: 1 to its end */
} Told;

/* The game's pause, which stops all but its own box. Start opens it, except where
   it opens the menu of the field; in a scene it is also the way to skip it. */
enum { PAUSE_NONE, PAUSE_ON, PAUSE_SKIPS }; /* the last: the scene was chosen to be skipped */

/* The game's menu, one for the title, the field and the save points: its pages, in
   the order of the game's own table (gPrimaryMenuFirstOverlayId), and none. */
enum { MENU_CLOSED = -1, MENU_MAIN };

#endif
