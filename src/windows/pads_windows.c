/*
 * The game controllers on Windows. Those made for the Xbox, and the many that
 * answer as one, are read through XInput. The others are read directly, by the
 * reports they send (HID): Sony's, Nintendo's and any that describes its
 * buttons, with the list of known ones in pads.txt.
 *
 * All of this is the window's thread's.
 */
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>
#include <xinput.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pad_reports.h"
#include "pads.h"

enum { SONY = 0x054C, NINTENDO = 0x057E, PRO = 0x2009, JOY_L = 0x2006, JOY_R = 0x2007 };
enum { MOST = 8, VALUES = 40, REPORT = 1024 };

typedef struct {
    int id;         /* 0: this place is free */
    int slot;       /* XInput's number, -1 when it is read directly */
    char name[100];
    unsigned maker, model;
    PadState now;

    /* read directly */
    wchar_t path[400];
    HANDLE file, done;
    OVERLAPPED reading;
    int waits;      /* a read is under way */
    unsigned char report[REPORT];
    PHIDP_PREPARSED_DATA about;
    HIDP_CAPS caps;
    HIDP_VALUE_CAPS values[VALUES]; /* the axes in their order, then the cross */
    int value_count, has_hat;
    RawPad raw;
    PadMap map;
    int own_reports; /* it sends those of pad_nintendo_report */
    unsigned reports; /* for reports */
} Pad;
static Pad pads[MOST];
static int next_id = 1;
static int order[MOST], count; /* those to show */

/* --- XInput ------------------------------------------------------------------ */

static DWORD(WINAPI *xinput)(DWORD, XINPUT_STATE *);

static Pad *free_place(void)
{
    for (int i = 0; i < MOST; i++)
        if (!pads[i].id) {
            memset(&pads[i], 0, sizeof pads[i]);
            pads[i].id = next_id++;
            return &pads[i];
        }
    return 0;
}

static double stick(int v)
{
    return v < -32767 ? -1 : v / 32767.0;
}

static int read_xinput(Pad *p)
{
    static const struct {
        WORD bit;
        char button;
    } buttons[] = {{XINPUT_GAMEPAD_A, 0}, {XINPUT_GAMEPAD_B, 1}, {XINPUT_GAMEPAD_X, 2}, {XINPUT_GAMEPAD_Y, 3},
                   {XINPUT_GAMEPAD_LEFT_SHOULDER, 4}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, 5}, {XINPUT_GAMEPAD_START, 8},
                   {XINPUT_GAMEPAD_BACK, 9}, {XINPUT_GAMEPAD_LEFT_THUMB, 10}, {XINPUT_GAMEPAD_RIGHT_THUMB, 11},
                   {XINPUT_GAMEPAD_DPAD_UP, PAD_CROSS}, {XINPUT_GAMEPAD_DPAD_DOWN, PAD_CROSS + 1},
                   {XINPUT_GAMEPAD_DPAD_LEFT, PAD_CROSS + 2}, {XINPUT_GAMEPAD_DPAD_RIGHT, PAD_CROSS + 3}};
    XINPUT_STATE is;
    if (xinput((DWORD)p->slot, &is))
        return 0;
    p->reports = is.dwPacketNumber;
    memset(&p->now, 0, sizeof p->now);
    for (unsigned i = 0; i < sizeof buttons / sizeof buttons[0]; i++)
        if (is.Gamepad.wButtons & buttons[i].bit)
            p->now.buttons |= 1u << buttons[i].button;
    p->now.buttons |= (is.Gamepad.bLeftTrigger > 60 ? 1u << 6 : 0) | (is.Gamepad.bRightTrigger > 60 ? 1u << 7 : 0);
    p->now.x[0] = stick(is.Gamepad.sThumbLX);
    p->now.y[0] = stick(is.Gamepad.sThumbLY);
    p->now.x[1] = stick(is.Gamepad.sThumbRX);
    p->now.y[1] = stick(is.Gamepad.sThumbRY);
    return 1;
}

