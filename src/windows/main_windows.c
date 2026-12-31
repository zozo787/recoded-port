/*
 * The Windows application: a window with the two screens, the keyboard, a game
 * controller (pads_windows.c), the mouse as the stylus (its other buttons and
 * its wheel can be keys), the sound. What it does is app.c's, as on a Mac
 * (../mac/main_macos.c); here is how Windows does it.
 *
 * The window belongs to the main thread; the game runs on another one (front.c
 * passes things between them).
 *
 * Files: %APPDATA%\Recoded has the save (recoded.sav), the player's choices
 * (settings.txt) and the journal (Recoded.log: ../journal.h).
 */
#define UNICODE
#define _UNICODE
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <d2d1.h>
#include <dbt.h>
#include <dwmapi.h>
#include <mmdeviceapi.h>
#include <mmsystem.h>
#include <psapi.h>
#include <shellapi.h>

#include <locale.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "journal.h"
#include "pads.h"
#include "runtime_native.h"

/* --- Words ------------------------------------------------------------------ */

/* The program's texts are UTF-8. The result lasts for eight more calls. */
static wchar_t *wide(const char *s)
{
    static wchar_t rooms[8][1600];
    static int next;
    wchar_t *out = rooms[next++ % 8];
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, 1600))
        out[0] = 0;
    return out;
}

static int narrow(const wchar_t *s, char *out, int size)
{
    return WideCharToMultiByte(CP_UTF8, 0, s, -1, out, size, 0, 0) > 0;
}

static void set_variable(const char *name, const char *value, int over)
{
    if (over || !getenv(name))
        _putenv_s(name, value);
}

int sys_language(void)
{
    static const int codes[] = {LANG_ENGLISH, LANG_FRENCH, LANG_GERMAN, LANG_ITALIAN, LANG_SPANISH};
    int is = PRIMARYLANGID(GetUserDefaultUILanguage());
    for (int i = 0; i < 5; i++)
        if (codes[i] == is)
            return i + 1;
    return 0;
}

static HWND window; /* the game's; hidden before it starts */
static HWND settings;

int sys_asking;

/* The button's words are ours: a task dialog; the plain box when there is none. */
static int ask(const char *title, const char *more, const char *yes, const char *no)
{
    HRESULT(WINAPI * dialog)(const TASKDIALOGCONFIG *, int *, int *, BOOL *) = (void *)GetProcAddress(GetModuleHandleW(L"comctl32.dll"), "TaskDialogIndirect");
    HWND over = settings && IsWindowVisible(settings) ? settings : IsWindowVisible(window) ? window : 0;
    const TASKDIALOG_BUTTON buttons[] = {{IDOK, wide(yes)}, {IDCANCEL, wide(no ? no : "")}};
    TASKDIALOGCONFIG c = {.cbSize = sizeof c, .hwndParent = over, .hInstance = GetModuleHandleW(0), .dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT,
                          .pszWindowTitle = wide(TITLE), .pszMainInstruction = wide(title), .pszContent = wide(more),
                          .cButtons = no ? 2 : 1, .pButtons = buttons, .nDefaultButton = IDOK};
    int pressed = 0;
    if (dialog && SUCCEEDED(dialog(&c, &pressed, 0, 0)))
        return pressed == IDOK;
    char text[1800];
    snprintf(text, sizeof text, "%s\n\n%s%s%s", title, more, no ? "\n\nOK : " : "", no ? yes : "");
    return MessageBoxW(over, wide(text), wide(TITLE), no ? MB_OKCANCEL | MB_ICONINFORMATION : MB_OK) == IDOK;
}

int sys_ask(const char *title, const char *more, const char *yes, const char *no)
{
    sys_asking++;
    int is = ask(title, more, yes, no);
    sys_asking--;
    return is;
}

/* --- Files ------------------------------------------------------------------ */

static void find_places(void)
{
    const wchar_t *folder = _wgetenv(L"APPDATA");
    char base[600], all[700], log[800];
    if (!folder || !narrow(folder, base, sizeof base))
        strcpy(base, ".");
    char home[600];
    const wchar_t *own = _wgetenv(L"USERPROFILE");
    if (own && narrow(own, home, sizeof home))
        journal_home(home);
    snprintf(all, sizeof all, "%s\\Recoded", base);
    snprintf(log, sizeof log, "%s\\Recoded.log", all);
    CreateDirectoryW(wide(all), 0);
    app_name_files(all, "\\", log);
}

static void open_log(void)
{
    if (_wfreopen(wide(app_log), L"a", stderr))
        setvbuf(stderr, 0, _IONBF, 0);
}

int sys_choose_file(char *path, size_t size, int what)
{
    wchar_t chosen[800] = L"", title[100];
    wcscpy(title, wide(what == FILE_ROM ? say("Choose your copy of the game (.nds)") : what == FILE_SAVE ? say("Choose the save to import (.sav)")
                                                                                                    : say("Where to put the copy of the save")));
    OPENFILENAMEW panel = {.lStructSize = sizeof panel, .hwndOwner = settings && IsWindowVisible(settings) ? settings : window, .lpstrFile = chosen, .nMaxFile = 800,
                           .lpstrTitle = title, .lpstrFilter = what == FILE_ROM ? L"Nintendo DS (*.nds)\0*.nds\0*.*\0*.*\0"
                                                             : what == FILE_SAVE ? L"*.sav, *.dsv\0*.sav;*.dsv\0*.*\0*.*\0" : L"*.sav\0*.sav\0*.*\0*.*\0",
                           .Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER};
    if (what == FILE_COPY) {
        wcscpy(chosen, L"Recoded.sav");
        panel.lpstrDefExt = L"sav";
        panel.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER;
    }
    sys_asking++;
    int is = what == FILE_COPY ? GetSaveFileNameW(&panel) : GetOpenFileNameW(&panel);
    sys_asking--;
    return is && narrow(chosen, path, (int)size);
}

/* What the program is started with: a file dropped on it, or --play to go
   straight to the game. */
static int read_words(void)
{
    int count = 0, play = 0;
    wchar_t **words = CommandLineToArgvW(GetCommandLineW(), &count), whole[800];
    char path[sizeof app_rom];
    for (int i = 1; words && i < count; i++) {
        if (!wcscmp(words[i], L"--play"))
            play = 1;
        else if (GetFullPathNameW(words[i], 800, whole, 0) && narrow(whole, path, sizeof path))
            app_offer_rom(path, 0);
    }
    return play;
}

/* The console's clock shows this place's time, not Greenwich's. */
static void set_clock(void)
{
    TIME_ZONE_INFORMATION zone;
    char minutes[16];
    DWORD season = GetTimeZoneInformation(&zone);
    if (season == TIME_ZONE_ID_INVALID)
        return;
    long bias = zone.Bias + (season == TIME_ZONE_ID_DAYLIGHT ? zone.DaylightBias : season == TIME_ZONE_ID_STANDARD ? zone.StandardBias : 0);
    snprintf(minutes, sizeof minutes, "%ld", -bias);
    set_variable("KH_UTC_OFFSET", minutes, 0);
}

/* --- The game's thread ------------------------------------------------------ */

static _Atomic int over; /* 1 + the code the game ended with */
static DWORD window_thread;
static void say_end(void); /* below */

void khn_finish(int code)
{
    fflush(stderr);
    over = 1 + code;
    if (GetCurrentThreadId() == window_thread) /* a fault of the window's own */
        say_end();
    for (;;)
        Sleep(1000); /* the window's thread ends the program */
}

static void *play(void *unused)
{
    char *arguments[] = {"Recoded", strdup(app_rom) /* another one may be chosen */, 0};
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    khn_finish(khn_run(2, arguments));
    return 0;
}

static void start_thread(void *(*code)(void *), size_t stack)
{
    pthread_t thread;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, stack);
    if (pthread_create(&thread, &attributes, code, 0)) {
        fprintf(stderr, "kh_eu: no thread\n");
        exit(1);
    }
}

/* --- The screens ------------------------------------------------------------ */

#define TICK (WM_APP + 1)
#define BEAT (WM_APP + 4)
#define DROP (WM_APP + 2)
#define PICKED (WM_APP + 3)
static int dirty = 1;     /* the window must be drawn again whatever the game does */
static int full_screen;
static const char *drawn_by = "nothing yet";
static unsigned *enlarged[2]; /* each screen as it is sent */
static int enlarged_width[2];

