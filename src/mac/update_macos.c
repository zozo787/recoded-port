/*
 * A new version on a Mac: see ../update.h. The system's own programs do the work:
 * curl fetches the disk image, hdiutil opens it, ditto copies the application out
 * of it. Two changes of name then put it in the place of the one that runs, which
 * goes on from what it has open.
 */
#include "../journal.h"
#include "../update.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

const char *const update_ending = "-mac.dmg";

/* The files a program was given, in what it says: only journal_path of them. */
static void hide_files(char *text, size_t size, const char *const words[])
{
    for (int i = 1; words[i]; i++) {
        size_t n = strlen(words[i]);
        for (char *at = text; *words[i] == '/' && n > 1 && (at = strstr(at, words[i])) != 0;) {
            char after[600];
            snprintf(after, sizeof after, "%s", at + n);
            snprintf(at, size - (size_t)(at - text), "%s", journal_path(words[i]));
            at += strlen(at);
            snprintf(at, size - (size_t)(at - text), "%s", after);
        }
    }
}

/* 1 when it went well. What it says is noted when it did not: it is otherwise of
   no use, and names the player's folders. Not a pipe: hdiutil leaves a program
   behind, which would keep it open. */
static int run(const char *const words[])
{
    extern char **environ;
    posix_spawn_file_actions_t files;
    pid_t child;
    int code = -1;
    FILE *said = tmpfile();
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    if (said)
        posix_spawn_file_actions_adddup2(&files, fileno(said), 1);
    else
        posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_adddup2(&files, 1, 2);
    int started = !posix_spawn(&child, words[0], &files, 0, (char *const *)words, environ);
    posix_spawn_file_actions_destroy(&files);
    while (started && waitpid(child, &code, 0) < 0)
        if (errno != EINTR)
            started = 0;
    int went = started && WIFEXITED(code) && !WEXITSTATUS(code), error = errno;
    char text[500] = "";
    if (said && !went) {
        rewind(said);
        text[fread(text, 1, sizeof text - 1, said)] = 0;
        hide_files(text, sizeof text, words);
    }
    if (said)
        fclose(said);
    if (!went)
        journal_note("%s %s: %s %d%s%s", words[0], *words[1] == '/' ? journal_path(words[1]) : words[1], started ? "ended with" : "did not start", started ? code >> 8 : error, *text ? ": " : "", text);
    return went;
}
#define RUN(...) run((const char *const[]){__VA_ARGS__, 0})

int update_ask(const char *address, const char *path, long most, int follow, Answer *out)
{
    char size[24], heads[1100];
    static char text[1 << 16];
    size_t n = 0;
    snprintf(size, sizeof size, "%ld", most);
    snprintf(heads, sizeof heads, "%s.heads", path);
    unlink(path);
    unlink(heads);
    RUN("/usr/bin/curl", "--silent", "--show-error", follow ? "--location" : "--no-location", "--proto", "=https", "--connect-timeout", "15",
        "--max-time", "60", "--max-filesize", size, "--user-agent", "Recoded", "--dump-header", heads, "--output", path, address);
    FILE *f = fopen(heads, "rb");
    if (f) {
        n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
    }
    text[n] = 0;
    unlink(heads);
    update_heads(text, out);
    return out->code != 0;
}

int update_fetch(const char *address, const char *path, long most)
{
    char size[24];
    snprintf(size, sizeof size, "%ld", most);
    unlink(path);
    if (RUN("/usr/bin/curl", "--fail", "--silent", "--show-error", "--location", "--proto", "=https", "--connect-timeout", "15",
            "--max-time", "900", "--max-filesize", size, "--user-agent", "Recoded", "--output", path, address))
        return 1;
    unlink(path);
    return 0;
}

/* The application in a folder, by its ending. */
static int find_app(const char *folder, char *out, size_t size)
{
    DIR *d = opendir(folder);
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        size_t n = strlen(e->d_name);
        found = n > 4 && !strcmp(e->d_name + n - 4, ".app") && snprintf(out, size, "%s/%s", folder, e->d_name) < (int)size;
    }
    if (d)
        closedir(d);
    return found;
}