/* To ask for one that is not there takes time: one place at a time. */
static void look_for_xinput(int slot)
{
    XINPUT_STATE is;
    static int tried;
    if (!tried) {
        HMODULE library = LoadLibraryW(L"xinput1_4.dll");
        library = library ? library : LoadLibraryW(L"xinput9_1_0.dll");
        xinput = library ? (void *)GetProcAddress(library, "XInputGetState") : 0;
        tried = 1;
    }
    for (int i = 0; i < MOST; i++)
        if (pads[i].id && pads[i].slot == slot)
            return;
    if (!xinput || xinput((DWORD)slot, &is))
        return;
    Pad *p = free_place();
    if (!p)
        return;
    p->slot = slot;
    snprintf(p->name, sizeof p->name, "%s", SAY("Xbox controller", "Manette Xbox"));
    fprintf(stderr, "kh_eu: controller: XInput %d\n", slot);
}

/* --- Read directly ------------------------------------------------------------- */

static void close_pad(Pad *p)
{
    if (p->slot < 0) {
        CancelIoEx(p->file, 0);
        if (p->waits) { /* the system still writes in this place until then */
            DWORD n;
            GetOverlappedResult(p->file, &p->reading, &n, TRUE);
        }
        CloseHandle(p->file);
        CloseHandle(p->done);
        if (p->about)
            HidD_FreePreparsedData(p->about);
    }
    fprintf(stderr, "kh_eu: controller gone: %s\n", p->name);
    p->id = 0;
}

/* The list of known controllers is in the program (recoded.rc). */
static const char *known(unsigned long *size)
{
    HRSRC at = FindResourceW(0, MAKEINTRESOURCEW(2), (LPCWSTR)RT_RCDATA);
    HGLOBAL it = at ? LoadResource(0, at) : 0;
    *size = it ? SizeofResource(0, at) : 0;
    return it ? LockResource(it) : 0;
}

static int by_usage(const void *a, const void *b)
{
    const HIDP_VALUE_CAPS *x = a, *y = b;
    int u = x->UsagePage * 0x10000 + x->Range.UsageMin, v = y->UsagePage * 0x10000 + y->Range.UsageMin;
    return u - v;
}

/* The axes in the order of the list: X Y Z Rx Ry Rz, sliders; then pedals,
   as some triggers call themselves. */
static void learn_values(Pad *p)
{
    HIDP_VALUE_CAPS all[VALUES];
    USHORT n = VALUES;
    int axes = 0, hat = -1;
    if (HidP_GetValueCaps(HidP_Input, all, &n, p->about) != HIDP_STATUS_SUCCESS)
        n = 0;
    for (int i = 0; i < n && axes < RAW_AXES; i++) {
        int first = all[i].Range.UsageMin, last = all[i].IsRange ? all[i].Range.UsageMax : first, is_axis = 0;
        for (int usage = first; usage <= last && axes < RAW_AXES; usage++) {
            is_axis = (all[i].UsagePage == 1 && usage >= 0x30 && usage <= 0x38) || (all[i].UsagePage == 2 && (usage == 0xC4 || usage == 0xC5));
            if (all[i].UsagePage == 1 && usage == 0x39)
                hat = i;
            if (!is_axis)
                continue;
            p->values[axes] = all[i];
            p->values[axes++].Range.UsageMin = (USAGE)usage;
        }
    }
    qsort(p->values, (size_t)axes, sizeof p->values[0], by_usage);
    p->raw.axes = p->value_count = axes;
    if (hat >= 0)
        p->values[p->value_count++] = all[hat];
    p->has_hat = hat >= 0;
}