static Rect window_bounds(void)
{
    RECT r;
    GetClientRect(window, &r);
    return (Rect){0, 0, r.right, r.bottom};
}

/* A screen's place for Windows, which counts from the top. */
static Rect from_top(int s)
{
    Rect r = places[s];
    r.y = window_bounds().h - r.y - r.h;
    return r;
}

/* Direct2D: the graphics chip smooths the picture to the window's size. */
static ID2D1Factory *factory;
static ID2D1HwndRenderTarget *target;
static ID2D1Bitmap *bitmaps[2];
static int bitmap_width[2];

static void drop_target(void)
{
    for (int s = 0; s < 2; s++) {
        if (bitmaps[s])
            ID2D1Bitmap_Release(bitmaps[s]);
        bitmaps[s] = 0;
    }
    if (target)
        ID2D1HwndRenderTarget_Release(target);
    target = 0;
}

static int make_target(void)
{
    static int tried;
    if (!factory && !tried) {
        tried = 1;
        HMODULE library = LoadLibraryW(L"d2d1.dll");
        HRESULT(WINAPI * create)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **)
            = library && !getenv("KH_NO_D2D") ? (void *)GetProcAddress(library, "D2D1CreateFactory") : 0;
        if (!create || FAILED(create(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, 0, (void **)&factory)))
            factory = 0;
    }
    if (!factory)
        return 0;
    if (target)
        return 1;
    Rect b = window_bounds();
    D2D1_RENDER_TARGET_PROPERTIES how = {.dpiX = 96, .dpiY = 96}; /* a unit is a pixel */
    D2D1_HWND_RENDER_TARGET_PROPERTIES where = {.hwnd = window, .pixelSize = {(UINT32)b.w, (UINT32)b.h},
                                                .presentOptions = D2D1_PRESENT_OPTIONS_IMMEDIATELY};
    if (FAILED(ID2D1Factory_CreateHwndRenderTarget(factory, &how, &where, &target))) {
        target = 0;
        return 0;
    }
    return 1;
}