/* macOS runs a download that was not moved with the Finder from a copy made for that
   time, which cannot be written to ("App Translocation"). It says where the player's
   own is: that one is replaced, and has no copy made of it any more. */
int update_own_place(char *place, size_t size)
{
#if defined(__APPLE__)
    void *security = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
    void *foundation = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    if (!security || !foundation)
        return 0;
    void *(*original)(void *url, void *error) = dlsym(security, "SecTranslocateCreateOriginalPathForURL");
    void *(*new_url)(void *, const char *, long, unsigned char) = dlsym(foundation, "CFURLCreateFromFileSystemRepresentation");
    unsigned char (*path_of)(void *, unsigned char, char *, long) = dlsym(foundation, "CFURLGetFileSystemRepresentation");
    void (*release)(void *) = dlsym(foundation, "CFRelease");
    if (!original || !new_url || !path_of || !release)
        return 0;
    char path[1024];
    void *url = new_url(0, place, (long)strlen(place), 1), *own = url ? original(url, 0) : 0;
    int found = own && path_of(own, 1, path, sizeof path) && strlen(path) < size;
    if (found)
        strcpy(place, path);
    if (own)
        release(own);
    if (url)
        release(url);
    return found;
#else
    return 0;
#endif
}

/* Not on the disk image itself. */
int update_can_put(const char *place)
{
    char attempt[1100];
    snprintf(attempt, sizeof attempt, "%.*s/.Recoded-new.app", (int)(strrchr(place, '/') - place), place);
    if (!access(place, W_OK) && (!mkdir(attempt, 0700) || errno == EEXIST)) { /* macOS may ask the player for the folder: only a real attempt says */
        rmdir(attempt);
        return 1;
    }
    journal_note("nothing can be written at %s: %s", journal_path(place), strerror(errno));
    return 0;
}

int update_put(const char *package, const char *place)
{
    char disk[1100], app[1500], fresh[1100], old[1100], program[1200];
    int folder = (int)(strrchr(place, '/') - place), done = 0;
    struct stat is;
    snprintf(disk, sizeof disk, "%s.disk", package);
    snprintf(fresh, sizeof fresh, "%.*s/.Recoded-new.app", folder, place); /* beside it: a change of name is then done at once */
    snprintf(old, sizeof old, "%.*s/.Recoded-old.app", folder, place);
    snprintf(program, sizeof program, "%s/Contents/MacOS/Recoded", fresh);
    if (!update_can_put(place))
        return 0;
    update_tidy(place);
    mkdir(disk, 0700);
    int open = 0;
    for (int i = 0; i < 4 && !open; i++) { /* macOS is sometimes too busy for a moment here too */
        if (i)
            sleep(2);
        open = RUN("/usr/bin/hdiutil", "attach", "-noverify", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", disk, package);
    }
    if (open) {
        done = find_app(disk, app, sizeof app) && RUN("/usr/bin/ditto", app, fresh) && !stat(program, &is) && is.st_mode & S_IXUSR;
        for (int i = 0; i < 10 && !RUN("/usr/bin/hdiutil", "detach", i < 5 ? "-quiet" : "-force", disk); i++)
            sleep(1); /* it is sometimes "busy" for a moment */
    }
    rmdir(disk);
    if (done && rename(place, old)) {
        journal_note("%s cannot change its name: %s", journal_path(place), strerror(errno));
        done = 0;
    } else if (done && rename(fresh, place)) {
        journal_note("the new version cannot take its place: %s", strerror(errno));
        rename(old, place);
        done = 0;
    }
    update_tidy(place);
    return done;
}

void update_tidy(const char *place)
{
    static const char *const left[] = {"new", "old"};
    char path[1100];
    struct stat is;
    for (int i = 0; i < 2 && !stat(place, &is); i++) { /* never the old one when there is no other */
        snprintf(path, sizeof path, "%.*s/.Recoded-%s.app", (int)(strrchr(place, '/') - place), place, left[i]);
        if (!stat(path, &is))
            RUN("/bin/rm", "-rf", path);
    }
}
