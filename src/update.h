/*
 * A new version of the application: what GitHub says of the last release, its
 * package, and how it takes the place of the application (update_macos.c,
 * update_windows.c). app.c decides when.
 */
#ifndef KHN_UPDATE_H
#define KHN_UPDATE_H

#include <stddef.h>

#define UPDATE_PAGE "https://github.com/zozo787/recoded-port/releases/latest" /* leads to the page of the last one */
#define UPDATE_NEWS "https://api.github.com/repos/zozo787/recoded-port/releases/latest" /* only what is published */

typedef struct {
    char version[16], address[300];
    long size;
    unsigned char digest[32]; /* the SHA-256 of the package */
} Update;

/* What a server answered. */
typedef struct {
    int code;                          /* HTTP's; 0: none came */
    char to[300], limit[12], left[12]; /* where it leads; how many requests an hour it takes, and how many are left */
    long long again;                   /* when it takes some again, in seconds since 1970; 0 when it does not say */
} Answer;
void update_heads(const char *heads, Answer *out); /* the lines before what it sends: the last answer's, after those that led to it */

/* Asks for the last release: GitHub's API first, then the page, which gives the
   version only, for the API can refuse. ask: update_ask, or a test's. */
enum { UPDATE_NOT_KNOWN, UPDATE_VERSION, UPDATE_PACKAGE };
typedef int (*Ask)(const char *address, const char *path, long most, int follow, Answer *out);
int update_search(const char *path, Ask ask, Update *out);

int update_read_page(const char *address, char version[16]); /* that of a release of this application */
int update_read(const char *news, const char *ending, Update *out); /* the package whose name ends so; 1 when all is there */
int update_is_newer(const char *version, const char *than);         /* "0.33" and "0.32": number by number */
int update_is_whole(const char *path, const Update *update);        /* the package is the one that was announced */

/* The files of a zip, one after the other: each is given whole, and 0 stops. 1
   when all were read and were right. */
int update_unzip(const char *path, int (*take)(void *user, const char *name, const void *data, size_t size), void *user);

/* Each system's. place: the application that runs, a .app or a .exe. */
extern const char *const update_ending;
int update_own_place(char *place, size_t size); /* a Mac's: from the copy that macOS runs to the one the player has; 1 when it was asked */
/* 1 when there is an answer: what it sends goes to the file, whatever its code. follow: to where it leads, too. */
int update_ask(const char *address, const char *path, long most, int follow, Answer *out);
int update_fetch(const char *address, const char *path, long most); /* 1 when the file is there, of that size at most */
int update_can_put(const char *place);                             /* something can be written there */
int update_put(const char *package, const char *place);             /* 1: the new one is there; 0: nothing has changed */
void update_tidy(const char *place);                                /* what the last one left */

#endif