static int draw_direct2d(const int changed[2])
{
    if (!make_target())
        return 0;
    Rect b = window_bounds();
    D2D1_SIZE_U size = {(UINT32)b.w, (UINT32)b.h};
    ID2D1HwndRenderTarget_Resize(target, &size); /* nothing when it is the same */
    for (int s = 0; s < 2; s++) {
        UINT32 row = (UINT32)enlarged_width[s] * 4;
        if (!enlarged[s])
            continue;
        if (bitmaps[s] && bitmap_width[s] == enlarged_width[s]) {
            if (changed[s])
                ID2D1Bitmap_CopyFromMemory(bitmaps[s], 0, enlarged[s], row);
            continue;
        }
        if (bitmaps[s])
            ID2D1Bitmap_Release(bitmaps[s]);
        bitmaps[s] = 0;
        D2D1_BITMAP_PROPERTIES kind = {{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, 96, 96};
        D2D1_SIZE_U pixels = {(UINT32)enlarged_width[s], 192 * SHARP};
        if (FAILED(ID2D1HwndRenderTarget_CreateBitmap(target, pixels, enlarged[s], row, &kind, &bitmaps[s]))) {
            bitmaps[s] = 0;
            drop_target();
            return 0;
        }
        bitmap_width[s] = enlarged_width[s];
    }
    D2D1_COLOR_F black = {0, 0, 0, 1};
    ID2D1HwndRenderTarget_BeginDraw(target);
    ID2D1HwndRenderTarget_Clear(target, &black);
    for (int s = 0; s < 2; s++) {
        Rect p = from_top(s);
        D2D1_RECT_F to = {(float)p.x, (float)p.y, (float)(p.x + p.w), (float)(p.y + p.h)};
        if (bitmaps[s] && p.w > 0)
            ID2D1HwndRenderTarget_DrawBitmap(target, bitmaps[s], &to, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, 0);
    }
    if (FAILED(ID2D1HwndRenderTarget_EndDraw(target, 0, 0))) { /* the graphics chip was changed or reset */
        drop_target();
        dirty = 1;
    }
    drawn_by = "Direct2D";
    return 1;
}

/* Without it, the processor does the same, more roughly. */
static void draw_gdi(void)
{
    Rect b = window_bounds();
    HDC there = GetDC(window), dc = CreateCompatibleDC(there);
    HBITMAP sheet = CreateCompatibleBitmap(there, (int)b.w, (int)b.h);
    HGDIOBJ old = SelectObject(dc, sheet);
    PatBlt(dc, 0, 0, (int)b.w, (int)b.h, BLACKNESS);
    SetStretchBltMode(dc, HALFTONE);
    for (int s = 0; s < 2; s++) {
        Rect p = from_top(s);
        BITMAPINFO kind = {.bmiHeader = {.biSize = sizeof kind.bmiHeader, .biWidth = enlarged_width[s], .biHeight = -192 * SHARP,
                                         .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB}};
        if (enlarged[s] && p.w > 0)
            StretchDIBits(dc, (int)p.x, (int)p.y, (int)(p.w + 0.5), (int)(p.h + 0.5), 0, 0, enlarged_width[s], 192 * SHARP, enlarged[s],
                          &kind, DIB_RGB_COLORS, SRCCOPY);
    }
    BitBlt(there, 0, 0, (int)b.w, (int)b.h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(sheet);
    DeleteDC(dc);
    ReleaseDC(window, there);
    drawn_by = "GDI";
}

static int is_dark; /* the display is off */

/* Reduced, on another desktop, or behind a dark display. Windows does not say
   that other windows cover it. */
int sys_hidden(void)
{
    static HRESULT(WINAPI * ask)(HWND, DWORD, void *, DWORD);
    static int tried;
    DWORD apart = 0;
    if (!tried++) {
        HMODULE library = LoadLibraryW(L"dwmapi.dll");
        ask = library ? (void *)GetProcAddress(library, "DwmGetWindowAttribute") : 0;
    }
    if (is_dark || IsIconic(window))
        return 1;
    return ask && SUCCEEDED(ask(window, 14 /* DWMWA_CLOAKED */, &apart, sizeof apart)) && apart;
}

static void show(void)
{
    static int any, pointed, missed;
    unsigned *picture[2], *last[2];
    journal_hidden(sys_hidden(), journal_now());
    int scales[2], widths[2], changed[2] = {0, 0}, fresh = front_take(picture, last, scales, widths);
    any |= fresh;
    if (fresh)
        look_at_pictures(picture, scales, widths);
    if (IsIconic(window)) { /* nothing to do while it is not seen */
        missed |= fresh;
        return;
    }
    Rect b = window_bounds();
    if (b.w < 1 || b.h < 1)
        return;
    int again = place_screens(b) | dirty;
    dirty = 0;
    for (int s = 0; s < 2 && any; s++)
        if ((fresh || missed || (s && (pointer_time > 0 || pointed)))
            && (is_new(picture[s], fresh ? last[s] : picture[s], scales[s], widths[s], s) || missed || !enlarged[s])) {
            if (!enlarged[s])
                enlarged[s] = malloc((size_t)(FRONT_WIDTH * SHARP * 192 * SHARP) * 4);
            draw_screen(picture[s], scales[s], widths[s], enlarged[s], s);
            enlarged_width[s] = widths[s] * SHARP;
            again = changed[s] = 1;
        }
    if (any)
        missed = 0;
    pointed = pointer_time > 0;
    if (again && !draw_direct2d(changed))
        draw_gdi();
    const char *path = getenv("KH_WINDOW_SHOT"); /* about once a second */
    static int count;
    if (fresh && path && count++ % 60 == 0)
        write_view(path, b, picture, scales, widths);
}

/* --- Devices ----------------------------------------------------------------- */

static unsigned keyboard, mouse; /* what is held on each */
static unsigned struck;          /* pressed since the last look, even if released since */

/* The key's place, as controls.c counts them (a Mac's numbers): from what the
   keyboard itself sends, whatever is written on the key. -1: none. */
static int key_code(LPARAM l)
{
    static const signed char plain[0x59] = {
        -1, 53, 18, 19, 20, 21, 23, 22, 26, 28, 25, 29, 27, 24, 51, 48,             /* Escape, digits, Backspace, Tab */
        12, 13, 14, 15, 17, 16, 32, 34, 31, 35, 33, 30, 36, 59, 0, 1,               /* Q..., Return, left Control, A */
        2, 3, 5, 4, 38, 40, 37, 41, 39, 50, 56, 42, 6, 7, 8, 9,                     /* D..., left Shift, Z */
        11, 45, 46, 43, 47, 44, 60, 67, 58, 49, 57, 122, 120, 99, 118, 96,          /* ..., Space, F1 */
        97, 98, 100, 101, 109, -1, -1, 89, 91, 92, 78, 86, 87, 88, 69, 83,          /* the keypad */
        84, 85, 82, 65, -1, -1, 10, 103, 111};
    static const struct {
        unsigned char scan, code;
    } extended[] = {{0x1C, 76}, {0x1D, 62}, {0x35, 75}, {0x38, 61}, {0x47, 115}, {0x48, 126}, {0x49, 116}, {0x4B, 123}, {0x4D, 124},
                    {0x4F, 119}, {0x50, 125}, {0x51, 121}, {0x52, 114}, {0x53, 117}, {0x5B, 55}, {0x5C, 54}, {0x5D, 110}};
    int scan = l >> 16 & 0xFF;
    if (l >> 24 & 1) {
        for (unsigned i = 0; i < sizeof extended / sizeof extended[0]; i++)
            if (extended[i].scan == scan)
                return extended[i].code;
        return -1;
    }
    return scan < 0x59 ? plain[scan] : -1;
}

static int pen, presses;
static POINT last_press;

static void on_mouse(LPARAM l, int down, int start)
{
    POINT at = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    Rect r = from_top(1);
    int inside = at.x >= r.x && at.x < r.x + r.w && at.y >= r.y && at.y < r.y + r.h;
    if (start) {
        pen = inside && app_active_pad() < 0;
        presses++;
        last_press = at;
        SetCapture(window);
    }
    if (pen && r.w > 0)
        front_pen(down, (int)((at.x - r.x) * 256 / r.w), (int)((at.y - r.y) * 192 / r.h));
    if (!down) {
        pen = 0;
        ReleaseCapture();
    }
}

/* Which of the mouse's other buttons a message is about, -1 for none; *down:
   whether it is pressed. */
static int mouse_button(UINT message, WPARAM w, int *down)
{
    *down = message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK
            || message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK;
    switch (message) {
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP: return MOUSE_RIGHT;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP: return MOUSE_MIDDLE;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP: return GET_XBUTTON_WPARAM(w) == XBUTTON1 ? MOUSE_4 : MOUSE_5;
    }
    return -1;
}

/* A wheel's notch is 120; a touchpad gives less at a time. */
static int wheel_step(WPARAM w)
{
    static int way; /* so far */
    int turn = GET_WHEEL_DELTA_WPARAM(w);
    way = (way > 0 && turn < 0) || (way < 0 && turn > 0) ? turn : way + turn;
    if (way > -WHEEL_DELTA && way < WHEEL_DELTA)
        return -1;
    int step = way > 0 ? WHEEL_UP : WHEEL_DOWN;
    way %= WHEEL_DELTA;
    return step;
}

/* --- Sound ------------------------------------------------------------------ */

#define OUTPUT_RATE 48000
#define PIECE 480 /* 10 ms */
#define PIECES 6
static char sound_state[100] = "not started";

/* The system's default output, which Windows follows when it changes. When
   there is none, or it goes away, look again now and then. */
static void *play_sound(void *unused)
{
    static short data[PIECES][PIECE * 2];
    WAVEFORMATEX format = {WAVE_FORMAT_PCM, 2, OUTPUT_RATE, OUTPUT_RATE * 4, 4, 16, 0};
    HANDLE played = CreateEventW(0, 0, 0, 0);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (;; Sleep(2000)) {
        HWAVEOUT out;
        WAVEHDR pieces[PIECES];
        MMRESULT e = waveOutOpen(&out, WAVE_MAPPER, &format, (DWORD_PTR)played, 0, CALLBACK_EVENT);
        if (e) {
            snprintf(sound_state, sizeof sound_state, "waveOutOpen: error %u", e);
            continue;
        }
        for (int i = 0; i < PIECES && !e; i++) {
            pieces[i] = (WAVEHDR){.lpData = (char *)data[i], .dwBufferLength = PIECE * 4};
            e = waveOutPrepareHeader(out, &pieces[i], sizeof pieces[i]);
            pieces[i].dwFlags |= WHDR_DONE;
        }
        snprintf(sound_state, sizeof sound_state, "playing");
        for (int i = 0, still = 0; !e;) {
            if (!(pieces[i].dwFlags & WHDR_DONE)) { /* they are played in turn */
                still = WaitForSingleObject(played, 200) == WAIT_TIMEOUT ? still + 1 : 0;
                if (still > 10)
                    break;
                continue;
            }
            front_listen(data[i], PIECE, OUTPUT_RATE);
            pieces[i].dwFlags &= ~(DWORD)WHDR_DONE;
            e = waveOutWrite(out, &pieces[i], sizeof pieces[i]);
            i = (i + 1) % PIECES;
        }
        snprintf(sound_state, sizeof sound_state, "stopped: error %u", e);
        waveOutReset(out);
        for (int i = 0; i < PIECES; i++)
            waveOutUnprepareHeader(out, &pieces[i], sizeof pieces[i]);
        waveOutClose(out);
    }
    return 0;
}

/* To test without an output: what it would play, in a file (raw samples). */
static void *listen_to_file(void *unused)
{
    static short some[PIECE * 2];
    FILE *file = khn_fopen(getenv("KH_WINDOW_SOUND"), "wb");
    struct timespec from, now;
    clock_gettime(CLOCK_MONOTONIC, &from);
    if (!file)
        return 0;
    for (long long n = 0;;) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        for (; n * 10000000 < (now.tv_sec - from.tv_sec) * 1000000000ll + now.tv_nsec - from.tv_nsec; n++) {
            front_listen(some, PIECE, OUTPUT_RATE);
            fwrite(some, 4, PIECE, file);
        }
        Sleep(5);
    }
}

/* --- Menus ------------------------------------------------------------------- */

static HMENU bar;
static int in_menu; /* a menu is open, or the window is being moved */

/* A key of the menus: with Control, or alone. */
static const struct {
    int key, control, command;
} shortcuts[] = {{VK_OEM_COMMA, 1, DO_SETTINGS}, {'K', 1, DO_KEYS}, {'Q', 1, DO_QUIT}, {'O', 1, DO_ROM}, {'L', 1, DO_SIDE}, {'1', 1, DO_SIZE + 2},
                 {'2', 1, DO_SIZE + 3}, {'3', 1, DO_SIZE + 4}, {'4', 1, DO_SIZE + 6}, {'E', 1, DO_WIDE}, {'B', 1, DO_HIDDEN},
                 {'U', 1, DO_SOUND}, {VK_OEM_PLUS, 1, DO_LOUDER}, {VK_ADD, 1, DO_LOUDER}, {VK_OEM_MINUS, 1, DO_SOFTER},
                 {'6', 1, DO_SOFTER} /* where a French keyboard has the minus */,
                 {VK_SUBTRACT, 1, DO_SOFTER}, {'D', 1, DO_STATE}, {VK_F11, 0, DO_FULL}};

static void entry(HMENU menu, int command, const char *key)
{
    char text[200];
    snprintf(text, sizeof text, "%s%s%s", app_title(command), *key ? "\t" : "", key);
    AppendMenuW(menu, MF_STRING, (UINT_PTR)command, wide(text));
}

void sys_words(void)
{
    /* 0: a line between; a name begins a menu. */
    static const struct {
        int command;
        const char *key, *name;
    } all[] = {{0, 0, "File"}, {DO_SETTINGS, "Ctrl+,", 0}, {DO_KEYS, "Ctrl+K", 0}, {0, 0, 0}, {DO_ROM, "Ctrl+O", 0},
               {DO_FOLDER, "", 0}, {DO_EXPORT, "", 0}, {0, 0, 0}, {DO_LAUNCHER, "", 0}, {DO_QUIT, "Ctrl+Q", 0},
               {0, 0, "View"}, {DO_SIDE, "Ctrl+L", 0}, {0, 0, 0}, {DO_SIZE + 2, "Ctrl+1", 0},
               {DO_SIZE + 3, "Ctrl+2", 0}, {DO_SIZE + 4, "Ctrl+3", 0}, {DO_SIZE + 6, "Ctrl+4", 0}, {0, 0, 0},
               {DO_DETAIL + 1, "", 0}, {DO_DETAIL + 2, "", 0}, {DO_DETAIL + 4, "", 0}, {DO_FINE, "", 0}, {DO_CRISP, "", 0},
               {DO_SMOOTH, "", 0}, {0, 0, 0}, {DO_ENGINE + DRAW_SYSTEM, "", 0},
               {DO_ENGINE + DRAW_VULKAN, "", 0}, {DO_ENGINE + DRAW_PROCESSOR, "", 0}, {0, 0, 0}, {DO_WIDE, "Ctrl+E", 0}, {DO_LOWER, "", 0}, {DO_STRETCH, "", 0},
               {DO_CORNER, "", 0}, {DO_HIDDEN, "Ctrl+B", 0}, {0, 0, 0}, {DO_RATE, "", 0}, {DO_FULL, "F11", 0},
               {0, 0, "Sound"}, {DO_SOUND, "Ctrl+U", 0}, {DO_VOLUME, "", 0}, {DO_LOUDER, "Ctrl++", 0}, {DO_SOFTER, "Ctrl+-", 0},
               {0, 0, "Help"}, {DO_LATEST, "", 0}, {DO_STATE, "Ctrl+D", 0}};
    HMENU menu = 0, old = bar;
    char title[80];
    bar = CreateMenu();
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (all[i].name) {
            menu = CreatePopupMenu();
            snprintf(title, sizeof title, "&%s", say(all[i].name)); /* its first letter, with Alt */
            AppendMenuW(bar, MF_POPUP, (UINT_PTR)menu, wide(title));
        } else if (all[i].command) {
            entry(menu, all[i].command, all[i].key);
        } else {
            AppendMenuW(menu, MF_SEPARATOR, 0, 0);
        }
    }
    if (old) {
        SetMenu(window, bar);
        DestroyMenu(old);
        sys_menus();
    }
}

