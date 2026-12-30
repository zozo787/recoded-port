/*
 * Tests of the new versions (../src/update.c, and the part of the system that runs
 * them): what is understood of GitHub's answer, the package's control, and that an
 * application is replaced whole or not at all.
 *
 *   update_test PATH    (the beginning of names of files it may write)
 */
#include "check.h"
#include "journal.h"
#include "update.h"

#include <unistd.h>

#if !defined(_WIN32)
#include <sys/stat.h>
FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }
int khn_put_in_place(const char *from, const char *to) { return to ? !rename(from, to) : (remove(from), 0); }
#else
#include <windows.h>
FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }
int khn_put_in_place(const char *from, const char *to)
{
    if (to && MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING))
        return 1;
    DeleteFileA(from);
    return 0;
}
#endif

static void write_file(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    T(f && fwrite(data, 1, size, f) == size);
    if (f)
        fclose(f);
}

static int holds(const char *path, const void *data, size_t size)
{
    static char got[1 << 16];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(got, 1, sizeof got, f) : 0;
    if (f)
        fclose(f);
    return f && n == size && !memcmp(got, data, size);
}

/* What the log says meanwhile. */
static char said[1 << 16];
static int own_errors;

static void hear(const char *notes)
{
    fflush(stderr);
    own_errors = dup(2);
    T(freopen(notes, "wb", stderr) != 0);
}

static void heard(const char *notes)
{
    fflush(stderr);
    dup2(own_errors, 2);
    close(own_errors);
    FILE *f = fopen(notes, "rb");
    size_t n = f ? fread(said, 1, sizeof said - 1, f) : 0;
    if (f)
        fclose(f);
    said[n] = 0;
    remove(notes);
}

/* --- GitHub's answer --------------------------------------------------------------- */

#define FROM "https://github.com/zozo787/recoded-port/releases/download/"
#define DIGEST "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" /* of "abc" */
#define ASSET(name, from, digest) "{\"url\":\"x\",\"uploader\":{\"id\":1,\"names\":[\"a\",{\"b\":null}]},\"name\":\"" name "\",\"size\":3,\"digest\":\"" digest "\",\"browser_download_url\":\"" from name "\"}"
#define NEWS(tag, assets) "{\"url\":\"y\",\"id\":12,\"author\":{\"tag_name\":\"v9.9\"},\"tag_name\":\"" tag "\",\"draft\":false,\"assets\":[" assets "],\"body\":\"## \\\"tag_name\\\": \\\"v8.8\\\" ]}{[\\n\\\\\"}"
#define MAC ASSET("Recoded-0.40-mac.dmg", FROM "v0.40/", "sha256:" DIGEST)
#define WINDOWS ASSET("Recoded-0.40-windows.zip", FROM "v0.40/", "sha256:" DIGEST)

static void answers(void)
{
    static const char good[] = NEWS("v0.40", MAC "," WINDOWS);
    static char other[sizeof good];
    Update u;
    T(update_read(good, "-mac.dmg", &u));
    T(!strcmp(u.version, "0.40") && u.size == 3 && u.digest[0] == 0xba && u.digest[31] == 0xad);
    T(!strcmp(u.address, FROM "v0.40/Recoded-0.40-mac.dmg"));
    T(update_read(good, "-windows.zip", &u) && !strcmp(u.address, FROM "v0.40/Recoded-0.40-windows.zip"));
    T(!update_read(good, "-linux.zip", &u));
    T(update_read(NEWS(" v0.40", MAC), "-mac.dmg", &u) == 0);
    T(!update_read(NEWS("beta", MAC), "-mac.dmg", &u));
    T(!update_read(NEWS("v0.40-beta", MAC), "-mac.dmg", &u));
    T(!update_read(NEWS("v0.40", ""), "-mac.dmg", &u));
    T(!update_read(NEWS("v0.40", ASSET("Recoded-0.40-mac.dmg", "https://example.com/", "sha256:" DIGEST)), "-mac.dmg", &u)); /* from elsewhere */
    T(!update_read(NEWS("v0.40", ASSET("Recoded-0.40-mac.dmg", FROM, "")), "-mac.dmg", &u)); /* nothing to control it with */
    T(!update_read(NEWS("v0.40", ASSET("Recoded-0.40-mac.dmg", FROM, "sha256:" "12")), "-mac.dmg", &u));
    T(!update_read("", "-mac.dmg", &u) && !update_read("[]", "-mac.dmg", &u) && !update_read("<html>", "-mac.dmg", &u));
    for (size_t n = 0; n < sizeof good - 1; n++) { /* cut anywhere */
        memcpy(other, good, n);
        other[n] = 0;
        T(!update_read(other, "-mac.dmg", &u) || u.size == 3);
    }
    for (int i = 0; i < 20000; i++) { /* anything: it ends, and never takes a package from elsewhere */
        memcpy(other, good, sizeof good);
        for (int k = any(4); k >= 0; k--)
            other[any(sizeof good - 1)] = "{}[]\",:\\ 0vx"[any(12)];
        T(!update_read(other, "-mac.dmg", &u) || !strncmp(u.address, FROM, sizeof FROM - 1));
    }
}