static int tell(Pad *p, const unsigned char *data, unsigned n)
{
    unsigned char out[REPORT] = {0};
    unsigned size = p->caps.OutputReportByteLength;
    OVERLAPPED writing = {.hEvent = CreateEventW(0, 1, 0, 0)};
    DWORD sent = 0;
    if (size < n || size > sizeof out) {
        CloseHandle(writing.hEvent);
        return 0;
    }
    memcpy(out, data, n);
    if (!WriteFile(p->file, out, size, 0, &writing) && GetLastError() == ERROR_IO_PENDING
        && WaitForSingleObject(writing.hEvent, 100) != WAIT_OBJECT_0)
        CancelIoEx(p->file, &writing);
    int fine = GetOverlappedResult(p->file, &writing, &sent, TRUE);
    CloseHandle(writing.hEvent);
    return fine;
}

/* Nintendo's say little until they are asked: by cable to speak at all, then
   for their full report. */
static void wake_nintendo(Pad *p)
{
    static const unsigned char cable[4][2] = {{0x80, 2}, {0x80, 3}, {0x80, 2}, {0x80, 4}};
    static const unsigned char full[12] = {1, 0, 0, 1, 0x40, 0x40, 0, 1, 0x40, 0x40, 3, 0x30};
    if (p->caps.OutputReportByteLength > 60) /* by cable */
        for (int i = 0; i < 4; i++) {
            tell(p, cable[i], 2);
            Sleep(20);
        }
    if (!tell(p, full, sizeof full))
        fprintf(stderr, "kh_eu: controller: %s does not listen (error %lu)\n", p->name, GetLastError());
}

static void open_pad(const wchar_t *path)
{
    HIDD_ATTRIBUTES who = {.Size = sizeof who};
    PHIDP_PREPARSED_DATA about = 0;
    HIDP_CAPS caps;
    wchar_t name[128] = L"";
    /* Without asking to read: keyboards and mice are Windows's own. */
    HANDLE file = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (file == INVALID_HANDLE_VALUE)
        return;
    int fine = HidD_GetAttributes(file, &who) && HidD_GetPreparsedData(file, &about);
    if (fine)
        fine = HidP_GetCaps(about, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage == 1 && (caps.Usage == 4 || caps.Usage == 5)
               && caps.InputReportByteLength <= REPORT;
    if (!HidD_GetProductString(file, name, sizeof name - sizeof name[0]))
        name[0] = 0;
    CloseHandle(file);
    if (!fine) {
        if (about)
            HidD_FreePreparsedData(about);
        return;
    }
    int writes = 1;
    file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
    if (file == INVALID_HANDLE_VALUE) {
        writes = 0;
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
    }
    Pad *p = file == INVALID_HANDLE_VALUE ? 0 : free_place();
    if (!p) {
        fprintf(stderr, "kh_eu: controller %04x:%04x cannot be read (error %lu)\n", who.VendorID, who.ProductID, GetLastError());
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        HidD_FreePreparsedData(about);
        return;
    }
    p->slot = -1;
    p->file = file;
    p->about = about;
    p->caps = caps;
    p->maker = who.VendorID;
    p->model = who.ProductID;
    p->done = CreateEventW(0, 1, 0, 0);
    wcsncpy(p->path, path, sizeof p->path / sizeof p->path[0] - 1);
    learn_values(p);
    unsigned long size;
    const char *list = known(&size);
    char listed[100] = "";
    int found = list && pad_map_find(list, size, p->maker, p->model, &p->map, listed, sizeof listed);
    if (!found)
        pad_map_guess(&p->map, p->raw.axes, p->has_hat);
    if (found && (p->maker == SONY || p->maker == NINTENDO)) /* they call themselves "Wireless Controller" */
        snprintf(p->name, sizeof p->name, "%s", listed);
    else if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, p->name, sizeof p->name, 0, 0) || !p->name[0])
        snprintf(p->name, sizeof p->name, "%s", found ? listed : SAY("Controller", "Manette"));
    if (p->maker == NINTENDO && (p->model == PRO || p->model == JOY_L || p->model == JOY_R) && writes)
        wake_nintendo(p);
    fprintf(stderr, "kh_eu: controller: %s, %04x:%04x version %x, %s, %d axes%s, reports of %u and %u bytes%s\n", p->name, p->maker, p->model,
            who.VersionNumber, found ? listed : "not in the list", p->raw.axes, p->has_hat ? ", cross" : "", caps.InputReportByteLength,
            caps.OutputReportByteLength, writes ? "" : ", read only");
}

