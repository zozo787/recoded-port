/*
 * A new version on Windows: see ../update.h. WinHTTP fetches the zip. A program
 * that runs cannot be written to, but its name can change: the new one then takes
 * it, and removes the old one when it starts.
 */
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <winhttp.h>

#include <stdio.h>
#include <string.h>

#include "../files.h"
#include "../journal.h"
#include "../runtime_native.h"
#include "../update.h"

const char *const update_ending = "-windows.zip";

enum { ROOM = 1100 };

static wchar_t *to_wide(const char *s, wchar_t out[ROOM])
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, ROOM))
        out[0] = 0;
    return out;
}

/* winhttp.dll, opened when it is needed. */
static struct {
    __typeof__(WinHttpOpen) *Open;
    __typeof__(WinHttpCrackUrl) *CrackUrl;
    __typeof__(WinHttpConnect) *Connect;
    __typeof__(WinHttpOpenRequest) *OpenRequest;
    __typeof__(WinHttpSendRequest) *SendRequest;
    __typeof__(WinHttpReceiveResponse) *ReceiveResponse;
    __typeof__(WinHttpQueryHeaders) *QueryHeaders;
    __typeof__(WinHttpReadData) *ReadData;
    __typeof__(WinHttpCloseHandle) *CloseHandle;
    __typeof__(WinHttpSetOption) *SetOption;
} http;

static int open_http(void)
{
    static const char *const names[] = {"Open", "CrackUrl", "Connect", "OpenRequest", "SendRequest", "ReceiveResponse", "QueryHeaders", "ReadData", "CloseHandle",
                                        "SetOption"};
    HMODULE library = LoadLibraryExW(L"winhttp.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    for (int i = 0; library && i < 10; i++) {
        char name[40];
        snprintf(name, sizeof name, "WinHttp%s", names[i]);
        FARPROC found = GetProcAddress(library, name);
        if (!found)
            return 0;
        memcpy((char *)&http + i * sizeof found, &found, sizeof found);
    }
    return library != 0;
}

static void read_heads(HINTERNET request, Answer *out)
{
    static wchar_t wide[1 << 15];
    static char text[1 << 16];
    DWORD size = sizeof wide - sizeof *wide;
    memset(wide, 0, sizeof wide);
    if (http.QueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, 0, wide, &size, 0)
        && WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof text, 0, 0))
        update_heads(text, out);
}

/* The answer to a request into the file. */
static int receive(HINTERNET request, const char *path, long most, Answer *out)
{
    static char piece[1 << 16];
    DWORD n = 0;
    long whole = 0;
    if (!http.SendRequest(request, 0, 0, 0, 0, 0, 0) || !http.ReceiveResponse(request, 0)) {
        journal_note("no answer from GitHub: error %lu", GetLastError());
        return 0;
    }
    read_heads(request, out);
    FILE *f = khn_fopen(path, "wb");
    if (!f)
        return 0;
    int right;
    while ((right = http.ReadData(request, piece, sizeof piece, &n) && (whole += (long)n) <= most) && n)
        if (fwrite(piece, 1, n, f) != n) {
            right = 0;
            break;
        }
    return !fclose(f) && right;
}

