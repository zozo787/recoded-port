/*
 * What a save holds, to say it before the game starts: where each game is, its
 * level, its time. The names and what gives the level are read in the player's
 * ROM; without one, the rest is still there.
 */
#ifndef KHN_SAVED_GAME_H
#define KHN_SAVED_GAME_H

typedef struct {
    int is;            /* files.h: SAVE_EMPTY, SAVE_GOOD, SAVE_ONE_COPY or SAVE_DAMAGED; nothing else is known of the first and the last */
    char place[200];   /* as the game writes it; empty when it is not known */
    int level;         /* 0 when it is not known */
    unsigned seconds, munny;
    int difficulty;    /* 0 to 3 */
    int finished;      /* saved after the end of the story */
} SavedGame;

void saved_games_name(const char *rom, int language); /* the ROM and words.h's language of the next ones; "" for none */
void saved_game_look(const unsigned char *save, int game, SavedGame *out); /* game: 0 or 1 */

#endif