static void versions(void)
{
    T(update_is_newer("0.33", "0.32") && !update_is_newer("0.32", "0.33") && !update_is_newer("0.33", "0.33"));
    T(update_is_newer("0.100", "0.99") && update_is_newer("1.0", "0.99") && !update_is_newer("0.9", "0.10"));
    T(update_is_newer("0.33.1", "0.33") && !update_is_newer("0.33", "0.33.1") && !update_is_newer("0.33.0", "0.33"));
    T(!update_is_newer("", "0.33") && !update_is_newer("x", "y"));
}

/* --- The two ways to ask: a stand-in for GitHub ---------------------------------------- */

#define PAGE "https://github.com/zozo787/recoded-port/releases/tag/"
#define REFUSED "HTTP/2 403 \r\nX-RateLimit-Limit: 60\r\nx-ratelimit-remaining: 0\r\nx-ratelimit-reset: 1\r\n\r\n"
#define WHY(address) "{\"message\":\"API rate limit exceeded for " address ". (But here's the good news)\",\"documentation_url\":\"x\"}"
#define FOUND "HTTP/1.1 200 OK\r\nx-ratelimit-limit: 60\r\nx-ratelimit-remaining: 57\r\n\r\n"

static const char *api_heads, *api_sends, *page_heads;
static int asked_api, asked_page;

static int stand_in(const char *address, const char *path, long most, int follow, Answer *out)
{
    int is_api = !strcmp(address, UPDATE_NEWS);
    T(is_api ? follow : !follow && !strcmp(address, UPDATE_PAGE));
    ++*(is_api ? &asked_api : &asked_page);
    if (is_api && api_sends)
        write_file(path, api_sends, strlen(api_sends));
    update_heads(is_api ? api_heads : page_heads, out);
    return out->code != 0;
}

static int search(const char *path, const char *notes, const char *heads, const char *sends, const char *page, Update *u)
{
    api_heads = heads, api_sends = sends, page_heads = page;
    asked_api = asked_page = 0;
    memset(u, 'x', sizeof *u);
    hear(notes);
    int found = update_search(path, stand_in, u);
    heard(notes);
    T(asked_api == 1 && asked_page == (found != UPDATE_PACKAGE)); /* once each: never again and again */
    FILE *left = fopen(path, "rb");
    T(!left);
    if (left)
        fclose(left);
    return found;
}

static void two_ways(const char *path, const char *notes)
{
    static const char good[] = NEWS("v0.40", MAC "," WINDOWS), moved[] = "HTTP/2 302\r\nlocation: " PAGE "v0.41\r\n\r\n";
    Answer is;
    Update u;
    char version[16] = "";
    update_heads("HTTP/1.1 200 Connection established\r\n\r\nHTTP/1.1 301 Moved\r\nLocation: https://a/\r\n\r\n" REFUSED, &is);
    T(is.code == 403 && !*is.to && !strcmp(is.limit, "60") && !strcmp(is.left, "0") && is.again == 1); /* the last one's only */
    update_heads("", &is);
    T(!is.code && !*is.to && !*is.left && !is.again);
    update_heads("HTTP/2 302\nLOCATION:  https://a/b\nx-ratelimit-remaining: 123456789012345", &is);
    T(is.code == 302 && !strcmp(is.to, "https://a/b") && !*is.left);

    T(update_read_page(PAGE "v0.41", version) && !strcmp(version, "0.41"));
    T(!update_read_page(PAGE "v0.41-beta", version) && !update_read_page(PAGE "0.41", version) && !update_read_page(PAGE "v", version));
    T(!update_read_page(PAGE "v0.41?x", version) && !update_read_page(PAGE "v0.41/", version) && !update_read_page(PAGE "v1.2.3.4.5.6.7.8.9", version));
    T(!update_read_page("https://github.com/other/recoded-port/releases/tag/v0.41", version) && !update_read_page("http://github.com/zozo787/recoded-port/releases/tag/v0.41", version));
    T(!update_read_page("https://example.com/?" PAGE "v0.41", version) && !update_read_page("", version) && !strcmp(version, "0.41"));

    T(search(path, notes, FOUND, good, "", &u) == UPDATE_PACKAGE && !strcmp(u.version, "0.40") && u.size == 3);
    T(strstr(said, "GitHub's API answered 200 (requests left: 57 of 60)") && !strstr(said, "page"));
    T(search(path, notes, REFUSED, WHY("203.0.113.7"), moved, &u) == UPDATE_VERSION); /* seen for real: 403 */
    T(!strcmp(u.version, "0.41") && !*u.address && !u.size); /* nothing to install it from */
    T(strstr(said, "answered 403 (requests left: 0 of 60, all again in ") && strstr(said, "API rate limit exceeded for ... (But here's the good news)"));
    T(strstr(said, "GitHub's page answered 302: version 0.41") && !strstr(said, "203.0"));
    T(search(path, notes, REFUSED, WHY("2001:db8:85a3::8a2e:370:7334"), moved, &u) == UPDATE_VERSION && !strstr(said, "2001") && !strstr(said, "7334"));
    T(search(path, notes, "HTTP/2 403\r\n\r\n", "<html>", moved, &u) == UPDATE_VERSION && strstr(said, "GitHub's API answered 403\n"));
    T(search(path, notes, "", 0, moved, &u) == UPDATE_VERSION && strstr(said, "GitHub's API: no answer"));
    T(search(path, notes, FOUND, NEWS("v0.40", ""), moved, &u) == UPDATE_VERSION && !strcmp(u.version, "0.41") && strstr(said, "no package for this system"));
    T(search(path, notes, REFUSED, good, "", &u) == UPDATE_NOT_KNOWN && !*u.version && !*u.address && strstr(said, "GitHub's page: no answer")); /* what comes with a refusal is not news */
    T(search(path, notes, REFUSED, "", "HTTP/2 429\r\n\r\n", &u) == UPDATE_NOT_KNOWN && strstr(said, "GitHub's page answered 429: no version in it"));
    T(search(path, notes, REFUSED, "", "HTTP/2 302\r\nlocation: https://example.com/v0.41\r\n\r\n", &u) == UPDATE_NOT_KNOWN && !strstr(said, "example"));
    T(search(path, notes, REFUSED, "", "HTTP/2 200\r\nlocation: " PAGE "v0.41\r\n\r\n", &u) == UPDATE_NOT_KNOWN);
}