static void look_for_others(void)
{
    GUID kind;
    HidD_GetHidGuid(&kind);
    HDEVINFO all = SetupDiGetClassDevsW(&kind, 0, 0, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (all == INVALID_HANDLE_VALUE)
        return;
    SP_DEVICE_INTERFACE_DATA one = {.cbSize = sizeof one};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(all, 0, &kind, i, &one); i++) {
        union {
            SP_DEVICE_INTERFACE_DETAIL_DATA_W detail;
            wchar_t room[600];
        } u;
        u.detail.cbSize = sizeof u.detail;
        if (!SetupDiGetDeviceInterfaceDetailW(all, &one, &u.detail, sizeof u, 0, 0))
            continue;
        const wchar_t *path = u.detail.DevicePath;
        int have = wcsstr(path, L"&ig_") || wcsstr(path, L"&IG_"); /* those XInput reads */
        for (int k = 0; k < MOST; k++)
            have |= pads[k].id && pads[k].slot < 0 && !_wcsicmp(pads[k].path, path);
        if (!have)
            open_pad(path);
    }
    SetupDiDestroyDeviceInfoList(all);
}

static void take_report(Pad *p, unsigned size)
{
    static const unsigned char hats[8] = {1, 3, 2, 6, 4, 12, 8, 9}; /* clockwise from up */
    p->reports++;
    if (p->maker == NINTENDO && pad_nintendo_report(p->report, size, &p->now)) {
        p->own_reports = 1;
        return;
    }
    if (p->maker == SONY && pad_sony_report(p->report, size, p->model, &p->now))
        return;
    if (p->own_reports)
        return; /* an answer, between those */
    USAGE pressed[128];
    ULONG n = 128;
    int spoke = 0; /* a report may be about something else */
    if (HidP_GetUsages(HidP_Input, 9, 0, pressed, &n, p->about, (PCHAR)p->report, p->caps.InputReportByteLength) == HIDP_STATUS_SUCCESS) {
        p->raw.buttons = 0;
        for (ULONG i = 0; i < n; i++)
            if (pressed[i] >= 1 && pressed[i] <= 64)
                p->raw.buttons |= 1ull << (pressed[i] - 1);
        spoke = 1;
    }
    for (int i = 0; i < p->value_count; i++) {
        const HIDP_VALUE_CAPS *v = &p->values[i];
        ULONG is;
        if (HidP_GetUsageValue(HidP_Input, v->UsagePage, 0, i < p->raw.axes ? v->Range.UsageMin : 0x39, &is, p->about, (PCHAR)p->report,
                               p->caps.InputReportByteLength) != HIDP_STATUS_SUCCESS)
            continue;
        long long low = v->LogicalMin, high = v->LogicalMax, value = is;
        if (low < 0 && v->BitSize < 32 && is >> (v->BitSize - 1) & 1)
            value -= 1ll << v->BitSize;
        if (high <= low) /* some write 65535 where -1 is read */
            low = 0, high = (1ll << (v->BitSize < 32 ? v->BitSize : 32)) - 1;
        spoke = 1;
        if (i < p->raw.axes) {
            double at = (double)(value - low) / (double)(high - low) * 2 - 1;
            p->raw.axis[i] = at < -1 ? -1 : at > 1 ? 1 : at;
        } else {
            long long way = value - low;
            if (high - low == 3)
                way *= 2;
            p->raw.hat = way >= 0 && way < 8 ? hats[way] : 0;
        }
    }
    if (spoke)
        p->now = pad_map_apply(&p->map, &p->raw);
}

