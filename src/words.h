/*
 * What the application says, in the five languages of the EU cartridge.
 */
#ifndef KHN_WORDS_H
#define KHN_WORDS_H

enum { ENGLISH = 1, FRENCH, GERMAN, ITALIAN, SPANISH, LANGUAGES = SPANISH }; /* as KH_LANGUAGE */
extern int language;
extern const char *const language_codes[LANGUAGES + 1], *const language_names[LANGUAGES + 1];
int language_of(const char *code); /* by its first two letters, "fr" or "fr-CA"; 0 when it is none of the five */

/* A text in the player's language; itself when it is the same in all, or a name. */
const char *say(const char *english);
const char *unsay(const char *text); /* the English of a text in any of them */

#endif