int update_ask(const char *address, const char *path, long most, int follow, Answer *out)
{
    static wchar_t host[256], what[ROOM], whole[ROOM];
    URL_COMPONENTS parts = {.dwStructSize = sizeof parts, .lpszHostName = host, .dwHostNameLength = 256, .lpszUrlPath = what, .dwUrlPathLength = ROOM};
    HINTERNET session = 0, server = 0, request = 0;
    int done = 0;
    DWORD stay = WINHTTP_DISABLE_REDIRECTS;
    memset(out, 0, sizeof *out);
    khn_put_in_place(path, 0);
    if (!open_http() || !http.CrackUrl(to_wide(address, whole), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
        return 0;
    session = http.Open(L"Recoded", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, 0, 0, 0);
    if (!session) /* before Windows 8.1 */
        session = http.Open(L"Recoded", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0);
    if (session && (server = http.Connect(session, host, parts.nPort, 0))
        && (request = http.OpenRequest(server, L"GET", what, 0, 0, 0, WINHTTP_FLAG_SECURE))
        && (follow || http.SetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &stay, sizeof stay)))
        done = receive(request, path, most, out); /* it never goes on from https to http */
    if (request)
        http.CloseHandle(request);
    if (server)
        http.CloseHandle(server);
    if (session)
        http.CloseHandle(session);
    if (!done)
        khn_put_in_place(path, 0);
    return out->code != 0;
}

static int there(const char *path)
{
    wchar_t name[ROOM];
    return GetFileAttributesW(to_wide(path, name)) != INVALID_FILE_ATTRIBUTES;
}

int update_fetch(const char *address, const char *path, long most)
{
    Answer is;
    if (update_ask(address, path, most, 1, &is) && is.code == 200)
        return there(path);
    if (is.code)
        journal_note("the package: GitHub answered %d", is.code);
    khn_put_in_place(path, 0);
    return 0;
}

typedef struct {
    const char *place;
    char fresh[ROOM];
    int count; /* of programs */
} Put;

/* The program beside the one that runs; the texts only where they already are: the
   player may have kept the program alone. */
static int take(void *user, const char *name, const void *data, size_t size)
{
    Put *put = user;
    char path[ROOM], folder[ROOM];
    const char *in = strchr(name, '/');
    if (!in || !in[1] || strstr(name, "..") || strpbrk(name, ":\\"))
        return 0;
    in++;
    if (!strcmp(in, "Recoded.exe")) {
        put->count++;
        return files_write(put->fresh, data, size);
    }
    int n = snprintf(path, sizeof path, "%.*s%s", (int)(strrchr(put->place, '\\') - put->place) + 1, put->place, in);
    if (n >= (int)sizeof path)
        return 0;
    for (char *p = path; *p; p++)
        if (*p == '/')
            *p = '\\';
    snprintf(folder, sizeof folder, "%.*s", (int)(strrchr(path, '\\') - path), path);
    if (strchr(in, '/') ? there(folder) : there(path))
        files_write(path, data, size); /* one of them that cannot be written does not matter */
    return 1;
}

int update_can_put(const char *place)
{
    char path[ROOM];
    return strrchr(place, '\\') && snprintf(path, sizeof path, "%s.new", place) < ROOM && files_write(path, "", 0) && !khn_put_in_place(path, 0);
}

int update_put(const char *package, const char *place)
{
    static Put put;
    wchar_t is[ROOM], fresh[ROOM], old[ROOM];
    char path[ROOM];
    memset(&put, 0, sizeof put);
    put.place = place;
    if (!update_can_put(place))
        return 0;
    snprintf(put.fresh, ROOM, "%s.new", place);
    snprintf(path, sizeof path, "%s.old", place);
    to_wide(place, is), to_wide(put.fresh, fresh), to_wide(path, old);
    int done = update_unzip(package, take, &put) && put.count == 1;
    DeleteFileW(old);
    if (done && (done = MoveFileExW(is, old, MOVEFILE_REPLACE_EXISTING)) && !MoveFileExW(fresh, is, MOVEFILE_WRITE_THROUGH)) {
        fprintf(stderr, "kh_eu: the new version cannot take its place: error %lu\n", GetLastError());
        MoveFileExW(old, is, 0);
        done = 0;
    }
    if (!done)
        DeleteFileW(fresh);
    return done;
}

void update_tidy(const char *place)
{
    char path[ROOM];
    wchar_t old[ROOM];
    snprintf(path, sizeof path, "%s.old", place);
    for (int i = 0; i < 30 && there(path) && there(place) && !DeleteFileW(to_wide(path, old)); i++)
        Sleep(200); /* it may still be ending */
}
