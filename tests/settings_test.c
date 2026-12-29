/*
 * Tests of the settings' file (../src/settings.c): each part comes back, whatever
 * the others are, and the files of the versions before 0.37 are taken once.
 *
 *   settings_test PATH     (the beginning of names of files it may write)
 */
#include "check.h"
#include "runtime_native.h"
#include "settings.h"

FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }

static int full; /* the disk */
int khn_put_in_place(const char *from, const char *to)
{
    if (to && !full) {
        remove(to); /* Windows's rename does not replace */
        if (!rename(from, to))
            return 1;
    }
    remove(from);
    return 0;
}

static const char *place; /* the names begin with it */
static char name[1000];

static const char *named(const char *file)
{
    snprintf(name, sizeof name, "%s-%s", place, file);
    return name;
}

static void put(const char *file, const char *text)
{
    FILE *f = fopen(named(file), "wb");
    fputs(text, f);
    fclose(f);
}

static int is_there(const char *file)
{
    FILE *f = fopen(named(file), "rb");
    if (f)
        fclose(f);
    return f != 0;
}

static int part_is(const char *part, const char *lines)
{
    static char got[SETTINGS_PART];
    settings_part(part, got);
    size_t n = strlen(got);
    while (n && got[n - 1] == '\n') /* the line between two parts */
        n--;
    return strlen(lines) == n && !memcmp(got, lines, n);
}

static const char *const old[] = {"rom.txt", "language.txt", "updates.txt", "3d.txt", "sound.txt", "device.txt", "keys.txt"};

int main(int argc, char **argv)
{
    char word[100], text[SETTINGS_PART + 2000];
    if (argc < 2)
        return 2;
    place = argv[1];
    remove(named("settings.txt"));
    for (int i = 0; i < 7; i++)
        remove(named(old[i]));

    /* Nothing yet. */
    T(!settings_open(place, "-") && part_is("picture", "") && !is_there("settings.txt"));
    settings_drop_old();

    /* The files of 0.36. */
    put("rom.txt", "/Users/one two/Jeux/re coded é.nds");
    put("language.txt", "fr\n");
    put("updates.txt", "off 0.36\r\n");
    put("3d.txt", "4 1 1 1 0 1 0 0 1 0 4 0 1 1\n");
    put("device.txt", "[Pad] One\n");
    put("keys.txt", "A 7 buttonA\nB 6\nmouseAlone\n");
    T(settings_open(place, "-") == 1);
    T(part_is("game", "rom /Users/one two/Jeux/re coded é.nds\nlanguage fr") && part_is("updates", "install off 0.36") && part_is("sound", ""));
    T(part_is("picture", "4 1 1 1 0 1 0 0 1 0 4 0 1 1") && part_is("device", "name [Pad] One") && part_is("keys", "A 7 buttonA\nB 6\nmouseAlone"));
    settings_drop_old(); /* nothing is written yet: they stay */
    T(is_there("rom.txt") && is_there("keys.txt"));
    full = 1;
    T(!settings_keep("picture", "resolution 4\n") && part_is("picture", "resolution 4"));
    settings_drop_old();
    T(is_there("rom.txt") && is_there("keys.txt") && !is_there("settings.txt"));
    full = 0;
    T(settings_keep("picture", "resolution 4\nsmoothing on\n"));
    settings_drop_old();
    for (int i = 0; i < 7; i++)
        T(!is_there(old[i]));
    T(!settings_open(place, "-") && part_is("picture", "resolution 4\nsmoothing on") && part_is("device", "name [Pad] One"));
    settings_say(text, sizeof text);
    T(strstr(text, "[picture] resolution 4; smoothing on;") && strstr(text, "language fr") && !strstr(text, "Jeux") && !strstr(text, "rom"));

    /* Any part, of any length, many times: the others stay. */
    static const char *const parts[] = {"game", "updates", "picture", "sound", "device", "keys", "of a later version"};
    static char kept[7][SETTINGS_PART];
    for (int i = 0; i < 7; i++)
        T(settings_keep(parts[i], ""));
    for (int n = 0; n < 400; n++) {
        int which = (int)any(7), at = 0;
        for (int lines = (int)any(6); lines; lines--)
            at += snprintf(kept[which] + at, SETTINGS_PART - (size_t)at, "%sname%d [value] %d", at ? "\n" : "", lines, (int)any(1000));
        kept[which][at] = 0;
        T(settings_keep(parts[which], kept[which]));
        if (n % 5 == 0)
            T(!settings_open(place, "-"));
        int same = 1;
        for (int i = 0; i < 7; i++)
            same &= part_is(parts[i], kept[i]);
        T(same);
    }

    /* Changed by hand: Windows' ends of lines, lines without a part, no last end. */
    put("settings.txt", "words\r\n\r\n[sound]\r\nvolume 40\r\nsound off\r\n\r\n[keys]\r\nA 1\r\n[picture]\r\nresolution 1");
    T(!settings_open(place, "-") && part_is("sound", "volume 40\nsound off") && part_is("keys", "A 1") && part_is("picture", "resolution 1"));
    settings_part("sound", text);
    T(settings_number(text, "volume", 9) == 40 && settings_number(text, "vol", 9) == 9 && settings_number(text, "sound", 9) == 9);
    T(settings_line(text, "sound", word, sizeof word) && !strcmp(word, "off") && !settings_line(text, "nothing", word, sizeof word));
    T(settings_line("mouseAlone\nx", "mouseAlone", word, sizeof word) && !*word);

    /* Too large, or no text at all. */
    FILE *f = fopen(named("settings.txt"), "wb");
    for (int i = 0; i < 70000; i++)
        fputc((int)any(256), f);
    fclose(f);
    settings_open(place, "-");
    for (int i = 0; i < 7; i++)
        settings_part(parts[i], text);
    memset(text, 'x', sizeof text - 1);
    text[sizeof text - 1] = 0;
    for (int i = 0; i < 4; i++) { /* no room: what was there stays */
        snprintf(word, sizeof word, "large %d", i);
        settings_keep(word, text);
    }
    T(!settings_keep("one too many", text));
    remove(named("settings.txt"));
    return result();
}