void sys_menus(void)
{
    for (int command = DO_SETTINGS; command < DO_SIZE; command++) /* those that are not there do nothing */
        CheckMenuItem(bar, (UINT)command, MF_BYCOMMAND | (app_is_on(command) ? MF_CHECKED : MF_UNCHECKED));
}

/* --- The game window's size ---------------------------------------------------- */

static WINDOWPLACEMENT before_full = {.length = sizeof before_full};

static void show_bar(int yes)
{
    if ((GetMenu(window) != 0) != (yes != 0))
        SetMenu(window, yes ? bar : 0);
}

void sys_full(int full)
{
    MONITORINFO m = {.cbSize = sizeof m};
    if (full == full_screen)
        return;
    if (full) {
        GetWindowPlacement(window, &before_full);
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m);
        full_screen = 1;
        SetWindowLongPtrW(window, GWL_STYLE, (LONG_PTR)(WS_POPUP | WS_VISIBLE));
        show_bar(0);
        SetWindowPos(window, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left,
                     m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        full_screen = 0;
        SetWindowLongPtrW(window, GWL_STYLE, (LONG_PTR)(WS_OVERLAPPEDWINDOW | WS_VISIBLE));
        show_bar(1);
        SetWindowPlacement(window, &before_full);
        SetWindowPos(window, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    dirty = 1;
    app_full_is(full_screen);
}

static void fit_window(int first)
{
    Point size = whole_size();
    int dpi = (int)GetDpiForWindow(window);
    double scale = (double)chosen_size / 2 * dpi / 96;
    if (full_screen)
        return;
    if (IsZoomed(window))
        ShowWindow(window, SW_RESTORE);
    if (size.y < 200 && size.x < 400) /* one screen alone: larger */
        scale *= 1.5;
    RECT edge = {0, 0, 0, 0}, now;
    AdjustWindowRectExForDpi(&edge, WS_OVERLAPPEDWINDOW, 1, 0, (UINT)dpi);
    int beside = edge.right - edge.left, above = edge.bottom - edge.top;
    MONITORINFO m = {.cbSize = sizeof m};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m);
    double room_x = m.rcWork.right - m.rcWork.left - beside, room_y = m.rcWork.bottom - m.rcWork.top - above;
    double most = room_x / size.x < room_y / size.y ? room_x / size.x : room_y / size.y;
    scale = most > 0.5 && scale > most ? most : scale;
    int w = (int)(size.x * scale + 0.5) + beside, h = (int)(size.y * scale + 0.5) + above;
    GetWindowRect(window, &now);
    int x = first ? (m.rcWork.left + m.rcWork.right - w) / 2 : now.left, y = first ? (m.rcWork.top + m.rcWork.bottom - h) / 2 : now.top;
    x = x + w > m.rcWork.right ? m.rcWork.right - w : x;
    y = y + h > m.rcWork.bottom ? m.rcWork.bottom - h : y;
    SetWindowPos(window, 0, x < m.rcWork.left ? m.rcWork.left : x, y < m.rcWork.top ? m.rcWork.top : y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void sys_fit(void)
{
    fit_window(0);
}

/* --- The application -------------------------------------------------------- */

static HANDLE only_one;

static void leave(int code)
{
    app_before_leaving();
    TerminateProcess(GetCurrentProcess(), (UINT)code); /* the other threads are at work */
}

void sys_quit(void)
{
    leave(0);
}

void sys_open_folder(void)
{
    ShellExecuteW(0, L"open", wide(app_folder), 0, 0, SW_SHOWNORMAL);
}

void sys_open_page(const char *address)
{
    ShellExecuteW(0, L"open", wide(address), 0, 0, SW_SHOWNORMAL);
}

void sys_place(char *path, size_t size)
{
    wchar_t program[1000];
    DWORD n = GetModuleFileNameW(0, program, 1000);
    if (!n || n >= 1000 || !narrow(program, path, (int)size))
        path[0] = 0;
}

/* What to send when something is wrong. */
void sys_say_machine(char *text, size_t size)
{
    wchar_t chip[100] = L"";
    DWORD length = sizeof chip;
    SYSTEM_INFO machine;
    GetSystemInfo(&machine);
    MEMORYSTATUSEX memory = {.dwLength = sizeof memory};
    GlobalMemoryStatusEx(&memory);
    OSVERSIONINFOW is = {.dwOSVersionInfoSize = sizeof is};
    LONG(WINAPI * version)(OSVERSIONINFOW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    const char *wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") ? " (Wine)" : "";
    if (version)
        version(&is);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, 0, chip, &length);
    char name[200] = "";
    narrow(chip, name, sizeof name);
    snprintf(text, size, "Windows %lu.%lu.%lu%s, %s, %lu processors, %.0f GB", is.dwMajorVersion, is.dwMinorVersion, is.dwBuildNumber, wine, name,
             machine.dwNumberOfProcessors, (double)memory.ullTotalPhys / (1 << 30));
}

static double memory_used(void) /* in MB */
{
    PROCESS_MEMORY_COUNTERS_EX is = {.cb = sizeof is};
    BOOL(WINAPI * ask)(HANDLE, void *, DWORD) = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
    return ask && ask(GetCurrentProcess(), &is, sizeof is) ? (double)(is.PrivateUsage ? is.PrivateUsage : is.WorkingSetSize) / (1 << 20) : 0;
}

/* What the sound goes to: the kind, not the name, which may be someone's. The
   system tells when it changes, from a thread of its own; it is asked then. */
static _Atomic int output_changed = 1;

static HRESULT WINAPI ears_query(IMMNotificationClient *self, REFIID id, void **out) { (void)id; *out = self; return S_OK; }
static ULONG WINAPI ears_count(IMMNotificationClient *self) { (void)self; return 1; }
static HRESULT WINAPI ears_state(IMMNotificationClient *self, LPCWSTR id, DWORD state) { (void)self, (void)id, (void)state; return S_OK; }
static HRESULT WINAPI ears_device(IMMNotificationClient *self, LPCWSTR id) { (void)self, (void)id; return S_OK; }
static HRESULT WINAPI ears_property(IMMNotificationClient *self, LPCWSTR id, const PROPERTYKEY key) { (void)self, (void)id, (void)key; return S_OK; }
static HRESULT WINAPI ears_default(IMMNotificationClient *self, EDataFlow flow, ERole role, LPCWSTR id)
{
    (void)self, (void)id;
    if (flow == eRender && role == eConsole)
        output_changed = 1;
    return S_OK;
}

static void say_output(char *text, size_t size)
{
    static const GUID maker = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
    static const GUID all = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
    static const PROPERTYKEY form = {{0x1DA5D803, 0xD492, 0x4EDD, {0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E}}, 0};
    static const char *const kinds[] = {"on the network", "loudspeakers", "a line", "headphones", "a microphone", "a headset", "a handset", "digital", "S/PDIF", "HDMI or DisplayPort"};
    static IMMNotificationClientVtbl does = {ears_query, ears_count, ears_count, ears_state, ears_device, ears_device, ears_default, ears_property};
    static IMMNotificationClient ears = {&does};
    static IMMDeviceEnumerator *devices;
    static int tried;
    IMMDevice *device = 0;
    IPropertyStore *store = 0;
    if (!tried++ && SUCCEEDED(CoCreateInstance(&maker, 0, CLSCTX_INPROC_SERVER, &all, (void **)&devices)))
        IMMDeviceEnumerator_RegisterEndpointNotificationCallback(devices, &ears);
    if (!devices || FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(devices, eRender, eConsole, &device)))
        return;
    PROPVARIANT is = {0};
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(device, STGM_READ, &store))) {
        IPropertyStore_GetValue(store, &form, &is);
        IPropertyStore_Release(store);
    }
    IMMDevice_Release(device);
    snprintf(text, size, "%s", is.vt == VT_UI4 && is.ulVal < sizeof kinds / sizeof kinds[0] ? kinds[is.ulVal] : "of another kind");
}

