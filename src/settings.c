/*
 * One file of settings, that a player can read and change: it is read when the
 * application starts, and written again whole at each choice.
 */
#include "settings.h"

#include "files.h"
#include "runtime_native.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static const char heading[] = "Settings of Re:coded. It reads them when it starts, and writes them again at each choice.\n";
static char all[SETTINGS_ROOM], path[1000], start_of_old[1000];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; /* an update notes its version from its own thread */

/* A file for each kind, until 0.36. */
static const struct {
    const char *file, *part, *before; /* before: what its only line begins with now */
} old[] = {{"rom.txt", "game", "rom "}, {"language.txt", "game", "language "}, {"updates.txt", "updates", "install "}, {"3d.txt", "picture", ""},
           {"sound.txt", "sound", ""}, {"device.txt", "device", "name "}, {"keys.txt", "keys", ""}};
enum { OLD = sizeof old / sizeof old[0] };

static size_t read_whole(const char *name, char *to, size_t room)
{
    FILE *f = khn_fopen(name, "rb");
    size_t n = f ? fread(to, 1, room - 1, f) : 0;
    if (f)
        fclose(f);
    n = strnlen((to[n] = 0, to), n);
    size_t k = 0;
    for (size_t i = 0; i < n; i++) /* as Windows' own editor writes them */
        if (to[i] != '\r')
            to[k++] = to[i];
    to[k] = 0;
    return k;
}

/* Where the lines of a part begin, and how long they are; 0 when it is not there. */
static char *find_part(const char *name, size_t *length)
{
    size_t n = strlen(name);
    for (char *line = all; line && *line; line = strchr(line, '\n'), line = line ? line + 1 : 0) {
        if (*line != '[' || strncmp(line + 1, name, n) || line[n + 1] != ']')
            continue;
        line += strcspn(line, "\n");
        line += *line != 0;
        char *next = *line == '[' ? line : strstr(line, "\n[");
        *length = next ? (size_t)(next - line) + (next != line) : strlen(line);
        return line;
    }
    return 0;
}

static int put_part(const char *name, const char *lines)
{
    static char next[SETTINGS_ROOM];
    size_t length = 0, n = strlen(lines);
    char *at = find_part(name, &length);
    const char *after = at ? at + length : "";
    int before = at ? (int)(at - all) : (int)strlen(all);
    int is = at ? snprintf(next, sizeof next, "%.*s%s%s%s%s", before, all, lines, n && lines[n - 1] != '\n' ? "\n" : "", *after ? "\n" : "", after)
                : snprintf(next, sizeof next, "%s%s[%s]\n%s%s", all, before && all[before - 1] != '\n' ? "\n\n" : "\n", name, lines,
                           n && lines[n - 1] != '\n' ? "\n" : "");
    if (is >= (int)sizeof next)
        return 0;
    memcpy(all, next, (size_t)is + 1);
    return 1;
}

int settings_open(const char *folder, const char *between)
{
    static char text[SETTINGS_PART], lines[SETTINGS_PART + 1100];
    int taken = 0;
    snprintf(path, sizeof path, "%s%ssettings.txt", folder, between);
    snprintf(start_of_old, sizeof start_of_old, "%s%s", folder, between);
    if (read_whole(path, all, sizeof all))
        return 0;
    strcpy(all, heading);
    for (int i = 0; i < OLD; i++) {
        char name[1100];
        snprintf(name, sizeof name, "%s%s", start_of_old, old[i].file);
        if (!read_whole(name, text, sizeof text))
            continue;
        taken = 1;
        if (*old[i].before)
            text[strcspn(text, "\n")] = 0;
        size_t length = 0;
        const char *had = find_part(old[i].part, &length);
        snprintf(lines, sizeof lines, "%.*s%s%s", (int)length, had ? had : "", old[i].before, text);
        put_part(old[i].part, lines);
    }
    return taken;
}

void settings_drop_old(void)
{
    static char written[SETTINGS_ROOM];
    char name[1100];
    pthread_mutex_lock(&lock);
    if (read_whole(path, written, sizeof written) && !strcmp(written, all))
        for (int i = 0; i < OLD; i++) {
            snprintf(name, sizeof name, "%s%s", start_of_old, old[i].file);
            khn_put_in_place(name, 0);
        }
    pthread_mutex_unlock(&lock);
}

void settings_part(const char *name, char out[SETTINGS_PART])
{
    size_t length = 0;
    pthread_mutex_lock(&lock);
    const char *at = find_part(name, &length);
    length = !at ? 0 : length < SETTINGS_PART ? length : SETTINGS_PART - 1;
    memcpy(out, at ? at : "", length);
    out[length] = 0;
    pthread_mutex_unlock(&lock);
}

int settings_keep(const char *name, const char *lines)
{
    pthread_mutex_lock(&lock);
    int kept = put_part(name, lines) && files_write(path, all, strlen(all));
    pthread_mutex_unlock(&lock);
    return kept;
}

int settings_line(const char *lines, const char *name, char *out, size_t size)
{
    size_t n = strlen(name);
    while (*lines) {
        size_t length = strcspn(lines, "\n");
        if (length >= n && !strncmp(lines, name, n) && (length == n || lines[n] == ' ')) {
            size_t from = length > n ? n + 1 : n;
            snprintf(out, size, "%.*s", (int)(length - from), lines + from);
            return 1;
        }
        lines += length + (lines[length] != 0);
    }
    return 0;
}

int settings_number(const char *lines, const char *name, int otherwise)
{
    char word[20], *end;
    if (!settings_line(lines, name, word, sizeof word))
        return otherwise;
    long is = strtol(word, &end, 10);
    return end == word || is < -1000000 || is > 1000000 ? otherwise : (int)is;
}

void settings_say(char *text, size_t size)
{
    size_t n = 0;
    pthread_mutex_lock(&lock);
    *text = 0;
    for (const char *line = strstr(all, "["); line && *line && n < size;) {
        int length = (int)strcspn(line, "\n");
        if (length && strncmp(line, "rom ", 4)) { /* its folder may bear the player's name */
            int is = snprintf(text + n, size - n, *line == '[' ? "%s%.*s" : "%s%.*s;", *line == '[' && n ? "\n" : *line == '[' ? "" : " ", length, line);
            n += is < 0 ? 0 : (size_t)is;
        }
        line += length;
        line += *line != 0;
    }
    pthread_mutex_unlock(&lock);
}