/* Every report that came since the last time; 0 when it is gone. */
static int read_direct(Pad *p)
{
    for (int i = 0; i < 100; i++) {
        DWORD n = 0;
        if (!p->waits) {
            memset(&p->reading, 0, sizeof p->reading);
            p->reading.hEvent = p->done;
            ResetEvent(p->done);
            if (!ReadFile(p->file, p->report, p->caps.InputReportByteLength, 0, &p->reading) && GetLastError() != ERROR_IO_PENDING)
                return 0;
            p->waits = 1;
        }
        if (!GetOverlappedResult(p->file, &p->reading, &n, FALSE)) {
            if (GetLastError() == ERROR_IO_INCOMPLETE)
                return 1;
            p->waits = 0;
            return 0;
        }
        p->waits = 0;
        if (n)
            take_report(p, n);
    }
    return 1;
}

/* ---------------------------------------------------------------------------- */

static int look_in; /* ticks before looking again: Windows says it several times, often too early */

void pads_changed(void)
{
    look_in = 40;
}

static Pad *other_joycon(const Pad *p)
{
    for (int i = 0; i < MOST; i++)
        if (pads[i].id && pads[i].maker == NINTENDO && p->maker == NINTENDO
            && ((p->model == JOY_L && pads[i].model == JOY_R) || (p->model == JOY_R && pads[i].model == JOY_L)))
            return &pads[i];
    return 0;
}

void pads_read(void)
{
    static int ticks;
    ticks++;
    if (look_in && --look_in % 200 == 0 && look_in < 400) {
        static int again;
        look_for_others();
        for (int i = 0; i < 4; i++)
            look_for_xinput(i);
        again = !again; /* and once more a little later */
        look_in = again ? 200 : 0;
    }
    if (ticks % 120 == 0)
        look_for_xinput(ticks / 120 % 4);
    count = 0;
    for (int i = 0; i < MOST; i++) {
        if (!pads[i].id)
            continue;
        if (!(pads[i].slot < 0 ? read_direct(&pads[i]) : read_xinput(&pads[i])))
            close_pad(&pads[i]);
    }
    for (int i = 0; i < MOST; i++) /* two Joy-Cons are one controller */
        if (pads[i].id && !(pads[i].maker == NINTENDO && pads[i].model == JOY_R && other_joycon(&pads[i])))
            order[count++] = i;
}

int pads_count(void)
{
    return count;
}

int pads_id(int i)
{
    return pads[order[i]].id;
}

const char *pads_name(int i)
{
    const Pad *p = &pads[order[i]];
    return other_joycon(p) ? "Joy-Con (L+R)" : p->name;
}

PadState pads_state(int i)
{
    const Pad *p = &pads[order[i]], *q = other_joycon(p);
    PadState now = p->now;
    if (q) {
        now.buttons |= q->now.buttons;
        now.x[1] = q->now.x[1];
        now.y[1] = q->now.y[1];
    }
    return now;
}

const char *pads_button_name(int i, int button)
{
    static const char *const xbox[PAD_REAL_BUTTONS] = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Menu", "View"};
    static const char *const sony[PAD_REAL_BUTTONS] = {"✕", "○", "□", "△", "L1", "R1", "L2", "R2", "Options", "Share"};
    static const char *const nintendo[PAD_REAL_BUTTONS] = {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "+", "−"};
    const Pad *p = &pads[order[i]];
    if (button < 0 || button >= PAD_REAL_BUTTONS)
        return 0;
    if (p->slot >= 0)
        return xbox[button];
    if (p->maker == SONY)
        return button == 9 && p->model != 0x05C4 && p->model != 0x09CC ? "Create" : sony[button];
    return p->maker == NINTENDO && p->own_reports ? nintendo[button] : 0;
}

int pads_say(int i, char *out, unsigned size)
{
    const Pad *p = &pads[order[i]];
    PadState now = pads_state(i);
    int n = snprintf(out, size, "%s %04x:%04x%s, %u reports: %06x %.2f %.2f %.2f %.2f, raw %llx", pads_name(i), p->maker, p->model,
                     p->slot >= 0 ? " XInput" : "", p->reports, now.buttons, now.x[0], now.y[0], now.x[1], now.y[1], p->raw.buttons);
    return n < (int)size ? n : (int)size - 1;
}