static DEVMODEW display_now(void)
{
    MONITORINFOEXW display = {.cbSize = sizeof display};
    DEVMODEW mode = {.dmSize = sizeof mode};
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&display))
        EnumDisplaySettingsW(display.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    return mode;
}

void sys_look(Around *is)
{
    static char output[60];
    static RECT r;
    if (!IsIconic(window)) /* it keeps the size it had */
        GetClientRect(window, &r);
    is->wide = r.right, is->high = r.bottom, is->full = full_screen;
    static DEVMODEW mode;
    static HMONITOR on;
    static int times;
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (monitor != on || times++ % 8 == 0) /* every two seconds: this one takes its time */
        mode = display_now();
    on = monitor;
    is->display_wide = (int)mode.dmPelsWidth, is->display_high = (int)mode.dmPelsHeight, is->beat = (int)mode.dmDisplayFrequency;
    is->scale = GetDpiForWindow(window) / 96.0;
    is->settings = settings && IsWindowVisible(settings);
    is->behind = GetForegroundWindow() != window;
    SYSTEM_POWER_STATUS power = {.ACLineStatus = 255};
    GetSystemPowerStatus(&power);
    is->battery = power.ACLineStatus == 255 ? -1 : power.ACLineStatus == 0;
    is->frugal = power.SystemStatusFlag == 1;
    is->sound = sound_state;
    if (output_changed) {
        output_changed = 0;
        *output = 0;
        say_output(output, sizeof output);
    }
    memcpy(is->output, output, sizeof output);
}

/* The computer sleeps and wakes; its display, for which the window has asked. */
static const GUID display_state = {0x6FE69556, 0x704A, 0x47A0, {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}};

static void on_power(WPARAM what, LPARAM more)
{
    const POWERBROADCAST_SETTING *is = (const POWERBROADCAST_SETTING *)more;
    if (what == PBT_APMSUSPEND)
        journal_note("the computer goes to sleep");
    if (what == PBT_APMRESUMEAUTOMATIC)
        journal_note("the computer is awake again");
    if (what != PBT_POWERSETTINGCHANGE || !is || !IsEqualGUID(&is->PowerSetting, &display_state))
        return;
    int dark = *is->Data == 0; /* 1: lit, 2: about to go dark */
    if (dark != is_dark)
        journal_note(dark ? "the display goes dark" : "the display is lit again");
    is_dark = dark;
}

static void hear_power(void)
{
    RegisterPowerSettingNotification(window, &display_state, DEVICE_NOTIFY_WINDOW_HANDLE);
}

void sys_say_now(char *text, size_t size)
{
    int pad = app_active_pad(), at;
    RECT r;
    GetClientRect(window, &r);
    SYSTEM_POWER_STATUS power = {0};
    GetSystemPowerStatus(&power);
    DEVMODEW mode = display_now();
    at = snprintf(text, size,
                  "window: %ld x %ld%s%s%s on a display of %lu x %lu at %u dpi, %lu a second; %s\n"
                  "power: %s%s; memory: %.0f MB\n"
                  "sound output: %s\nstylus: %d presses, last at %ld,%ld\ncontrollers: %d",
                  r.right, r.bottom, full_screen ? ", full screen" : "", GetForegroundWindow() == window ? "" : ", not in front", sys_hidden() ? ", not seen" : "",
                  mode.dmPelsWidth, mode.dmPelsHeight, GetDpiForWindow(window), mode.dmDisplayFrequency, drawn_by, power.ACLineStatus == 0 ? "battery" : "mains",
                  power.SystemStatusFlag ? ", battery saver" : "", memory_used(), journal_sound(sound_state), presses, last_press.x, last_press.y, pads_count());
    for (int i = 0; i < pads_count() && (size_t)at + 200 < size; i++) {
        at += snprintf(text + at, size - (size_t)at, "\n%s", i == pad ? "* " : "- ");
        at += pads_say(i, text + at, (unsigned)(size - (size_t)at));
    }
}

/* The menu bar in full screen: it comes when the mouse is at the very top. */
static void watch_full_screen(void)
{
    POINT at;
    if (!full_screen || !GetCursorPos(&at))
        return;
    ScreenToClient(window, &at);
    if (at.y <= 0 && at.y > -3 && !GetMenu(window))
        show_bar(1);
    else if (at.y > 60 && !in_menu && GetMenu(window))
        show_bar(0);
}

/* The game has ended, or something went wrong. */
static void say_end(void)
{
    static int telling;
    char text[1100], words[900];
    if (telling++) /* also when saying it goes wrong */
        return;
    if (over == 1)
        leave(0);
    if (full_screen)
        ShowWindow(window, SW_MINIMIZE);
    snprintf(text, sizeof text, say("What happened is written in this file, to join to a report:\n%s"),
             app_log);
    if (sys_ask(say("The game has stopped."), text, say("Show the file"), say("Quit"))) {
        snprintf(words, sizeof words, "/select,\"%s\"", app_log);
        ShellExecuteW(0, L"open", L"explorer.exe", wide(words), 0, SW_SHOWNORMAL);
        Sleep(500);
    }
    leave(1);
}

/* Pictures are shown at the display's own beat, which Windows gives through
   what puts the windows together (dwmapi.dll). */
static double last_beat;
static _Atomic int beat_waits;

static double now_seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void on_beat(void)
{
    static HRESULT(WINAPI * timing)(HWND, DWM_TIMING_INFO *);
    DWM_TIMING_INFO info = {.cbSize = sizeof info};
    if (!timing)
        timing = (void *)GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmGetCompositionTimingInfo");
    if (!timing || FAILED(timing(0, &info)) || !info.rateRefresh.uiNumerator)
        return;
    last_beat = now_seconds();
    if (front_beat(last_beat, (double)info.rateRefresh.uiDenominator / info.rateRefresh.uiNumerator))
        show();
}

static void *listen_to_display(void *unused)
{
    HMODULE library = LoadLibraryW(L"dwmapi.dll");
    HRESULT(WINAPI * wait)(void) = library ? (void *)GetProcAddress(library, "DwmFlush") : 0;
    int useless = 0; /* times that it has not waited: without a display, or under Wine */
    while (wait && useless < 20) {
        double before = now_seconds();
        HRESULT r = wait();
        useless = FAILED(r) || now_seconds() - before < 0.0005 ? useless + 1 : 0;
        if (useless)
            Sleep(8);
        else if (!beat_waits) {
            beat_waits = 1;
            PostMessageW(window, BEAT, 0, 0);
        }
    }
    return 0;
}