/* --- The package ---------------------------------------------------------------------- */

static void digests(const char *path)
{
    static const struct {
        int size;
        const char *digest;
    } known[] = {{0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"}, /* so many "a" */
               {1, "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb"},
               {55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
               {56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
               {63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
               {64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
               {65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
               {119, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"},
               {5000, "c526c6222044dab5674de9c4ac7f4566ebb5e4d8bf9d8ea34c9cc8a7cc3c869c"}};
    static char data[5000];
    Update u;
    memset(data, 'a', sizeof data);
    for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++) {
        for (int k = 0; k < 32; k++) {
            unsigned byte;
            sscanf(known[i].digest + k * 2, "%2x", &byte);
            u.digest[k] = (unsigned char)byte;
        }
        u.size = known[i].size;
        write_file(path, data, (size_t)u.size);
        T(update_is_whole(path, &u));
        u.digest[any(32)] ^= 1u << any(8);
        T(!update_is_whole(path, &u));
    }
    remove(path);
    T(!update_is_whole(path, &u));
}

/* Four files in the ways a zip has: codes of its own, the usual ones, as it is. */
static const unsigned char zip[2677] = {
    80, 75, 3, 4, 20, 0, 0, 0, 8, 0, 0, 0, 0, 0, 221, 46, 84, 113, 29, 8, 0, 0, 160, 15, 0, 0, 19, 0, 0, 0, 82, 101,
    99, 111, 100, 101, 100, 47, 82, 101, 99, 111, 100, 101, 100, 46, 101, 120, 101, 77, 215, 9, 110, 180, 188, 22, 69, 209, 169, 156, 169, 25, 131, 91,
    112, 59, 127, 233, 237, 11, 149, 255, 125, 145, 98, 25, 55, 36, 69, 93, 22, 7, 57, 126, 244, 53, 199, 113, 200, 243, 163, 243, 188, 46, 133, 16,
    163, 210, 243, 52, 245, 62, 134, 246, 118, 204, 158, 33, 40, 229, 92, 244, 180, 62, 180, 182, 171, 191, 222, 225, 79, 197, 196, 68, 31, 115, 235, 56,
    99, 82, 125, 218, 80, 235, 115, 113, 120, 177, 195, 122, 62, 229, 202, 146, 229, 148, 202, 221, 180, 156, 191, 148, 235, 211, 117, 134, 196, 222, 185, 35,
    219, 198, 210, 89, 238, 46, 231, 67, 226, 204, 103, 212, 221, 124, 80, 109, 99, 219, 236, 214, 149, 234, 86, 200, 44, 57, 250, 58, 148, 106, 155, 42,
    207, 112, 138, 197, 157, 42, 109, 58, 181, 121, 92, 186, 199, 222, 140, 49, 123, 13, 38, 238, 190, 79, 45, 31, 43, 77, 91, 138, 181, 111, 229, 103,
    30, 236, 88, 85, 251, 204, 15, 231, 99, 9, 67, 81, 28, 45, 165, 251, 76, 154, 62, 222, 170, 195, 5, 117, 23, 156, 74, 119, 151, 58, 45, 99,
    172, 203, 109, 115, 232, 198, 161, 123, 157, 249, 27, 91, 103, 9, 108, 203, 141, 127, 178, 57, 221, 147, 137, 103, 93, 85, 62, 115, 170, 171, 14, 175,
    248, 236, 32, 134, 54, 219, 152, 56, 125, 238, 202, 253, 72, 106, 46, 54, 197, 246, 108, 61, 214, 235, 135, 77, 12, 174, 238, 188, 238, 197, 197, 118,
    137, 179, 12, 62, 204, 102, 54, 15, 122, 43, 60, 252, 87, 76, 43, 117, 46, 147, 75, 140, 237, 35, 79, 78, 144, 135, 202, 10, 141, 217, 163, 40,
    52, 26, 95, 86, 148, 175, 124, 74, 151, 103, 144, 111, 190, 42, 141, 235, 81, 236, 231, 195, 98, 122, 101, 167, 161, 186, 57, 65, 191, 158, 170, 60,
    99, 231, 84, 101, 105, 134, 126, 201, 149, 157, 21, 7, 139, 239, 163, 58, 61, 254, 62, 108, 44, 49, 22, 7, 59, 218, 169, 243, 241, 143, 234, 81,
    15, 177, 162, 168, 184, 66, 113, 85, 74, 165, 30, 183, 151, 127, 216, 219, 174, 30, 20, 103, 226, 155, 166, 171, 17, 87, 86, 177, 217, 48, 226, 212,
    46, 199, 163, 30, 102, 82, 169, 127, 189, 231, 236, 92, 108, 215, 46, 37, 166, 21, 23, 205, 53, 82, 211, 204, 238, 230, 251, 96, 221, 219, 219, 213,
    119, 173, 26, 166, 142, 22, 40, 184, 22, 105, 122, 60, 149, 220, 115, 169, 68, 190, 233, 65, 151, 177, 228, 20, 214, 200, 106, 113, 223, 223, 33, 29,
    102, 51, 39, 56, 246, 29, 116, 95, 44, 78, 71, 227, 75, 137, 145, 89, 247, 68, 241, 107, 189, 214, 40, 149, 236, 185, 86, 140, 181, 116, 116, 149,
    115, 242, 199, 159, 158, 53, 234, 181, 24, 243, 67, 215, 126, 178, 102, 13, 155, 18, 165, 201, 158, 37, 249, 92, 148, 217, 216, 77, 116, 210, 215, 204,
    155, 154, 116, 189, 90, 133, 245, 66, 143, 242, 185, 56, 102, 221, 185, 148, 175, 205, 21, 186, 163, 215, 147, 41, 149, 99, 178, 99, 135, 99, 50, 225,
    248, 27, 110, 220, 58, 55, 179, 173, 210, 68, 191, 40, 31, 207, 125, 180, 251, 157, 228, 104, 89, 50, 31, 59, 204, 58, 86, 162, 144, 90, 137, 122,
    74, 180, 94, 165, 184, 130, 167, 214, 78, 55, 117, 211, 85, 77, 151, 215, 104, 215, 65, 83, 249, 48, 79, 165, 224, 220, 44, 186, 104, 245, 4, 239,
    108, 44, 107, 207, 254, 40, 71, 59, 108, 119, 225, 130, 205, 174, 187, 36, 175, 53, 152, 40, 231, 225, 52, 123, 187, 117, 215, 156, 216, 187, 166, 218,
    83, 237, 44, 54, 49, 248, 108, 57, 197, 160, 179, 22, 170, 41, 92, 84, 236, 154, 20, 92, 227, 11, 200, 204, 112, 67, 120, 234, 202, 109, 202, 172,
    178, 45, 39, 198, 98, 64, 159, 147, 31, 148, 130, 170, 195, 188, 250, 135, 47, 103, 99, 31, 95, 231, 165, 11, 191, 148, 240, 11, 130, 94, 170, 182,
    99, 246, 12, 166, 84, 54, 155, 186, 38, 126, 233, 254, 122, 135, 215, 197, 12, 139, 199, 68, 66, 204, 41, 172, 225, 10, 245, 247, 16, 75, 30, 235,
    225, 23, 144, 1, 20, 92, 221, 194, 49, 174, 56, 126, 105, 226, 151, 9, 183, 77, 179, 33, 135, 95, 154, 248, 197, 146, 227, 84, 198, 47, 83, 106,
    112, 231, 49, 235, 241, 75, 30, 191, 192, 173, 47, 211, 140, 175, 12, 191, 116, 226, 215, 207, 43, 252, 98, 27, 214, 121, 142, 117, 224, 23, 24, 225,
    85, 199, 47, 53, 252, 98, 130, 47, 15, 165, 166, 2, 126, 9, 184, 168, 53, 252, 194, 108, 246, 190, 154, 121, 252, 66, 51, 118, 12, 252, 82, 197,
    47, 93, 38, 87, 193, 47, 5, 172, 226, 4, 109, 27, 105, 67, 17, 191, 168, 33, 198, 30, 252, 82, 197, 47, 185, 96, 134, 225, 23, 94, 173, 75,
    3, 191, 12, 173, 193, 23, 255, 252, 228, 10, 180, 124, 124, 22, 35, 21, 22, 227, 151, 128, 11, 80, 30, 235, 225, 151, 121, 69, 93, 25, 80, 1,
    191, 212, 57, 214, 133, 95, 236, 224, 193, 82, 241, 139, 167, 193, 132, 22, 252, 66, 154, 87, 31, 182, 93, 248, 101, 94, 5, 29, 248, 133, 62, 237,
    0, 110, 28, 234, 222, 216, 196, 47, 53, 252, 18, 92, 93, 90, 248, 197, 58, 254, 151, 195, 48, 10, 213, 148, 194, 47, 225, 88, 180, 83, 21, 37,
    252, 98, 91, 217, 154, 248, 37, 224, 170, 60, 53, 60, 182, 255, 198, 162, 0, 174, 113, 47, 60, 30, 185, 14, 243, 10, 225, 208, 203, 12, 163, 199,
    24, 245, 140, 95, 127, 104, 189, 44, 33, 18, 104, 45, 67, 235, 230, 254, 224, 44, 217, 128, 58, 81, 139, 177, 250, 235, 29, 248, 101, 64, 53, 244,
    217, 60, 12, 241, 75, 15, 126, 41, 48, 200, 18, 211, 204, 122, 9, 191, 192, 13, 10, 10, 126, 169, 224, 151, 16, 45, 126, 104, 77, 252, 210, 73,
    151, 137, 206, 31, 199, 47, 152, 139, 60, 17, 237, 240, 133, 236, 196, 47, 208, 162, 183, 240, 75, 29, 191, 228, 240, 139, 63, 201, 9, 156, 25, 214,
    240, 139, 37, 70, 21, 126, 49, 155, 184, 217, 241, 75, 1, 191, 228, 241, 139, 231, 12, 119, 114, 197, 47, 121, 252, 66, 51, 107, 240, 75, 29, 191,
    20, 241, 235, 131, 204, 191, 13, 126, 41, 152, 87, 14, 191, 76, 46, 46, 24, 173, 2, 126, 177, 237, 162, 194, 240, 75, 11, 191, 24, 3, 163, 19,
    191, 76, 51, 247, 25, 150, 240, 75, 11, 191, 248, 26, 253, 18, 142, 81, 247, 159, 92, 208, 151, 240, 235, 119, 136, 95, 114, 248, 197, 35, 6, 195,
    232, 213, 15, 173, 129, 95, 106, 116, 41, 224, 116, 105, 227, 151, 53, 84, 39, 86, 41, 152, 92, 176, 70, 233, 225, 23, 64, 49, 246, 122, 85, 241,
    139, 67, 148, 226, 130, 81, 77, 248, 37, 135, 95, 170, 248, 165, 133, 95, 140, 97, 93, 192, 47, 108, 178, 135, 33, 126, 65, 31, 75, 138, 41, 117,
    225, 151, 112, 140, 218, 197, 47, 13, 3, 175, 224, 151, 34, 126, 233, 192, 47, 221, 248, 101, 139, 25, 195, 47, 118, 188, 124, 249, 31, 95, 199, 63,
    124, 57, 27, 99, 155, 183, 37, 23, 126, 65, 85, 130, 47, 252, 130, 17, 146, 204, 97, 33, 43, 152, 82, 175, 77, 3, 191, 84, 239, 175, 71, 153,
    225, 23, 73, 6, 235, 72, 106, 60, 238, 88, 195, 4, 184, 45, 59, 44, 248, 101, 113, 203, 98, 25, 75, 156, 197, 173, 102, 57, 236, 138, 150, 200,
    240, 139, 123, 1, 225, 94, 205, 22, 126, 49, 6, 110, 9, 191, 24, 35, 170, 5, 83, 106, 227, 23, 205, 197, 3, 8, 191, 192, 136, 7, 223, 97,
    154, 77, 252, 66, 189, 88, 204, 48, 10, 238, 50, 195, 240, 139, 117, 140, 145, 197, 192, 13, 191, 40, 244, 69, 93, 225, 215, 151, 195, 190, 204, 133,
    95, 216, 244, 5, 47, 150, 224, 23, 79, 98, 52, 91, 248, 101, 154, 121, 130, 28, 230, 4, 252, 226, 204, 200, 197, 47, 79, 73, 252, 226, 58, 3,
    212, 75, 218, 129, 95, 132, 49, 27, 195, 47, 22, 179, 173, 225, 23, 235, 238, 105, 94, 81, 87, 248, 245, 161, 133, 99, 207, 39, 215, 166, 197, 166,
    211, 127, 73, 43, 225, 215, 23, 193, 54, 126, 209, 131, 180, 215, 171, 19, 191, 44, 105, 53, 11, 89, 153, 139, 125, 111, 181, 227, 157, 88, 150, 185,
    10, 143, 79, 252, 66, 56, 2, 218, 137, 95, 228, 53, 78, 48, 204, 43, 114, 23, 249, 116, 90, 14, 195, 47, 88, 34, 115, 157, 248, 69, 34, 195,
    241, 106, 113, 235, 89, 22, 178, 240, 203, 154, 173, 129, 95, 92, 83, 226, 214, 95, 14, 115, 90, 248, 5, 155, 96, 132, 104, 227, 47, 120, 189, 84,
    189, 184, 49, 54, 44, 160, 157, 150, 175, 158, 47, 125, 153, 112, 111, 250, 42, 111, 250, 98, 204, 227, 215, 127, 104, 77, 110, 201, 147, 140, 249, 31,
    90, 30, 191, 80, 202, 128, 66, 45, 75, 90, 245, 215, 195, 47, 242, 26, 64, 97, 22, 149, 136, 95, 52, 124, 171, 13, 191, 116, 227, 23, 154, 89,
    15, 191, 212, 45, 100, 77, 252, 210, 194, 47, 194, 24, 129, 234, 69, 235, 194, 47, 85, 186, 196, 15, 198, 28, 126, 41, 227, 23, 73, 203, 14, 13,
    50, 102, 179, 161, 69, 190, 199, 47, 202, 2, 155, 18, 51, 127, 193, 203, 12, 195, 175, 47, 115, 121, 252, 178, 48, 150, 120, 165, 40, 68, 98, 252,
    34, 100, 13, 242, 61, 126, 89, 14, 123, 51, 23, 101, 134, 95, 52, 192, 120, 227, 23, 18, 30, 252, 227, 6, 89, 242, 111, 67, 44, 171, 193, 188,
    114, 246, 108, 124, 229, 162, 101, 140, 117, 11, 191, 136, 151, 132, 44, 143, 95, 54, 54, 205, 43, 242, 189, 105, 54, 204, 176, 155, 99, 102, 225, 198,
    175, 255, 231, 176, 79, 46, 0, 160, 229, 219, 226, 48, 227, 151, 8, 90, 60, 237, 241, 235, 235, 117, 67, 107, 227, 23, 81, 131, 128, 230, 155, 197,
    45, 232, 2, 40, 154, 140, 95, 74, 150, 185, 138, 197, 50, 34, 87, 48, 160, 248, 148, 230, 21, 49, 44, 218, 33, 117, 101, 23, 172, 91, 14, 243,
    28, 51, 193, 213, 112, 203, 18, 153, 5, 170, 20, 222, 189, 60, 147, 11, 126, 65, 213, 228, 9, 11, 73, 184, 118, 254, 229, 48, 252, 178, 88, 214,
    108, 130, 39, 39, 126, 193, 13, 44, 61, 248, 165, 98, 139, 35, 126, 217, 142, 211, 178, 153, 255, 241, 117, 252, 195, 151, 179, 49, 248, 242, 47, 95,
    23, 124, 225, 23, 79, 18, 8, 26, 248, 101, 239, 151, 222, 222, 42, 147, 178, 217, 68, 208, 90, 188, 22, 220, 191, 158, 199, 47, 38, 44, 140, 217,
    155, 102, 196, 47, 128, 226, 10, 77, 252, 226, 22, 103, 221, 180, 184, 245, 190, 45, 46, 252, 226, 179, 145, 195, 60, 126, 89, 240, 50, 240, 152, 216,
    166, 25, 172, 217, 203, 30, 111, 129, 33, 217, 187, 36, 126, 17, 183, 40, 129, 129, 95, 214, 216, 109, 69, 54, 187, 237, 229, 113, 225, 23, 111, 139,
    40, 197, 43, 98, 252, 12, 155, 248, 133, 107, 108, 219, 219, 226, 150, 189, 75, 58, 252, 194, 171, 110, 239, 141, 196, 173, 102, 57, 236, 151, 185, 66,
    161, 198, 255, 222, 37, 55, 126, 129, 145, 105, 134, 95, 63, 205, 240, 203, 188, 178, 10, 227, 77, 248, 53, 140, 44, 198, 83, 8, 191, 180, 237, 144,
    215, 198, 219, 194, 152, 141, 65, 85, 193, 47, 52, 115, 225, 127, 80, 75, 3, 4, 20, 0, 0, 0, 8, 0, 0, 0, 0, 0, 23, 178, 248, 23,
    77, 0, 0, 0, 90, 0, 0, 0, 19, 0, 0, 0, 82, 101, 99, 111, 100, 101, 100, 47, 82, 101, 97, 100, 32, 109, 101, 46, 116, 120, 116, 83,
    72, 4, 2, 5, 8, 145, 148, 148, 164, 144, 12, 4, 10, 41, 41, 169, 169, 10, 105, 105, 233, 233, 10, 25, 185, 185, 121, 10, 249, 249, 5, 5,
    10, 197, 197, 137, 64, 217, 148, 180, 52, 133, 140, 204, 204, 44, 133, 220, 188, 252, 2, 133, 162, 226, 196, 108, 40, 43, 41, 57, 69, 33, 61, 3,
    40, 145, 95, 80, 88, 172, 144, 148, 146, 158, 1, 0, 80, 75, 3, 4, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 119, 162, 112, 156, 25, 0,
    0, 0, 25, 0, 0, 0, 22, 0, 0, 0, 82, 101, 99, 111, 100, 101, 100, 47, 76, 105, 99, 101, 110, 99, 101, 115, 47, 97, 46, 116, 120, 116,
    32, 97, 97, 97, 97, 32, 97, 97, 97, 97, 32, 97, 98, 98, 98, 32, 99, 99, 99, 99, 32, 100, 100, 101, 101, 80, 75, 3, 4, 20, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 26, 0, 0, 0, 82, 101, 99, 111, 100, 101, 100, 47, 76,
    105, 99, 101, 110, 99, 101, 115, 47, 101, 109, 112, 116, 121, 46, 116, 120, 116, 80, 75, 1, 2, 20, 0, 20, 0, 0, 0, 8, 0, 0, 0, 0,
    0, 221, 46, 84, 113, 29, 8, 0, 0, 160, 15, 0, 0, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 82,
    101, 99, 111, 100, 101, 100, 47, 82, 101, 99, 111, 100, 101, 100, 46, 101, 120, 101, 80, 75, 1, 2, 20, 0, 20, 0, 0, 0, 8, 0, 0, 0,
    0, 0, 23, 178, 248, 23, 77, 0, 0, 0, 90, 0, 0, 0, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 78, 8, 0, 0,
    82, 101, 99, 111, 100, 101, 100, 47, 82, 101, 97, 100, 32, 109, 101, 46, 116, 120, 116, 80, 75, 1, 2, 20, 0, 20, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 119, 162, 112, 156, 25, 0, 0, 0, 25, 0, 0, 0, 22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 204, 8, 0,
    0, 82, 101, 99, 111, 100, 101, 100, 47, 76, 105, 99, 101, 110, 99, 101, 115, 47, 97, 46, 116, 120, 116, 80, 75, 1, 2, 20, 0, 20, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 25, 9, 0, 0, 82, 101, 99, 111, 100, 101, 100, 47, 76, 105, 99, 101, 110, 99, 101, 115, 47, 101, 109, 112, 116, 121, 46, 116, 120, 116, 80,
    75, 5, 6, 0, 0, 0, 0, 4, 0, 4, 0, 14, 1, 0, 0, 81, 9, 0, 0, 0, 0};
static char expected[4000];
static int taken, all_right;

static int take(void *user, const char *name, const void *data, size_t size)
{
    static const struct {
        const char *name;
        size_t size;
    } files[] = {{"Recoded/Recoded.exe", 4000}, {"Recoded/Read me.txt", 90}, {"Recoded/Licences/a.txt", 25}, {"Recoded/Licences/empty.txt", 0}};
    all_right &= taken < 4 && !strcmp(name, files[taken].name) && size == files[taken].size && !memcmp(data, expected, size);
    taken++;
    return user != (void *)expected || taken < 2;
}

static void unzips(const char *path)
{
    static unsigned char other[sizeof zip];
    for (int i = 0; i < 4000; i++)
        expected[i] = (char)(i % 5 ? 97 + ((i * i >> 7) + (i >> 3) * (i >> 5)) % 19 : 32);
    write_file(path, zip, sizeof zip);
    taken = 0, all_right = 1;
    T(update_unzip(path, take, 0) && taken == 4 && all_right);
    taken = 0;
    T(!update_unzip(path, take, expected) && taken == 2); /* told to stop */
    for (int i = 0; i < 3000; i++) { /* damaged: what is given is right, or nothing is */
        size_t size = i % 3 ? sizeof zip : any(sizeof zip);
        memcpy(other, zip, sizeof zip);
        for (int k = any(3); k >= 0; k--)
            other[any(sizeof zip)] = (unsigned char)any(256);
        write_file(path, other, size);
        taken = 0, all_right = 1;
        update_unzip(path, take, 0);
    }
    remove(path);
    T(!update_unzip(path, take, 0));
}

/* --- In the application's place ----------------------------------------------------------- */

#if defined(__APPLE__)
#define APP "Re\xEA\x9E\x89" "coded.app"

static void make_app(const char *folder, const char *text)
{
    char path[900];
    static const char *const parts[] = {"", "/" APP, "/" APP "/Contents", "/" APP "/Contents/MacOS"};
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s%s", folder, parts[i]);
        mkdir(path, 0755);
    }
    strcat(path, "/Recoded");
    write_file(path, text, strlen(text));
    chmod(path, 0755);
}

static int holds_app(const char *place)
{
    char program[1000];
    snprintf(program, sizeof program, "%s/Contents/MacOS/Recoded", place);
    return holds(program, "the old one", 11);
}

static void places(const char *beginning)
{
    char here[700], there[700], place[800], program[900], package[800], command[3000], hidden[900];
    snprintf(here, sizeof here, "%s's place", beginning); /* a space and an apostrophe */
    snprintf(there, sizeof there, "%s-new", beginning);
    snprintf(package, sizeof package, "%s-package.dmg", beginning);
    snprintf(place, sizeof place, "%s/" APP, here);
    snprintf(program, sizeof program, "%s/Contents/MacOS/Recoded", place);
    snprintf(command, sizeof command, "rm -rf \"%s\" \"%s\" \"%s\"", here, there, package);
    system(command);
    make_app(here, "the old one");
    make_app(there, "the new one");
    snprintf(command, sizeof command, "for i in 1 2 3 4 5; do hdiutil create -quiet -ov -format UDZO -volname Recoded -srcfolder \"%s\" \"%s\" && break; sleep 3; done", there, package);
    T(!system(command));
    snprintf(hidden, sizeof hidden, "%s", place);
    T(update_own_place(hidden, sizeof hidden) && holds_app(hidden)); /* it is its own place already */
    T(update_can_put(place) && update_put(package, place) && holds(program, "the new one", 11) && !access(program, X_OK));
    for (int i = 0; i < 2; i++) {
        snprintf(hidden, sizeof hidden, "%s/.Recoded-%s.app", here, i ? "old" : "new");
        T(access(hidden, F_OK)); /* nothing is left */
    }
    snprintf(hidden, sizeof hidden, "%s.disk", package);
    T(access(hidden, F_OK));

    make_app(here, "the one that stays");
    snprintf(hidden, sizeof hidden, "%s/.Recoded-new.app", here);
    write_file(package, "not a disk image", 16);
    T(!update_put(package, place) && holds(program, "the one that stays", 18) && access(hidden, F_OK));
    snprintf(place, sizeof place, "%s/none/" APP, here);
    T(!update_put(package, place));
}
#elif defined(_WIN32)
static void places(const char *beginning)
{
    char here[700], place[800], old[900], package[800], text[900], licence[900];
    snprintf(here, sizeof here, "%s's place", beginning);
    snprintf(package, sizeof package, "%s-package.zip", beginning);
    for (char *p = here; *p; p++)
        if (*p == '/')
            *p = '\\';
    snprintf(place, sizeof place, "%s\\My Recoded.exe", here);
    snprintf(old, sizeof old, "%s.old", place);
    snprintf(text, sizeof text, "%s\\Read me.txt", here);
    snprintf(licence, sizeof licence, "%s\\Licences", here);
    CreateDirectoryA(here, 0);
    CreateDirectoryA(licence, 0);
    strcat(licence, "\\a.txt");
    remove(text), remove(licence), remove(old);

    write_file(place, "the old one", 11);
    write_file(package, zip, sizeof zip);
    T(update_put(package, place) && holds(place, expected, 4000) && holds(old, "the old one", 11));
    T(holds(licence, expected, 25) && GetFileAttributesA(text) == INVALID_FILE_ATTRIBUTES); /* it was not there */
    update_tidy(place);
    T(GetFileAttributesA(old) == INVALID_FILE_ATTRIBUTES);

    write_file(place, "the one that stays", 18);
    write_file(package, zip, sizeof zip / 2);
    T(!update_put(package, place) && holds(place, "the one that stays", 18));
    write_file(package, zip, sizeof zip);
    HANDLE kept = CreateFileA(place, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); /* its name cannot change */
    T(!update_put(package, place) && holds(place, "the one that stays", 18));
    CloseHandle(kept);
    snprintf(old, sizeof old, "%s.new", place);
    T(GetFileAttributesA(old) == INVALID_FILE_ATTRIBUTES);
}
#else
static void places(const char *beginning) {} /* no application of this system's */
#endif

#if !defined(_WIN32)
/* What the log says of an update that fails, or not: never the player's folder. */
static void says_nothing_of(const char *beginning, const char *notes)
{
    char folder[700], missing[800];
    const char *end = strrchr(beginning, '/');
    snprintf(folder, sizeof folder, "%.*s", end ? (int)(end - beginning) : 0, beginning);
    snprintf(missing, sizeof missing, "%s/no folder of ann's/", folder);
    journal_home(folder);
    hear(notes);
    places(beginning); /* some fail there, on a Mac */
    strcat(missing, "x.app");
    T(!update_can_put(missing));
    T(!update_fetch("http://127.0.0.1/x", missing, 1000));
    Answer is;
    T(!update_ask("http://127.0.0.1/x", missing, 1000, 1, &is) && !is.code);
    heard(notes);
    T(strstr(said, "nothing can be written at ~/...") && strstr(said, "/usr/bin/curl --fail: ended with "));
#if defined(__APPLE__)
    T(strstr(said, "/usr/bin/hdiutil attach: ended with ")); /* what is not a disk image */
#endif
    T(*folder && !strstr(said, folder) && !strstr(said, "ann's"));
}
#else
static void says_nothing_of(const char *beginning, const char *notes) { places(beginning); }
#endif

int main(int count, char **words)
{
    char path[600], notes[600];
    if (count < 2)
        return 2;
    snprintf(path, sizeof path, "%s.tmp", words[1]);
    answers();
    versions();
    snprintf(notes, sizeof notes, "%s.said", words[1]);
    two_ways(path, notes);
    digests(path);
    unzips(path);
    says_nothing_of(words[1], path);
    return result();
}