static void on_tick(void)
{
    static int ticks;
    pads_read();
    app_tick();
    if (!app_playing)
        return;
    if (!ticks++) {
        pthread_t thread;
        if (!pthread_create(&thread, 0, listen_to_display, 0))
            pthread_detach(thread);
    }
    if (!last_beat || now_seconds() - last_beat > 0.1) {
        if (last_beat)
            front_no_beat();
        last_beat = 0;
        show();
    }
    watch_full_screen();
    if (GetForegroundWindow() != window || in_menu) { /* what is released there is not heard */
        keyboard = mouse = 0;
        app_play_nothing();
    } else if (app_play_keys(keyboard | mouse | struck)) {
        SetThreadExecutionState(ES_DISPLAY_REQUIRED);
    }
    struck = 0;
    if (over)
        say_end();
}

/* The window looks for a new picture this often, whatever it is doing: also
   while a menu is open or the window changes size. */
static _Atomic int tick_waits;

static void *beat(void *unused)
{
    HANDLE timer = CreateWaitableTimerExW(0, 0, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    for (;;) {
        LARGE_INTEGER units = {.QuadPart = -83333}; /* a 120th of a second */
        if (timer && SetWaitableTimer(timer, &units, 0, 0, 0, 0))
            WaitForSingleObject(timer, INFINITE);
        else
            Sleep(8);
        if (!tick_waits) {
            tick_waits = 1;
            PostMessageW(window, TICK, 0, 0);
        }
    }
    return 0;
}

void sys_start_again(int play)
{
    wchar_t program[1000], words[1030];
    app_before_leaving();
    _putenv_s("KH_SAVE", "");
    CloseHandle(only_one);
    GetModuleFileNameW(0, program, 1000);
    _snwprintf(words, 1030, L"\"%ls\"%ls", program, play ? L" --play" : L"");
    STARTUPINFOW how = {.cb = sizeof how};
    PROCESS_INFORMATION made;
    CreateProcessW(program, words, 0, 0, 0, 0, 0, 0, &how, &made);
    leave(0);
}

/* What a pressed key does in the menus, 0 nothing: a key that plays is not
   theirs, nor is Control's help when Control plays. */
static int shortcut(WPARAM key, LPARAM l)
{
    int control = GetKeyState(VK_CONTROL) < 0;
    if (control ? controls_key(59) || controls_key(62) || GetKeyState(VK_MENU) < 0 : controls_key(key_code(l)))
        return 0;
    if (key == VK_ESCAPE && full_screen)
        return DO_FULL;
    for (unsigned i = 0; i < sizeof shortcuts / sizeof shortcuts[0]; i++)
        if (shortcuts[i].key == (int)key && shortcuts[i].control == control)
            return shortcuts[i].command;
    return 0;
}

static LRESULT CALLBACK on_message(HWND w, UINT message, WPARAM a, LPARAM b)
{
    int down, button = mouse_button(message, a, &down);
    switch (message) {
    case TICK:
        on_tick();
        tick_waits = 0;
        return 0;
    case BEAT:
        on_beat();
        beat_waits = 0;
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        unsigned key = controls_key(key_code(b));
        int command = b & 1u << 30 ? 0 : shortcut(a, b); /* not when it repeats */
        if (message == WM_SYSKEYDOWN && a == VK_RETURN && !(b & 1u << 30) && !controls_key(58))
            command = DO_FULL; /* Alt + Return */
        if (command) {
            app_do(command, 0);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && !controls_key(59) && !controls_key(62))
            return 0;
        keyboard |= key;
        struck |= key;
        if (message == WM_SYSKEYDOWN && !key)
            break; /* the menus, Alt + F4 */
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        unsigned key = controls_key(key_code(b));
        keyboard &= ~key;
        if (message == WM_SYSKEYUP && !key)
            break;
        return 0;
    }
    case WM_SYSCHAR: /* Alt + Return; and Alt when it is a key of the game's */
        if (a == VK_RETURN || controls_key(58) || controls_key(61))
            return 0;
        break;
    case WM_LBUTTONDOWN: on_mouse(b, 1, 1); return 0;
    case WM_MOUSEMOVE:
        if (a & MK_LBUTTON)
            on_mouse(b, 1, 0);
        return 0;
    case WM_LBUTTONUP: on_mouse(b, 0, 0); return 0;
    case WM_CAPTURECHANGED:
        if (pen)
            front_pen(0, 0, 0);
        pen = 0;
        return 0;
    case WM_MOUSEWHEEL: {
        unsigned key = controls_mouse(wheel_step(a));
        if (key && app_active_pad() < 0)
            front_tap(key);
        return 0;
    }
    case WM_KILLFOCUS: keyboard = mouse = 0; return 0;
    case WM_COMMAND: app_do(LOWORD(a), 0); return 0;
    case WM_ENTERMENULOOP: case WM_ENTERSIZEMOVE: in_menu = 1; return 0;
    case WM_EXITMENULOOP: case WM_EXITSIZEMOVE: in_menu = 0; return 0;
    case WM_SYSCOMMAND:
        if ((a & 0xFFF0) == SC_SCREENSAVE || (a & 0xFFF0) == SC_MONITORPOWER)
            return 0;
        break;
    case WM_PAINT: ValidateRect(w, 0); dirty = 1; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: dirty = 1; return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)b;
        if (!full_screen)
            SetWindowPos(w, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *room = (MINMAXINFO *)b;
        room->ptMinTrackSize.x = 280;
        room->ptMinTrackSize.y = 250;
        return 0;
    }
    case WM_DEVICECHANGE: pads_changed(); return 1;
    case WM_POWERBROADCAST: on_power(a, b); return 1;
    case WM_CLOSE: case WM_ENDSESSION:
        if (message == WM_CLOSE || a)
            leave(0);
        return 0;
    }
    if (button >= 0) {
        unsigned key = controls_mouse(button);
        mouse = down ? mouse | key : mouse & ~key;
        struck |= down ? key : 0;
        return message == WM_XBUTTONDOWN || message == WM_XBUTTONUP;
    }
    return DefWindowProcW(w, message, a, b);
}

/* --- What a keyboard writes on its keys -------------------------------------- */

int sys_key_name(int code, char *out, size_t size)
{
    static const struct {
        int code;
        const char *name;
    } named[] = {{36, "Return"}, {76, "Enter (keypad)"}, {48, "Tab"},
                 {49, "Space"}, {51, "Backspace"}, {117, "Delete"}, {114, "Insert"},
                 {56, "Left Shift"}, {60, "Right Shift"}, {59, "Left Ctrl"},
                 {62, "Right Ctrl"}, {58, "Alt"}, {61, "Alt Gr"}, {110, "Menu"},
                 {123, "←"}, {124, "→"}, {125, "↓"}, {126, "↑"},
                 {115, "Home"}, {119, "End"}, {116, "Page Up"}, {121, "Page Down"},
                 {122, "F1"}, {120, "F2"}, {99, "F3"}, {118, "F4"}, {96, "F5"}, {97, "F6"},
                 {98, "F7"}, {100, "F8"}, {101, "F9"}, {109, "F10"}, {103, "F11"},
                 {111, "F12"}, {82, "0"}, {83, "1"}, {84, "2"},
                 {85, "3"}, {86, "4"}, {87, "5"},
                 {88, "6"}, {89, "7"}, {91, "8"},
                 {92, "9"}, {65, "."}, {67, "*"},
                 {69, "+"}, {75, "/"}, {78, "-"}};
    for (unsigned i = 0; i < sizeof named / sizeof named[0]; i++)
        if (named[i].code == code) {
            snprintf(out, size, code >= 65 && code <= 92 && code != 76 ? say("%s (keypad)") : "%s", say(named[i].name));
            return 1;
        }
    /* What the current layout writes on it, so that the names are those the
       player reads. */
    for (int scan = 1; scan < 0x59; scan++)
        if (key_code((LPARAM)scan << 16) == code) {
            wchar_t text[2] = {(wchar_t)(MapVirtualKeyW(MapVirtualKeyW((UINT)scan, MAPVK_VSC_TO_VK), MAPVK_VK_TO_CHAR) & 0x7FFF), 0};
            if (text[0] > ' ' && narrow(text, out, (int)size))
                return 1;
        }
    return 0;
}

/* --- The settings' window: its parts ------------------------------------------ */

enum { A_BOX = 1, A_MENU, A_SLIDER };
static HWND tabs, pages[PAGES], main_button;
static int settings_dpi = 96; /* its points for an inch of 96: less than the monitor's when that one is too low */

static int points(int n)
{
    return MulDiv(n, settings_dpi, 96);
}

/* The system's own letters. */
static HFONT letters(int kind)
{
    static HFONT fonts[3];
    static int made_for;
    if (made_for != settings_dpi)
        for (int i = 0; i < 3; i++) {
            NONCLIENTMETRICSW m = {.cbSize = sizeof m};
            SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, (UINT)settings_dpi);
            m.lfMessageFont.lfWeight = i == PLAIN ? m.lfMessageFont.lfWeight : FW_SEMIBOLD;
            m.lfMessageFont.lfHeight = i == LARGE ? m.lfMessageFont.lfHeight * 8 / 5 : m.lfMessageFont.lfHeight;
            fonts[i] = CreateFontIndirectW(&m.lfMessageFont); /* a window that has the old one keeps it */
        }
    made_for = settings_dpi;
    return fonts[kind];
}

static HWND part(HWND in, const wchar_t *kind, const char *title, DWORD style, int x, int y, int w, int h, int number, int font)
{
    HWND it = CreateWindowExW(0, kind, wide(title), WS_CHILD | WS_VISIBLE | style, points(x), points(y), points(w), points(h), in,
                              (HMENU)(INT_PTR)number, GetModuleHandleW(0), 0);
    SendMessageW(it, WM_SETFONT, (WPARAM)letters(font), 0);
    return it;
}

Part ui_page(int page)
{
    return page < 0 ? settings : pages[page];
}

Part ui_label(Part in, int x, int y, int w, int h, const char *text, int kind)
{
    return part(in, L"STATIC", text, SS_NOPREFIX | (h < 30 ? SS_ENDELLIPSIS : 0), x, y, w, h, 0, kind);
}

Part ui_button(Part in, int x, int y, int w, int h, const char *text, int command)
{
    return part(in, L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, x, y, w, h, command, PLAIN);
}

Part ui_box(Part in, int x, int y, int w, const char *text, int command)
{
    HWND it = part(in, L"BUTTON", text, BS_CHECKBOX | WS_TABSTOP, x, y, w, 22, command, PLAIN);
    SetWindowLongPtrW(it, GWLP_USERDATA, A_BOX);
    return it;
}

Part ui_menu(Part in, int x, int y, int w, int command)
{
    HWND it = part(in, L"COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x, y, w, 400, command, PLAIN);
    SetWindowLongPtrW(it, GWLP_USERDATA, A_MENU);
    return it;
}

Part ui_slider(Part in, int x, int y, int w, int command)
{
    HWND it = part(in, TRACKBAR_CLASSW, "", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, x - 8, y, w + 16, 36, command, PLAIN);
    SendMessageW(it, TBM_SETRANGE, 1, MAKELPARAM(0, 100));
    SendMessageW(it, TBM_SETPAGESIZE, 0, 10);
    SetWindowLongPtrW(it, GWLP_USERDATA, A_SLIDER);
    return it;
}

void ui_text(Part p, const char *text)
{
    wchar_t now[400];
    GetWindowTextW(p, now, 400);
    if (wcscmp(now, wide(text)))
        SetWindowTextW(p, wide(text));
}

void ui_add(Part menu, const char *text)
{
    SendMessageW(menu, CB_ADDSTRING, 0, (LPARAM)wide(text));
}

void ui_cut(Part menu, int rows)
{
    while (SendMessageW(menu, CB_GETCOUNT, 0, 0) > rows)
        SendMessageW(menu, CB_DELETESTRING, (WPARAM)rows, 0);
}

void ui_set(Part p, int value)
{
    LONG_PTR kind = GetWindowLongPtrW(p, GWLP_USERDATA);
    if (kind == A_BOX)
        SendMessageW(p, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
    else if (kind == A_MENU)
        SendMessageW(p, CB_SETCURSEL, (WPARAM)value, 0);
    else if (kind == A_SLIDER && SendMessageW(p, TBM_GETPOS, 0, 0) != value)
        SendMessageW(p, TBM_SETPOS, 1, value);
}

void ui_show(Part p, int yes)
{
    ShowWindow(p, yes ? SW_SHOW : SW_HIDE);
}

void ui_enable(Part p, int yes)
{
    if (IsWindowEnabled(p) == (yes != 0))
        return;
    if (!yes && GetFocus() == (HWND)p) /* it would keep the keys, and do nothing with them */
        SetFocus(settings);
    EnableWindow(p, yes != 0);
}

void ui_listen(void)
{
    SetFocus(settings);
}

void ui_main_button(Part p, int yes)
{
    main_button = yes ? p : 0;
    SendMessageW(p, BM_SETSTYLE, yes ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, 1);
}

static void show_page(int page)
{
    app_waiting_key(53);
    SendMessageW(tabs, TCM_SETCURSEL, (WPARAM)page, 0);
    for (int i = 0; i < PAGES; i++)
        ShowWindow(pages[i], i == page ? SW_SHOW : SW_HIDE);
}

/* The parts tell the page, which tells the window. */
static LRESULT CALLBACK on_page(HWND w, UINT message, WPARAM a, LPARAM b)
{
    if (message == WM_COMMAND || message == WM_HSCROLL)
        return SendMessageW(GetParent(w), message, a, b);
    return DefWindowProcW(w, message, a, b);
}

static HWND picked; /* the menu whose choice was not told yet */
static int row_before;

static LRESULT CALLBACK on_settings(HWND w, UINT message, WPARAM a, LPARAM b)
{
    int number = LOWORD(a), what = HIWORD(a);
    switch (message) {
    case DROP:
        DestroyWindow(w);
        if (settings) /* it was under this one */
            RedrawWindow(settings, 0, 0, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    case PICKED: /* in a list still open, the arrows only go through it */
        if (picked == (HWND)b && !SendMessageW(picked, CB_GETDROPPEDSTATE, 0, 0)) {
            picked = 0;
            app_do(number, (int)SendMessageW((HWND)b, CB_GETCURSEL, 0, 0));
        }
        return 0;
    case WM_CLOSE: app_do(app_playing ? DO_CLOSE : DO_QUIT, 0); return 0;
    case WM_HSCROLL:
        if (b)
            app_do(GetDlgCtrlID((HWND)b), (int)SendMessageW((HWND)b, TBM_GETPOS, 0, 0));
        return 0;
    case WM_NOTIFY:
        if (((const NMHDR *)b)->code == TCN_SELCHANGE)
            show_page((int)SendMessageW(tabs, TCM_GETCURSEL, 0, 0));
        return 0;
    case WM_COMMAND:
        if (!b && number == IDOK && main_button && IsWindowEnabled(main_button)) /* Return */
            app_do(GetDlgCtrlID(main_button), 0);
        else if (!b && number == IDCANCEL && app_playing) /* Escape */
            app_do(DO_CLOSE, 0);
        else if (b && (what == CBN_SELCHANGE || what == CBN_CLOSEUP) && GetWindowLongPtrW((HWND)b, GWLP_USERDATA) == A_MENU) {
            picked = what == CBN_SELCHANGE ? (HWND)b : picked;
            PostMessageW(w, PICKED, (WPARAM)number, b);
        } else if (b && what == CBN_DROPDOWN) {
            row_before = (int)SendMessageW((HWND)b, CB_GETCURSEL, 0, 0);
        } else if (b && what == CBN_SELENDCANCEL && picked == (HWND)b) { /* Escape */
            picked = 0;
            SendMessageW((HWND)b, CB_SETCURSEL, (WPARAM)row_before, 0);
        }
        else if (b && what == BN_CLICKED)
            app_do(number, 0);
        return 0;
    }
    return DefWindowProcW(w, message, a, b);
}

/* Before the game it is alone; during it, it stays over the game's window. */
void ui_make_settings(const char *title, const char *const names[PAGES], int is_first)
{
    HINSTANCE program = GetModuleHandleW(0);
    WNDCLASSW c = {.lpfnWndProc = on_settings, .hInstance = program, .lpszClassName = L"RecodedSettings", .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1),
                   .hCursor = LoadCursorW(0, IDC_ARROW), .hIcon = LoadIconW(program, MAKEINTRESOURCEW(1))};
    RegisterClassW(&c);
    c.lpfnWndProc = on_page;
    c.lpszClassName = L"RecodedPage";
    RegisterClassW(&c);
    MONITORINFO m = {.cbSize = sizeof m};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m);
    int dpi = (int)GetDpiForWindow(window), room = m.rcWork.bottom - m.rcWork.top;
    DWORD style = is_first ? WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX : WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT edge = {0, 0, 0, 0};
    AdjustWindowRectExForDpi(&edge, style, 0, 0, (UINT)dpi);
    room -= edge.bottom - edge.top;
    settings_dpi = MulDiv(SETTINGS_HIGH, dpi, 96) > room && room > 300 ? room * 96 / SETTINGS_HIGH : dpi;
    int w = points(SETTINGS_WIDE) + edge.right - edge.left, h = points(SETTINGS_HIGH) + edge.bottom - edge.top;
    settings = CreateWindowExW(is_first ? WS_EX_APPWINDOW : 0, L"RecodedSettings", wide(title), style, m.rcWork.left, m.rcWork.top, w, h, is_first ? 0 : window, 0, program, 0);
    HWND icon = part(settings, L"STATIC", "", SS_ICON | SS_REALSIZECONTROL, 14, 10, 64, 64, 0, PLAIN);
    SendMessageW(icon, STM_SETICON, (WPARAM)LoadImageW(program, MAKEINTRESOURCEW(1), IMAGE_ICON, points(64), points(64), LR_SHARED), 0);
    tabs = part(settings, WC_TABCONTROLW, "", WS_TABSTOP | WS_CLIPSIBLINGS, PAGE_X, PAGE_Y, PAGE_WIDE, PAGE_HIGH, 99, PLAIN);
    RECT inside = {points(PAGE_X), points(PAGE_Y), points(PAGE_X + PAGE_WIDE), points(PAGE_Y + PAGE_HIGH)};
    for (int i = 0; i < PAGES; i++) {
        TCITEMW item = {.mask = TCIF_TEXT, .pszText = wide(names[i])};
        SendMessageW(tabs, TCM_INSERTITEMW, (WPARAM)i, (LPARAM)&item);
    }
    SendMessageW(tabs, TCM_ADJUSTRECT, 0, (LPARAM)&inside);
    for (int i = 0; i < PAGES; i++) {
        pages[i] = CreateWindowExW(WS_EX_CONTROLPARENT, L"RecodedPage", L"", WS_CHILD | WS_CLIPCHILDREN, inside.left, inside.top,
                                   inside.right - inside.left, inside.bottom - inside.top, settings, 0, program, 0);
        SetWindowPos(pages[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static int moved; /* where the launcher that this one follows was */
static POINT was_at;

/* The launcher is in the middle; during the game, the window is beside the
   game's, as far as there is room. */
static void place_settings(void)
{
    MONITORINFO m = {.cbSize = sizeof m};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m);
    RECT it, room = m.rcWork, by = room;
    GetWindowRect(settings, &it);
    int w = it.right - it.left, h = it.bottom - it.top;
    if (app_playing)
        GetWindowRect(window, &by);
    int x = !app_playing ? (by.left + by.right - w) / 2 : room.right - by.right >= by.left - room.left ? by.right : by.left - w;
    int y = (by.top + by.bottom - h) / 2;
    x = x + w > room.right ? room.right - w : x;
    y = y + h > room.bottom ? room.bottom - h : y;
    if (moved && !app_playing) {
        SetWindowPos(settings, 0, was_at.x, was_at.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    SetWindowPos(settings, 0, x < room.left ? room.left : x, y < room.top ? room.top : y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void ui_show_settings(int page)
{
    show_page(page);
    if (!IsWindowVisible(settings))
        place_settings();
    ShowWindow(settings, IsIconic(settings) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(settings);
    if (main_button)
        SetFocus(main_button);
}

void ui_hide_settings(void)
{
    ShowWindow(settings, SW_HIDE);
    SetActiveWindow(window);
}

/* It goes once the click that asked for it is over, and until then stays under
   the next one. */
void ui_drop_settings(void)
{
    HWND old = settings;
    RECT it;
    settings = main_button = 0;
    if (!old)
        return;
    if (app_playing)
        ShowWindow(old, SW_HIDE);
    moved = !IsIconic(old) && GetWindowRect(old, &it);
    was_at = (POINT){it.left, it.top};
    PostMessageW(old, DROP, 0, 0);
}

/* A message for any part of the window while a key is being chosen: whether it
   answers it. The pointer is on the button just clicked, so they come there. */
static int answers_choice(const MSG *m)
{
    int down, button = mouse_button(m->message, m->wParam, &down);
    if (!settings || !app_waits() || (m->hwnd != settings && !IsChild(settings, m->hwnd)))
        return 0;
    if (m->message == WM_MOUSEWHEEL)
        button = wheel_step(m->wParam), down = 1;
    if (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) {
        app_waiting_key(key_code(m->lParam));
        return m->message == WM_KEYDOWN || m->wParam != VK_F4;
    }
    if (button >= 0 && down)
        app_waiting_mouse(button);
    return m->message == WM_MOUSEWHEEL || button >= 0 || m->message == WM_KEYUP || m->message == WM_SYSKEYUP || m->message == WM_CHAR;
}

/* ---------------------------------------------------------------------------- */

/* The rhythm of the game must not depend on whether Windows wants to spare the
   battery. */
static void ask_for_full_speed(void)
{
    struct {
        ULONG version, control, state;
    } wanted = {1, 1 | 4 /* speed, exactness of the clock */, 0};
    BOOL(WINAPI * set)(HANDLE, int, void *, DWORD) = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    if (set)
        set(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &wanted, sizeof wanted);
    timeBeginPeriod(1);
}

/* The game begins: its window comes. */
void sys_play(void)
{
    if (!getenv("KH_SAVE")) {
        app_first_save();
        set_variable("KH_SAVE", app_save, 1);
    }
    set_clock();
    sys_menus();
    fit_window(1);
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    front_start();
    start_thread(play, 16u << 20);
    start_thread(getenv("KH_WINDOW_SOUND") ? listen_to_file : play_sound, 1u << 20);
}

/* The window of the one already running comes to the front. */
static void show_other(void)
{
    for (int i = 0; i < 20; i++, Sleep(100)) { /* it may still be starting */
        HWND first = FindWindowW(L"RecodedSettings", 0), game = FindWindowW(L"Recoded", 0);
        HWND other = game && IsWindowVisible(game) ? game : first;
        if (!other || !IsWindowVisible(other))
            continue;
        if (IsIconic(other))
            ShowWindow(other, SW_RESTORE);
        SetForegroundWindow(other);
        return;
    }
}

int main(void)
{
    setlocale(LC_CTYPE, ".UTF-8"); /* the names of files that go through the environment */
    HINSTANCE program = GetModuleHandleW(0);
    window_thread = GetCurrentThreadId();
    only_one = CreateMutexW(0, 0, L"Recoded-one-at-a-time");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        show_other();
        return 0;
    }
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX some = {sizeof some, ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&some);
    find_places();
    open_log();
    app_read_choices();
    int play_now = read_words();
    ask_for_full_speed();
    sys_words();
    WNDCLASSW c = {.lpfnWndProc = on_message, .hInstance = program, .lpszClassName = L"Recoded",
                   .hCursor = LoadCursorW(0, IDC_ARROW), .hIcon = LoadIconW(program, MAKEINTRESOURCEW(1)),
                   .hbrBackground = GetStockObject(BLACK_BRUSH)};
    RegisterClassW(&c);
    window = CreateWindowExW(0, L"Recoded", wide(TITLE), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 540, 840, 0, bar, program, 0);
    if (!window)
        return 1;
    pads_changed();
    hear_power();
    if (play_now)
        app_do(DO_PLAY, 0);
    if (!app_playing)
        app_open_settings(PAGE_PICTURE);
    start_thread(beat, 1u << 20);
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) {
        if (answers_choice(&m) || (settings && m.hwnd != window && IsDialogMessageW(settings, &m)))
            continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    leave(0);
    return 0;
}
