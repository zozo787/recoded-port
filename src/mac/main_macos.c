/*
 * The Mac application: a window with the two screens, the keyboard, a game
 * controller, the mouse as the stylus (its other buttons and its wheel can be
 * keys), the sound. What it does is app.c's, as on Windows (../windows/main_windows.c);
 * here is how a Mac does it.
 *
 * It is plain C and needs no Apple SDK: the system's frameworks are opened
 * when the program starts and called through the Objective-C runtime, so the
 * application can be made on any machine (CMakeLists.txt,
 * src/mac/mac_app.py).
 *
 * The window belongs to the main thread, as macOS asks; the game runs on
 * another one (front.c passes things between them).
 *
 * Files: ~/Library/Application Support/Recoded has the save (recoded.sav) and
 * the player's choices (settings.txt); ~/Library/Logs/Recoded.log is the journal
 * (../journal.h).
 */
#include "app.h"
#include "journal.h"
#include "runtime_native.h"
#include "update.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#include <time.h>
#include <unistd.h>

/* --- Objective-C from C ----------------------------------------------------- */

typedef void *id;
typedef void *SEL;
#if defined(__APPLE__) && defined(__aarch64__)
typedef _Bool Bool;
#define BOOL_CODE "B"
#else
typedef signed char Bool;
#define BOOL_CODE "c"
#endif

static id (*get_class)(const char *name);
static SEL (*selector)(const char *name);
static id (*new_class)(id parent, const char *name, size_t extra);
static Bool (*add_method)(id cls, SEL name, void *code, const char *types);
static void (*use_class)(id cls);
static id (*autorelease_push)(void);
static void (*autorelease_pop)(id);
#if !defined(__APPLE__)
static void *(*lookup)(id object, SEL name); /* GNUstep, to try the window on Linux */
#define CODE(o, s, plain) (lookup(o, s))
#else
static void *send, *send_rect;
#define CODE(o, s, plain) (plain)
#endif

/* SENDn(result type, object, "message:", n arguments): each argument has the
   exact type the method takes. A message to nothing gives 0, as usual. */
#define T(a) __typeof__(a)
#define SEND0(R, o, n)                                                                                                 \
    ({ id o_ = (o); SEL s_ = selector(n); ((R(*)(id, SEL))CODE(o_, s_, send))(o_, s_); })
#define SEND1(R, o, n, a)                                                                                              \
    ({ id o_ = (o); SEL s_ = selector(n); ((R(*)(id, SEL, T(a)))CODE(o_, s_, send))(o_, s_, a); })
#define SEND2(R, o, n, a, b)                                                                                           \
    ({ id o_ = (o); SEL s_ = selector(n); ((R(*)(id, SEL, T(a), T(b)))CODE(o_, s_, send))(o_, s_, a, b); })
#define SEND3(R, o, n, a, b, c)                                                                                        \
    ({ id o_ = (o); SEL s_ = selector(n); ((R(*)(id, SEL, T(a), T(b), T(c)))CODE(o_, s_, send))(o_, s_, a, b, c); })
#define SEND4(R, o, n, a, b, c, d)                                                                                     \
    ({ id o_ = (o); SEL s_ = selector(n);                                                                              \
       ((R(*)(id, SEL, T(a), T(b), T(c), T(d)))CODE(o_, s_, send))(o_, s_, a, b, c, d); })
#define SEND5(R, o, n, a, b, c, d, e)                                                                                  \
    ({ id o_ = (o); SEL s_ = selector(n);                                                                              \
       ((R(*)(id, SEL, T(a), T(b), T(c), T(d), T(e)))CODE(o_, s_, send))(o_, s_, a, b, c, d, e); })
#define RECT(o, n)                                                                                                     \
    ({ id o_ = (o); SEL s_ = selector(n); ((Rect(*)(id, SEL))CODE(o_, s_, send_rect))(o_, s_); })
#define NEW(c) SEND0(id, SEND0(id, get_class(c), "alloc"), "init")
#define YES ((Bool)1)
#define NO ((Bool)0)

static int understands(id o, const char *message)
{
    return o && SEND1(Bool, o, "respondsToSelector:", selector(message));
}

static id string(const char *s)
{
    return SEND1(id, get_class("NSString"), "stringWithUTF8String:", s);
}

static void add_to(id cls, const char *name, void *code, const char *types)
{
    add_method(cls, selector(name), code, types);
}

static void *must(void *library, const char *name)
{
    void *p = library ? dlsym(library, name) : 0;
    if (!p)
        p = dlsym(RTLD_DEFAULT, name);
    if (!p) {
        fprintf(stderr, "kh_eu: this system has no %s\n", name);
        exit(1);
    }
    return p;
}

#define FRAMEWORKS "/System/Library/Frameworks/"
static void *framework(const char *path)
{
    void *library = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!library)
        journal_note("%s", dlerror());
    return library;
}

/* CoreGraphics */
static id (*provider_new)(void *info, const void *data, size_t size, void (*release)(void *, const void *, size_t));
static void (*provider_release)(id);
static id (*image_new)(size_t w, size_t h, size_t bits, size_t pixel_bits, size_t row, id space, uint32_t info, id provider,
                       const double *decode, Bool interpolate, int intent);
static void (*image_release)(id);
static id color_space;

static void open_system(void)
{
#if defined(__APPLE__)
    void *objc = framework("/usr/lib/libobjc.A.dylib");
    framework(FRAMEWORKS "Foundation.framework/Foundation");
    framework(FRAMEWORKS "AppKit.framework/AppKit");
    framework(FRAMEWORKS "QuartzCore.framework/QuartzCore");
    framework(FRAMEWORKS "GameController.framework/GameController");
    void *graphics = framework(FRAMEWORKS "CoreGraphics.framework/CoreGraphics");
    send = must(objc, "objc_msgSend");
#if defined(__x86_64__)
    send_rect = must(objc, "objc_msgSend_stret"); /* structures of more than two registers */
#else
    send_rect = send;
#endif
    autorelease_push = must(objc, "objc_autoreleasePoolPush");
    autorelease_pop = must(objc, "objc_autoreleasePoolPop");
    provider_new = must(graphics, "CGDataProviderCreateWithData");
    provider_release = must(graphics, "CGDataProviderRelease");
    image_new = must(graphics, "CGImageCreate");
    image_release = must(graphics, "CGImageRelease");
    id (*space_named)(id) = must(graphics, "CGColorSpaceCreateWithName");
    color_space = space_named(*(id *)must(graphics, "kCGColorSpaceSRGB"));
#else
    void *objc = framework("libobjc.so.4");
    framework("libgnustep-gui.so.0.30");
    lookup = must(objc, "objc_msg_lookup");
#endif
    get_class = must(objc, "objc_getClass");
    selector = must(objc, "sel_registerName");
    new_class = must(objc, "objc_allocateClassPair");
    add_method = must(objc, "class_addMethod");
    use_class = must(objc, "objc_registerClassPair");
}

/* --- Words ------------------------------------------------------------------ */

int sys_language(void)
{
    id wanted = SEND0(id, get_class("NSLocale"), "preferredLanguages");
    return SEND0(unsigned long, wanted, "count") ? language_of(SEND0(const char *, SEND1(id, wanted, "objectAtIndex:", 0ul), "UTF8String")) : 0;
}

int sys_asking;

int sys_ask(const char *title, const char *more, const char *yes, const char *no)
{
    id alert = NEW("NSAlert");
    SEND1(void, alert, "setMessageText:", string(title));
    SEND1(void, alert, "setInformativeText:", string(more));
    SEND1(id, alert, "addButtonWithTitle:", string(yes));
    if (no)
        SEND1(id, alert, "addButtonWithTitle:", string(no));
    sys_asking++;
    long pressed = SEND0(long, alert, "runModal");
    sys_asking--;
    return pressed == 1000; /* the first button */
}

/* --- Files ------------------------------------------------------------------ */

static void find_places(void)
{
    const char *home = getenv("HOME");
    char support[700], logs[700], log[800];
    if (!home)
        home = "/tmp";
    journal_home(home);
    snprintf(support, sizeof support, "%s/Library/Application Support/Recoded", home);
    snprintf(logs, sizeof logs, "%s/Library/Logs", home);
    for (char *folder = support;; folder = logs) { /* make them and what they are in */
        for (char *p = folder + strlen(home) + 1; *p; p++)
            if (*p == '/') {
                *p = 0;
                mkdir(folder, 0755);
                *p = '/';
            }
        mkdir(folder, 0755);
        if (folder == logs)
            break;
    }
    snprintf(log, sizeof log, "%s/Recoded.log", logs);
    app_name_files(support, "/", log);
    if (!isatty(2)) {
        int fd = open(app_log, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            dup2(fd, 2);
            close(fd);
        }
    }
}

/* A file dropped on the application's icon, or given in a terminal. The first
   one comes before on_launch. */
static int launched;
static char dropped[sizeof app_rom];

static Bool on_open(id self, SEL name, id application, id file)
{
    const char *path = SEND0(const char *, file, "UTF8String");
    if (!path || *path == '-')
        return NO;
    if (launched)
        return app_offer_rom(path, 0) == 1;
    snprintf(dropped, sizeof dropped, "%s", path);
    return YES;
}

int sys_choose_file(char *path, size_t size, int what)
{
    id panel;
    if (what == FILE_COPY) {
        panel = SEND0(id, get_class("NSSavePanel"), "savePanel");
        SEND1(void, panel, "setNameFieldStringValue:", string("Recoded.sav"));
        SEND1(void, panel, "setMessage:", string(say("Where to put the copy of the save")));
    } else {
        panel = SEND0(id, get_class("NSOpenPanel"), "openPanel");
        SEND1(void, panel, "setCanChooseFiles:", YES);
        SEND1(void, panel, "setCanChooseDirectories:", NO);
        SEND1(void, panel, "setAllowsMultipleSelection:", NO);
        SEND1(void, panel, "setMessage:", string(what == FILE_SAVE ? say("Choose the save to import (.sav)") : say("Choose your copy of the game (.nds)")));
    }
    sys_asking++;
    long pressed = SEND0(long, panel, "runModal");
    sys_asking--;
    if (pressed != 1)
        return 0;
    const char *chosen = SEND0(const char *, SEND0(id, SEND0(id, panel, "URL"), "path"), "UTF8String");
    return chosen && snprintf(path, size, "%s", chosen) < (int)size;
}

/* The console's clock shows the Mac's time, not Greenwich's. */
static void set_clock(void)
{
    char minutes[16];
    time_t now = time(0);
    struct tm here;
    if (!localtime_r(&now, &here))
        return;
    snprintf(minutes, sizeof minutes, "%ld", (long)here.tm_gmtoff / 60);
    setenv("KH_UTC_OFFSET", minutes, 0);
}

/* --- The game's thread ------------------------------------------------------ */

static _Atomic int over; /* 1 + the code the game ended with */

void khn_finish(int code)
{
    fflush(stderr);
    over = 1 + code;
    for (;;)
        pause(); /* the window's thread ends the program */
}

static void *play(void *unused)
{
    char *arguments[] = {"Recoded", strdup(app_rom) /* another one may be chosen */, 0};
#if defined(__APPLE__)
    int (*urgency)(unsigned, int) = dlsym(RTLD_DEFAULT, "pthread_set_qos_class_self_np");
    if (urgency)
        urgency(0x21, 0); /* user interactive: the clock's short sleeps are exact */
#endif
    khn_finish(khn_run(2, arguments));
    return 0;
}

static void start_game(void)
{
    pthread_t thread;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 16u << 20);
    front_start();
    if (pthread_create(&thread, &attributes, play, 0)) {
        fprintf(stderr, "kh_eu: no thread for the game\n");
        exit(1);
    }
}

/* --- The screens ------------------------------------------------------------ */

static id window, view, screens[2]; /* the top and bottom ones' layers */

static void place_layers(void)
{
    if (place_screens(RECT(view, "bounds")))
        for (int s = 0; s < 2 && screens[s]; s++)
            SEND1(void, screens[s], "setFrame:", places[s]);
}

/* The window's pictures are large and new ones come 60 times a second: their
   memory is used again. macOS gives it back from a thread of its own. */
static pthread_mutex_t spare_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    void *data;
    size_t size;
} spare[6];

static void forget(void *info, const void *data, size_t size)
{
    void *old = (void *)data;
    pthread_mutex_lock(&spare_lock);
    for (int i = 0; old && i < 6; i++)
        if (!spare[i].data) {
            spare[i].data = old;
            spare[i].size = size;
            old = 0;
        }
    pthread_mutex_unlock(&spare_lock);
    free(old);
}

static void *room_for(size_t size)
{
    void *found = 0;
    pthread_mutex_lock(&spare_lock);
    for (int i = 0; i < 6; i++)
        if (spare[i].data && spare[i].size == size && !found) {
            found = spare[i].data;
            spare[i].data = 0;
        }
    for (int i = 0; !found && i < 6; i++) { /* none that large: the screens have changed */
        free(spare[i].data);
        spare[i].data = 0;
    }
    pthread_mutex_unlock(&spare_lock);
    return found ? found : malloc(size);
}

static id make_image(const unsigned *in, int scale, int wide, int screen)
{
    size_t row = (size_t)wide * SHARP * 4, size = row * 192 * SHARP;
    unsigned *out = room_for(size);
    draw_screen(in, scale, wide, out, screen);
    id provider = provider_new(0, out, size, forget);
    /* 32 bits, little-endian, the first (highest) byte ignored */
    id image = image_new((size_t)wide * SHARP, 192 * SHARP, 8, 32, row, color_space, 2u << 12 | 6, provider, 0, YES, 0);
    provider_release(provider);
    return image;
}

int sys_hidden(void)
{
    return understands(window, "occlusionState") ? !(SEND0(unsigned long, window, "occlusionState") & 2) : window && SEND0(Bool, window, "isMiniaturized");
}

static void show(void)
{
    static int any, pointed, missed;
    unsigned *picture[2], *last[2];
    int nobody = sys_hidden();
    journal_hidden(nobody, journal_now());
    int scales[2], widths[2], fresh = front_take(picture, last, scales, widths);
    any |= fresh;
    if (fresh)
        look_at_pictures(picture, scales, widths);
    /* Nothing to do while the window is not seen. */
    if (nobody) {
        missed |= fresh;
        return;
    }
    id transaction = get_class("CATransaction");
    if (transaction) {
        SEND0(void, transaction, "begin");
        SEND1(void, transaction, "setDisableActions:", YES);
    }
    place_layers();
    for (int s = 0; s < 2 && any && screens[s]; s++)
        if ((fresh || missed || (s && (pointer_time > 0 || pointed)))
            && (is_new(picture[s], fresh ? last[s] : picture[s], scales[s], widths[s], s) || missed)) {
            id image = make_image(picture[s], scales[s], widths[s], s);
            SEND1(void, screens[s], "setContents:", image);
            image_release(image);
        }
    missed = 0;
    pointed = pointer_time > 0;
#if !defined(__APPLE__)
    const char *path = getenv("KH_WINDOW_SHOT"); /* about once a second */
    static int count;
    if (fresh && path && count++ % 60 == 0)
        write_view(path, RECT(view, "bounds"), picture, scales, widths);
#endif
    if (transaction)
        SEND0(void, transaction, "commit");
}

/* --- Keyboard, mouse, game controller ---------------------------------------- */

static unsigned keyboard, mouse; /* what is held on each */
static unsigned struck;          /* pressed since the last look, even if released since: a tap on a trackpad */

/* The key's place: macOS's number for it, -1 for one it does not have. */
static int key_code(id event)
{
    int code = SEND0(unsigned short, event, "keyCode");
#if !defined(__APPLE__) /* X11's numbers, to try it on Linux */
    static const signed char there[] = {
        [9] = 53, 18, 19, 20, 21, 23, 22, 26, 28, 25, 29, 27, 24, 51, 48,                    /* Escape, digits, Tab */
        [24] = 12, 13, 14, 15, 17, 16, 32, 34, 31, 35, 33, 30, 36, 59, 0, 1, 2, 3, 5, 4, 38, 40, 37, 41, 39, 50, 56,
        [51] = 42, 6, 7, 8, 9, 11, 45, 46, 43, 47, 44, 60, 67, 58, 49, 57, [104] = 76, 62, [108] = 61,
        [111] = 126, [113] = 123, 124, [116] = 125};
    code = code >= 9 && code < (int)sizeof there && (there[code] || code == 38) ? there[code] : -1;
#endif
    return code;
}

/* Shift, Control and Option only say that something changed: whether that key
   is now held. */
static int modifier_held(id event, int code)
{
    static const struct {
        int code;
        unsigned own, any; /* the bit of that very key, of either */
    } all[] = {{56, 2, 1u << 17}, {60, 4, 1u << 17}, {59, 1, 1u << 18}, {62, 0x2000, 1u << 18}, {58, 0x20, 1u << 19},
               {61, 0x40, 1u << 19}};
    unsigned flags = (unsigned)SEND0(unsigned long, event, "modifierFlags");
    for (int i = 0; i < 6; i++)
        if (all[i].code == code)
            return (flags & 0x2067 ? flags & all[i].own : flags & all[i].any) != 0;
    return 0;
}

/* While Command is held, macOS does not say which keys are released: none is
   held then, or it would stay so. */
static int with_command(id event)
{
    return (SEND0(unsigned long, event, "modifierFlags") & 1ul << 20) != 0;
}

static void on_key_down(id self, SEL name, id event)
{
    if (with_command(event))
        return;
    unsigned key = controls_key(key_code(event));
    keyboard |= key;
    struck |= key;
}

static void on_key_up(id self, SEL name, id event)
{
    keyboard &= ~controls_key(key_code(event));
}

static void on_flags(id self, SEL name, id event)
{
    int code = key_code(event);
    if (modifier_held(event, code))
        keyboard |= controls_key(code);
    else
        keyboard &= ~controls_key(code);
    if (with_command(event))
        keyboard = 0;
}

static int pen, presses;
static Point last_press;

static void on_mouse(id event, int down, int start)
{
    Point at = SEND0(Point, event, "locationInWindow"); /* the view fills the window */
    Rect r = places[1];
    int inside = at.x >= r.x && at.x < r.x + r.w && at.y >= r.y && at.y < r.y + r.h;
    if (start) {
        pen = inside && app_active_pad() < 0;
        presses++;
        last_press = at;
    }
    if (!pen || !(r.w > 0))
        return;
    front_pen(down, (int)((at.x - r.x) * 256 / r.w), 191 - (int)((at.y - r.y) * 192 / r.h));
    if (!down)
        pen = 0;
}

static void on_mouse_down(id self, SEL name, id event) { on_mouse(event, 1, 1); }
static void on_mouse_dragged(id self, SEL name, id event) { on_mouse(event, 1, 0); }
static void on_mouse_up(id self, SEL name, id event) { on_mouse(event, 0, 0); }
/* Which of the mouse's other buttons an event is about, -1 for one more. */
static int mouse_button(id event)
{
    unsigned long type = SEND0(unsigned long, event, "type");
    long number = SEND0(long, event, "buttonNumber");
    return type == 3 || type == 4 /* right button down, up */ ? MOUSE_RIGHT : number == 2 ? MOUSE_MIDDLE : number == 3 ? MOUSE_4 : number == 4 ? MOUSE_5 : -1;
}

static int wheel_events, wheel_steps; /* for reports */
static double wheel_last;

/* The step an event of the wheel makes: WHEEL_UP, WHEEL_DOWN or -1. A wheel
   with notches gives one event for each; a touch surface gives distances,
   and goes on by itself after the fingers left, which is not counted. */
static int wheel_step(id event)
{
    static double way;
    double y = SEND0(double, event, "deltaY");
    int precise = understands(event, "hasPreciseScrollingDeltas") && SEND0(Bool, event, "hasPreciseScrollingDeltas");
    wheel_events++;
    if (understands(event, "momentumPhase") && SEND0(unsigned long, event, "momentumPhase"))
        return -1;
    if (precise) {
        if (SEND0(unsigned long, event, "phase") & 1) /* begins */
            way = 0;
        y = SEND0(double, event, "scrollingDeltaY");
    }
    wheel_last = y;
    /* "Natural" scrolling turns the sign: the finger's way is what counts. */
    if (understands(event, "isDirectionInvertedFromDevice") && SEND0(Bool, event, "isDirectionInvertedFromDevice"))
        y = -y;
    if (precise) {
        if ((way > 0 && y < 0) || (way < 0 && y > 0))
            way = 0;
        way += y;
        if (way > -40 && way < 40) /* points */
            return -1;
        y = way;
        way = 0;
    }
    if (!(y > 0) && !(y < 0))
        return -1;
    wheel_steps++;
    return y > 0 ? WHEEL_UP : WHEEL_DOWN;
}

static void on_button_down(id self, SEL name, id event)
{
    unsigned key = controls_mouse(mouse_button(event));
    mouse |= key;
    struck |= key;
}

static void on_button_up(id self, SEL name, id event)
{
    mouse &= ~controls_mouse(mouse_button(event));
}

static void on_wheel(id self, SEL name, id event)
{
    unsigned key = controls_mouse(wheel_step(event));
    if (key && app_active_pad() < 0 && SEND0(Bool, window, "isKeyWindow"))
        front_tap(key);
}

static Bool always(id self, SEL name) { return YES; }
static Bool always_for(id self, SEL name, id thing) { return YES; }

static int pressed(id pad, const char *button)
{
    if (!understands(pad, button))
        return 0;
    id b = SEND0(id, pad, button);
    return b && SEND0(Bool, b, "isPressed");
}

/* The nth controller with sticks, 0 when there are no more; *whole: the
   controller itself. */
static id pad_at(unsigned long n, id *whole)
{
    id cls = get_class("GCController");
    id all = cls ? SEND0(id, cls, "controllers") : 0;
    unsigned long count = all ? SEND0(unsigned long, all, "count") : 0;
    for (unsigned long i = 0; i < count; i++) {
        id one = SEND1(id, all, "objectAtIndex:", i), pad = SEND0(id, one, "extendedGamepad");
        if (pad && !n--) {
            if (whole)
                *whole = one;
            return pad;
        }
    }
    return 0;
}

int pads_count(void)
{
    int n = 0;
    while (pad_at((unsigned long)n, 0))
        n++;
    return n;
}

int pads_id(int i)
{
    static id seen[64];
    static int count;
    id whole = 0;
    if (!pad_at((unsigned long)i, &whole))
        return -1;
    for (int k = count - 1; k >= 0 && k >= count - 64; k--)
        if (seen[k % 64] == whole)
            return k;
    seen[count % 64] = whole;
    return count++;
}

const char *pads_name(int i)
{
    id whole = 0;
    if (!pad_at((unsigned long)i, &whole))
        return "";
    id name = understands(whole, "vendorName") ? SEND0(id, whole, "vendorName") : 0;
    const char *text = name ? SEND0(const char *, name, "UTF8String") : 0;
    return text && *text ? text : "Controller";
}

/* The controller's own word for a button. */
const char *pads_button_name(int i, int button)
{
    id pad = pad_at((unsigned long)i, 0), b = button < PAD_REAL_BUTTONS && understands(pad, controls_pad[button]) ? SEND0(id, pad, controls_pad[button]) : 0;
    id own = understands(b, "localizedName") ? SEND0(id, b, "localizedName") : 0;
    const char *name = own ? SEND0(const char *, own, "UTF8String") : 0;
    return name && *name ? name : 0;
}

/* What it holds now, as controls.c takes it. */
PadState pads_state(int which)
{
    id pad = pad_at((unsigned long)which, 0);
    static const char *const ways[4] = {"up", "down", "left", "right"}, *const sticks[2] = {"leftThumbstick", "rightThumbstick"};
    PadState now = {0};
    for (int i = 0; pad && i < PAD_REAL_BUTTONS; i++)
        now.buttons |= (unsigned)pressed(pad, controls_pad[i]) << i;
    id cross = pad ? SEND0(id, pad, "dpad") : 0;
    for (int i = 0; cross && i < 4; i++)
        now.buttons |= (unsigned)pressed(cross, ways[i]) << (PAD_CROSS + i);
    for (int i = 0; i < 2; i++) {
        id stick = understands(pad, sticks[i]) ? SEND0(id, pad, sticks[i]) : 0;
        if (stick) {
            now.x[i] = SEND0(float, SEND0(id, stick, "xAxis"), "value");
            now.y[i] = SEND0(float, SEND0(id, stick, "yAxis"), "value");
        }
    }
    return now;
}

/* --- Sound ------------------------------------------------------------------ */

#define OUTPUT_RATE 48000
static char sound_state[200] = "not started";

#if defined(__APPLE__)
/* An audio queue of the system: it asks for the next piece of sound each time
   it has played one. */
#define CODE4(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define PIECE 480 /* 10 ms */
#define PIECES 4
typedef struct {
    uint32_t capacity;
    void *data;
    uint32_t bytes;
    void *user;
    uint32_t packet_room;
    void *packets;
    uint32_t packet_count;
} QueueBuffer;
static int32_t (*give_buffer)(void *queue, QueueBuffer *buffer, uint32_t packets, const void *descriptions);

static void fill(void *user, void *queue, QueueBuffer *buffer)
{
    front_listen(buffer->data, PIECE, OUTPUT_RATE);
    buffer->bytes = PIECE * 4;
    give_buffer(queue, buffer, 0, 0);
}

static void start_sound(void)
{
    struct {
        double rate;
        uint32_t format, flags, packet_bytes, packet_frames, frame_bytes, channels, bits, reserved;
    } format = {OUTPUT_RATE, CODE4('l', 'p', 'c', 'm'), 4 | 8 /* signed, packed */, 4, 1, 4, 2, 16, 0};
    void *audio = framework(FRAMEWORKS "AudioToolbox.framework/AudioToolbox");
    int32_t (*make)(const void *, void *, void *, void *, void *, uint32_t, void **) = must(audio, "AudioQueueNewOutput");
    int32_t (*make_buffer)(void *, uint32_t, QueueBuffer **) = must(audio, "AudioQueueAllocateBuffer");
    int32_t (*volume)(void *, uint32_t, float) = must(audio, "AudioQueueSetParameter");
    int32_t (*go)(void *, const void *) = must(audio, "AudioQueueStart");
    give_buffer = must(audio, "AudioQueueEnqueueBuffer");
    void *queue = 0;
    const char *step = "AudioQueueNewOutput";
    int32_t e = make(&format, (void *)fill, 0, 0, 0, 0, &queue);
    if (!e)
        volume(queue, 1 /* volume */, 1.0f);
    for (int i = 0; !e && i < PIECES; i++) {
        QueueBuffer *buffer;
        step = "AudioQueueAllocateBuffer";
        e = make_buffer(queue, PIECE * 4, &buffer);
        if (!e)
            fill(0, queue, buffer);
    }
    if (!e) {
        step = "AudioQueueStart";
        e = go(queue, 0);
    }
    snprintf(sound_state, sizeof sound_state, e ? "%s: error %d" : "playing", step, (int)e);
}
#else
/* To try it on Linux: what the output would play, in a file (raw samples). */
static void *listen_to_file(void *file)
{
    static short some[512 * 2];
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (;;) {
        front_listen(some, 512, OUTPUT_RATE);
        fwrite(some, 4, 512, file);
        next.tv_nsec += 512l * 1000000000 / OUTPUT_RATE;
        if (next.tv_nsec >= 1000000000) {
            next.tv_nsec -= 1000000000;
            next.tv_sec++;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, 0);
    }
}

static void start_sound(void)
{
    const char *path = getenv("KH_WINDOW_SOUND");
    FILE *file = path ? fopen(path, "wb") : 0;
    pthread_t thread;
    if (file)
        pthread_create(&thread, 0, listen_to_file, file);
}
#endif

/* --- The application -------------------------------------------------------- */

static id delegate, settings;

static void leave(int code)
{
    app_before_leaving();
    _exit(code);
}

void sys_quit(void)
{
    leave(0);
}

static void on_quit(id self, SEL name, id note) /* or the game's window closes */
{
    leave(0);
}

static id workspace(void)
{
    return SEND0(id, get_class("NSWorkspace"), "sharedWorkspace");
}

void sys_open_folder(void)
{
    SEND1(Bool, workspace(), "openFile:", string(app_folder));
}

void sys_open_page(const char *address)
{
    SEND1(Bool, workspace(), "openURL:", SEND1(id, get_class("NSURL"), "URLWithString:", string(address)));
}

void sys_place(char *path, size_t size)
{
    id pool = autorelease_push ? autorelease_push() : 0; /* also from another thread */
    const char *is = SEND0(const char *, SEND0(id, SEND0(id, get_class("NSBundle"), "mainBundle"), "bundlePath"), "UTF8String");
    size_t n = is ? strlen(is) : 0;
    snprintf(path, size, "%s", n > 4 && n < size && !strcmp(is + n - 4, ".app") ? is : "");
    if (pool)
        autorelease_pop(pool);
    if (strstr(path, "/AppTranslocation/")) { /* asked once: macOS no longer knows when a new version is there */
        static pthread_mutex_t asking = PTHREAD_MUTEX_INITIALIZER;
        static char own[1000];
        pthread_mutex_lock(&asking);
        if (!*own) {
            snprintf(own, sizeof own, "%s", path);
            int found = update_own_place(own, sizeof own);
            journal_note("macOS runs a copy; the player's own: %s", found ? journal_path(own) : "unknown");
            if (!found)
                *own = 0;
        }
        if (*own)
            snprintf(path, size, "%s", own);
        pthread_mutex_unlock(&asking);
    }
}

static int is_full(void)
{
    return (SEND0(unsigned long, window, "styleMask") & 1ul << 14) != 0;
}

/* --- For the reports ------------------------------------------------------------ */

void sys_say_machine(char *text, size_t size)
{
    char model[60] = "", chip[80] = "", version[40] = "", build[40] = "";
    unsigned long long memory = 0;
#if defined(__APPLE__)
    int quick = 0, translated = 0;
#define KNOW(name, to) (sysctlbyname(name, &(to), &(size_t){sizeof(to)}, 0, 0))
    KNOW("hw.model", model);
    KNOW("machdep.cpu.brand_string", chip);
    KNOW("kern.osproductversion", version);
    KNOW("kern.osversion", build);
    KNOW("hw.memsize", memory);
    KNOW("hw.perflevel0.physicalcpu", quick);
    KNOW("sysctl.proc_translated", translated);
    snprintf(text, size, "macOS %s (%s), %s, %s, %ld processors (%d quick)%s, %.0f GB", version, build, model, chip, sysconf(_SC_NPROCESSORS_ONLN), quick,
             translated ? ", by Rosetta" : "", (double)memory / (1 << 30));
#else
    snprintf(text, size, "not a Mac, %ld processors", sysconf(_SC_NPROCESSORS_ONLN));
#endif
}

static double memory_used(void) /* in MB */
{
#if defined(__APPLE__)
    task_vm_info_data_t is;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (!task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&is, &count))
        return (double)is.phys_footprint / (1 << 20);
#endif
    return 0;
}

/* The computer's own words, where there are any. */
static const char *const heats[] = {"none", "fair", "serious", "critical"};

/* 1 on its battery, 0 on the mains, -1: not known. */
static int on_battery(void)
{
#if defined(__APPLE__)
    static id (*read)(void), (*supply)(id);
    static void (*release)(id);
    static int tried;
    if (!tried++) {
        void *power = framework(FRAMEWORKS "IOKit.framework/IOKit");
        read = dlsym(power, "IOPSCopyPowerSourcesInfo");
        supply = dlsym(power, "IOPSGetProvidingPowerSourceType");
        release = dlsym(RTLD_DEFAULT, "CFRelease");
    }
    id all = read && supply && release ? read() : 0, is = all ? supply(all) : 0;
    int battery = is ? !SEND1(Bool, is, "isEqualToString:", string("AC Power")) : -1;
    if (all)
        release(all);
    return battery;
#else
    return -1;
#endif
}

/* What the sound goes to: the kind and the rate, not the name, which may be
   someone's ("Ann's AirPods"). */
static void say_output(char *text, size_t size)
{
#if defined(__APPLE__)
    static int32_t (*ask)(uint32_t, const uint32_t *, uint32_t, const void *, uint32_t *, void *);
    static int tried;
    static const struct {
        uint32_t code;
        const char *is;
    } kinds[] = {{CODE4('b', 'l', 't', 'n'), "built in"}, {CODE4('h', 'd', 'm', 'i'), "HDMI"}, {CODE4('d', 'p', 'r', 't'), "DisplayPort"},
                 {CODE4('b', 'l', 'u', 'e'), "Bluetooth"}, {CODE4('b', 'l', 'e', 'a'), "Bluetooth"}, {CODE4('u', 's', 'b', ' '), "USB"},
                 {CODE4('a', 'i', 'r', 'p'), "AirPlay"}, {CODE4('t', 'h', 'u', 'n'), "Thunderbolt"}, {CODE4('v', 'i', 'r', 't'), "another program's"},
                 {CODE4('g', 'r', 'u', 'p'), "several together"}};
    if (!tried++)
        ask = dlsym(framework(FRAMEWORKS "CoreAudio.framework/CoreAudio"), "AudioObjectGetPropertyData");
    uint32_t of[3] = {CODE4('d', 'O', 'u', 't'), CODE4('g', 'l', 'o', 'b'), 0}, device = 0, kind = 0, room = 4;
    double rate = 0;
    if (!ask || ask(1 /* the system */, of, 0, 0, &room, &device) || !device)
        return;
    of[0] = CODE4('t', 'r', 'a', 'n'), room = 4;
    ask(device, of, 0, 0, &room, &kind);
    of[0] = CODE4('n', 's', 'r', 't'), room = 8;
    ask(device, of, 0, 0, &room, &rate);
    const char *is = "of another kind";
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++)
        is = kinds[i].code == kind ? kinds[i].is : is;
    snprintf(text, size, "%s, %.0f a second", is, rate);
#endif
}

void sys_look(Around *is)
{
    static int times, battery;
    static char output[60];
    id process = SEND0(id, get_class("NSProcessInfo"), "processInfo"), screen = SEND0(id, window, "screen");
    if (times++ % 8 == 0) { /* every two seconds: others are asked */
        battery = on_battery();
        *output = 0;
        say_output(output, sizeof output);
    }
    Rect seen = RECT(view, "bounds");
    is->wide = (int)seen.w, is->high = (int)seen.h, is->full = is_full();
    static Rect whole;
    static double scale = 1;
    static long beat;
    if (screen) { /* none for a moment when one is taken away */
        whole = RECT(screen, "frame");
        scale = understands(screen, "backingScaleFactor") ? SEND0(double, screen, "backingScaleFactor") : 1;
        beat = understands(screen, "maximumFramesPerSecond") ? SEND0(long, screen, "maximumFramesPerSecond") : 0;
    }
    is->display_wide = (int)whole.w, is->display_high = (int)whole.h, is->scale = scale, is->beat = (int)beat;
    is->settings = settings && SEND0(Bool, settings, "isVisible");
    is->behind = !SEND0(Bool, window, "isKeyWindow");
    is->battery = battery;
    is->frugal = understands(process, "isLowPowerModeEnabled") && SEND0(Bool, process, "isLowPowerModeEnabled");
    is->heat = understands(process, "thermalState") ? heats[SEND0(long, process, "thermalState") & 3] : 0;
    is->sound = sound_state;
    memcpy(is->output, output, sizeof output);
}

static void on_sleep(id self, SEL name, id note) { journal_note("the computer goes to sleep"); }
static void on_wake(id self, SEL name, id note) { journal_note("the computer is awake again"); }
static void on_dark(id self, SEL name, id note) { journal_note("the display goes dark"); }
static void on_light(id self, SEL name, id note) { journal_note("the display is lit again"); }

static void hear_sleep(id self)
{
    static const char *const names[] = {"NSWorkspaceWillSleepNotification", "NSWorkspaceDidWakeNotification", "NSWorkspaceScreensDidSleepNotification",
                                        "NSWorkspaceScreensDidWakeNotification"};
    static const char *const codes[] = {"sleep:", "wake:", "dark:", "light:"};
    id center = SEND0(id, workspace(), "notificationCenter");
    for (int i = 0; i < 4; i++)
        SEND4(void, center, "addObserver:selector:name:object:", self, selector(codes[i]), string(names[i]), (id)0);
}

void sys_say_now(char *text, size_t size)
{
    id process = SEND0(id, get_class("NSProcessInfo"), "processInfo"), screen = window ? SEND0(id, window, "screen") : 0;
    long heat = understands(process, "thermalState") ? SEND0(long, process, "thermalState") : 0;
    int frugal = understands(process, "isLowPowerModeEnabled") && SEND0(Bool, process, "isLowPowerModeEnabled");
    Rect whole = {0}, seen = {0};
    if (screen)
        whole = RECT(screen, "frame");
    if (view)
        seen = RECT(view, "bounds");
    snprintf(text, size,
             "window: %.0f x %.0f%s%s%s on a display of %.0f x %.0f at %.1f, %ld a second at most\n"
             "heat: %s%s; memory: %.0f MB\n"
             "sound output: %s\nstylus: %d presses, last at %.0f,%.0f\nwheel: %d events, %d steps\ncontrollers: %d",
             seen.w, seen.h, window && is_full() ? ", full screen" : "", window && SEND0(Bool, window, "isKeyWindow") ? "" : ", not in front",
             sys_hidden() ? ", not seen" : "", whole.w, whole.h,
             understands(screen, "backingScaleFactor") ? SEND0(double, screen, "backingScaleFactor") : 1.0,
             understands(screen, "maximumFramesPerSecond") ? SEND0(long, screen, "maximumFramesPerSecond") : 0l, heats[heat & 3], frugal ? ", low power mode" : "",
             memory_used(), journal_sound(sound_state), presses, last_press.x, last_press.y, wheel_events, wheel_steps, pads_count());
}

/* Whether a menu is open or the window is being resized. */
static int in_a_menu(void)
{
    id mode = SEND0(id, SEND0(id, get_class("NSRunLoop"), "currentRunLoop"), "currentMode");
    return mode && SEND1(Bool, mode, "isEqualToString:", string("NSEventTrackingRunLoopMode"));
}

/* A controller alone does not keep the screen on. */
static void keep_screen_on(void)
{
#if defined(__APPLE__)
    static int32_t (*tell)(id reason, int kind, uint32_t *number);
    static uint32_t number;
    static int tried;
    if (!tried++)
        tell = dlsym(framework(FRAMEWORKS "IOKit.framework/IOKit"), "IOPMAssertionDeclareUserActivity");
    if (tell)
        tell(string("the game is played with a controller"), 0 /* here */, &number);
#endif
}

static void say_end(void)
{
    static int telling;
    char text[1100];
    if (telling++)
        return;
    if (over == 1)
        leave(0);
    snprintf(text, sizeof text, say("What happened is written in this file, to join to a report:\n%s"), app_log);
    if (sys_ask(say("The game has stopped."), text, say("Show the file"), say("Quit"))) {
        SEND2(Bool, workspace(), "selectFile:inFileViewerRootedAtPath:", string(app_log), string(""));
        usleep(500000);
    }
    leave(1);
}

/* The three ways the window waits: also while a menu is open or it changes size. */
static id run_mode(int i)
{
    static const char *const modes[] = {"NSDefaultRunLoopMode", "NSEventTrackingRunLoopMode", "NSModalPanelRunLoopMode"};
    return *(id *)must(0, modes[i]);
}

/* Pictures are shown at the display's own beat, where it can be heard: since
   macOS 14. It stops while the window is not seen, or the display sleeps. */
static id display_link;
static double last_beat;

static double now_seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void on_beat(id self, SEL name, id link)
{
    last_beat = now_seconds();
    if (front_beat(last_beat, SEND0(double, link, "duration")))
        show();
}

static void listen_to_display(id self)
{
    static int tried;
    if (tried || !view || !understands(view, "displayLinkWithTarget:selector:"))
        return;
    tried = 1;
    display_link = SEND2(id, view, "displayLinkWithTarget:selector:", self, selector("beat:"));
    if (!display_link)
        return;
    SEND0(id, display_link, "retain");
    for (int i = 0; i < 3; i++)
        SEND2(void, display_link, "addToRunLoop:forMode:", SEND0(id, get_class("NSRunLoop"), "currentRunLoop"), run_mode(i));
}

static void on_tick(id self, SEL name, id timer)
{
    app_tick();
    if (!app_playing)
        return;
    listen_to_display(self);
    if (!last_beat || now_seconds() - last_beat > 0.1) {
        if (last_beat)
            front_no_beat();
        last_beat = 0;
        show();
    }
    if (in_a_menu()) /* what is released there is not heard */
        keyboard = mouse = 0;
    if (!SEND0(Bool, window, "isKeyWindow")) {
        keyboard = mouse = 0;
        app_play_nothing();
    } else if (app_play_keys(keyboard | mouse | struck)) {
        keep_screen_on();
    }
    struck = 0;
    if (over)
        say_end();
}

void sys_start_again(int play)
{
    char path[1000];
    sys_place(path, sizeof path);
    char *arguments[] = {"open", "-n", path, play ? "--args" : 0, "--play", 0};
    const char *program = "/usr/bin/open";
    extern char **environ;
    pid_t child;
    app_before_leaving();
    unsetenv("KH_SAVE");
#if !defined(__APPLE__) /* to try it on Linux */
    program = "/proc/self/exe";
    arguments[1] = play ? "--play" : 0;
    arguments[2] = 0;
#endif
    posix_spawn(&child, program, 0, 0, arguments, environ);
    usleep(300000);
    leave(0);
}

/* --- The game's window -------------------------------------------------------- */

/* Not in full screen. */
void sys_fit(void)
{
    Point size = whole_size();
    double scale = (double)chosen_size / 2;
    if (is_full())
        return;
    if (size.y < 200 && size.x < 400) /* one screen alone: larger */
        scale *= 1.5;
    id monitor = SEND0(id, window, "screen");
    if (monitor) {
        Rect room = RECT(monitor, "visibleFrame");
        double most = room.w / size.x < (room.h - 30) / size.y ? room.w / size.x : (room.h - 30) / size.y;
        scale = most > 0.5 && scale > most ? most : scale;
    }
    size.x *= scale;
    size.y *= scale;
    SEND1(void, window, "setContentSize:", size);
}

void sys_full(int yes)
{
    if (yes != is_full() && understands(window, "toggleFullScreen:"))
        SEND1(void, window, "toggleFullScreen:", (id)0);
}

static void on_full(id self, SEL name, id note) { app_full_is(1); }
static void on_not_full(id self, SEL name, id note) { app_full_is(0); }

static void make_window(void)
{
    id cls = new_class(get_class("NSView"), "RecodedView", 0);
    add_to(cls, "keyDown:", (void *)on_key_down, "v@:@");
    add_to(cls, "keyUp:", (void *)on_key_up, "v@:@");
    add_to(cls, "flagsChanged:", (void *)on_flags, "v@:@");
    add_to(cls, "mouseDown:", (void *)on_mouse_down, "v@:@");
    add_to(cls, "mouseDragged:", (void *)on_mouse_dragged, "v@:@");
    add_to(cls, "mouseUp:", (void *)on_mouse_up, "v@:@");
    add_to(cls, "rightMouseDown:", (void *)on_button_down, "v@:@");
    add_to(cls, "rightMouseUp:", (void *)on_button_up, "v@:@");
    add_to(cls, "otherMouseDown:", (void *)on_button_down, "v@:@");
    add_to(cls, "otherMouseUp:", (void *)on_button_up, "v@:@");
    add_to(cls, "scrollWheel:", (void *)on_wheel, "v@:@");
    add_to(cls, "acceptsFirstResponder", (void *)always, BOOL_CODE "@:");
    add_to(cls, "acceptsFirstMouse:", (void *)always_for, BOOL_CODE "@:@");
    use_class(cls);

    double scale = 2;
    id monitor = SEND0(id, get_class("NSScreen"), "mainScreen");
    if (monitor) {
        Rect room = RECT(monitor, "visibleFrame");
        if (room.h > 400 && (room.h - 40) / 388 < scale)
            scale = (room.h - 40) / 388;
    }
    Rect frame = {0, 0, 256 * scale, 388 * scale};
    window = SEND4(id, SEND0(id, get_class("NSWindow"), "alloc"), "initWithContentRect:styleMask:backing:defer:", frame,
                   1ul | 2ul | 4ul | 8ul /* title, close, miniaturize, resize */, 2ul /* buffered */, NO);
    SEND1(void, window, "setTitle:", string(TITLE));
    SEND1(void, window, "setReleasedWhenClosed:", NO);
    SEND1(void, window, "setBackgroundColor:", SEND0(id, get_class("NSColor"), "blackColor"));
    Point least = {256, 192};
    SEND1(void, window, "setContentMinSize:", least);
    view = SEND1(id, SEND0(id, get_class("RecodedView"), "alloc"), "initWithFrame:", frame);
    if (get_class("CALayer")) {
        SEND1(void, view, "setWantsLayer:", YES);
        id root = SEND0(id, view, "layer");
        for (int s = 0; s < 2; s++) {
            screens[s] = SEND0(id, SEND0(id, get_class("CALayer"), "layer"), "retain");
            SEND1(void, root, "addSublayer:", screens[s]);
        }
    }
    SEND1(void, window, "setContentView:", view);
    SEND1(Bool, window, "makeFirstResponder:", view);
    if (is_wide() || wide_lower || side_by_side || chosen_size != 4)
        sys_fit();
    SEND1(void, window, "setDelegate:", delegate);
    SEND0(void, window, "center");
    if (understands(window, "setCollectionBehavior:"))
        SEND1(void, window, "setCollectionBehavior:", 1ul << 7); /* can fill the monitor */
}

/* The game begins: its window comes. */
void sys_play(void)
{
    if (!getenv("KH_SAVE")) {
        app_first_save();
        setenv("KH_SAVE", app_save, 1);
    }
    set_clock();
    make_window();
    SEND1(void, window, "makeKeyAndOrderFront:", (id)0);
    /* Not slowed down behind other windows. */
    id process = SEND0(id, get_class("NSProcessInfo"), "processInfo");
    if (understands(process, "beginActivityWithOptions:reason:"))
        SEND0(id, SEND2(id, process, "beginActivityWithOptions:reason:", 0xFF00FFFFFFull, string("the game runs")), "retain");
    start_game();
    start_sound();
}

/* --- What a keyboard writes on its keys -------------------------------------- */

/* What the current layout writes on a key (Carbon's text input), so that the
   names are those the player reads. */
static int layout_name(int code, char *out, size_t size)
{
#if defined(__APPLE__)
    static id (*current)(void), (*plain)(void);
    static id (*property)(id source, id key);
    static const unsigned char *(*bytes)(id data);
    static void (*release)(id);
    static int32_t (*translate)(const void *layout, uint16_t code, uint16_t action, uint32_t modifiers, uint32_t keyboard,
                                uint32_t options, uint32_t *dead, unsigned long room, unsigned long *length, uint16_t *text);
    static unsigned char (*kind)(void);
    static id *layout_data;
    static int known;
    if (!known) {
        void *carbon = framework(FRAMEWORKS "Carbon.framework/Carbon");
        current = dlsym(carbon, "TISCopyCurrentKeyboardLayoutInputSource");
        plain = dlsym(carbon, "TISCopyCurrentASCIICapableKeyboardLayoutInputSource");
        property = dlsym(carbon, "TISGetInputSourceProperty");
        layout_data = dlsym(carbon, "kTISPropertyUnicodeKeyLayoutData");
        translate = dlsym(carbon, "UCKeyTranslate");
        kind = dlsym(carbon, "LMGetKbdType");
        bytes = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
        release = dlsym(RTLD_DEFAULT, "CFRelease");
        known = current && plain && property && layout_data && translate && kind && bytes && release ? 1 : 2;
    }
    if (known != 1)
        return 0;
    for (int i = 0; i < 2; i++) {
        id source = i ? plain() : current();
        id data = source ? property(source, *layout_data) : 0;
        uint16_t text[8] = {0};
        unsigned long length = 0;
        uint32_t dead = 0;
        int32_t wrong = data ? translate(bytes(data), (uint16_t)code, 3 /* as displayed */, 0, kind(), 1 /* no dead keys */,
                                         &dead, 7, &length, text) : -1;
        if (source)
            release(source);
        if (wrong || !length || length > 7 || text[0] <= ' ')
            continue;
        id s = SEND2(id, get_class("NSString"), "stringWithCharacters:length:", (const uint16_t *)text, length);
        const char *name = SEND0(const char *, SEND0(id, s, "uppercaseString"), "UTF8String");
        if (name && *name) {
            snprintf(out, size, "%s", name);
            return 1;
        }
    }
#endif
    return 0;
}

int sys_key_name(int code, char *out, size_t size)
{
    static const struct {
        int code;
        const char *name;
    } named[] = {{36, "Return"}, {76, "Enter (keypad)"}, {48, "Tab"},
                 {49, "Space"}, {51, "Backspace"}, {117, "Delete"},
                 {56, "Left Shift"}, {60, "Right Shift"}, {59, "Left Control"},
                 {62, "Right Control"}, {58, "Left Option"},
                 {61, "Right Option"}, {123, "←"}, {124, "→"}, {125, "↓"}, {126, "↑"},
                 {115, "Home"}, {119, "End"}, {116, "Page Up"}, {121, "Page Down"},
                 {122, "F1"}, {120, "F2"}, {99, "F3"}, {118, "F4"}, {96, "F5"}, {97, "F6"},
                 {98, "F7"}, {100, "F8"}, {101, "F9"}, {109, "F10"}, {103, "F11"},
                 {111, "F12"}};
    static const char american[] = "ASDFHGZXCV\0BQWERYT123465=97-80]OU[IP\0LJ'K;\\,/NM."; /* by code */
    for (unsigned i = 0; i < sizeof named / sizeof named[0]; i++)
        if (named[i].code == code) {
            snprintf(out, size, "%s", say(named[i].name));
            return 1;
        }
    if (code >= 65 && code <= 92) { /* the keypad writes the same as the digits */
        char on_it[24];
        if (layout_name(code, on_it, sizeof on_it)) {
            snprintf(out, size, say("%s (keypad)"), on_it);
            return 1;
        }
    } else if (layout_name(code, out, size)) {
        return 1;
    }
    if (code < 0 || code >= (int)sizeof american - 1 || !american[code])
        return 0;
    snprintf(out, size, "%c", american[code]);
    return 1;
}

/* --- The settings' window: its parts ------------------------------------------ */

static id settings_view, tabs, pages[PAGES];

/* Everything of ours tells which command it is by its tag; what has a value
   gives it too. */
static void on_do(id self, SEL name, id sender)
{
    int command = (int)SEND0(long, sender, "tag"), value = 0;
    if (SEND1(Bool, sender, "isKindOfClass:", get_class("NSPopUpButton")))
        value = (int)SEND0(long, sender, "indexOfSelectedItem");
    else if (SEND1(Bool, sender, "isKindOfClass:", get_class("NSSlider")))
        value = (int)(SEND0(double, sender, "doubleValue") + 0.5);
    app_do(command, value);
}

static id does(id thing, id in, long command)
{
    SEND1(void, thing, "setTag:", command);
    SEND1(void, thing, "setTarget:", delegate);
    SEND1(void, thing, "setAction:", selector("do:"));
    if (in)
        SEND1(void, in, "addSubview:", thing);
    return thing;
}

static id made(const char *kind, Rect place)
{
    return SEND1(id, SEND0(id, get_class(kind), "alloc"), "initWithFrame:", place);
}

static id label(id parent, Rect place, const char *text, int letters)
{
    id field = SEND1(id, SEND0(id, get_class("NSTextField"), "alloc"), "initWithFrame:", place);
    SEND1(void, field, "setEditable:", NO);
    SEND1(void, field, "setSelectable:", NO);
    SEND1(void, field, "setBezeled:", NO);
    SEND1(void, field, "setDrawsBackground:", NO);
    SEND1(void, field, "setFont:", letters == PLAIN ? SEND1(id, get_class("NSFont"), "systemFontOfSize:", 13.0)
                                                     : SEND1(id, get_class("NSFont"), "boldSystemFontOfSize:", letters == LARGE ? 20.0 : 13.0));
    SEND1(void, field, "setStringValue:", string(text));
    SEND1(void, parent, "addSubview:", field);
    return field;
}

Part ui_page(int page)
{
    return page < 0 ? settings_view : pages[page];
}

/* macOS draws its parts with a margin inside their place: the places are made
   larger by as much. */
Part ui_label(Part in, int x, int y, int w, int h, const char *text, int letters)
{
    id it = label(in, (Rect){x - 2, y, w + 2, h}, text, letters);
    if (h < 30)
        SEND1(void, SEND0(id, it, "cell"), "setLineBreakMode:", 5ul); /* "…" in the middle */
    return it;
}

Part ui_button(Part in, int x, int y, int w, int h, const char *text, int command)
{
    id it = made("RecodedButton", (Rect){x - 6, y + h / 2.0 - 16, w + 12, 32});
    SEND1(void, it, "setBezelStyle:", 1ul); /* the usual rounded one */
    SEND1(void, it, "setTitle:", string(text));
    SEND1(void, SEND0(id, it, "cell"), "setLineBreakMode:", 4ul); /* "…" at the end */
    return does(it, in, command);
}

Part ui_box(Part in, int x, int y, int w, const char *text, int command)
{
    id it = made("RecodedButton", (Rect){x - 2, y, w + 2, 22});
    SEND1(void, it, "setButtonType:", 3ul);
    SEND1(void, it, "setTitle:", string(text));
    return does(it, in, command);
}

Part ui_menu(Part in, int x, int y, int w, int command)
{
    id it = SEND2(id, SEND0(id, get_class("NSPopUpButton"), "alloc"), "initWithFrame:pullsDown:", ((Rect){x - 3, y - 2, w + 6, 26}), NO);
    return does(it, in, command);
}

Part ui_slider(Part in, int x, int y, int w, int command)
{
    id it = made("NSSlider", (Rect){x, y, w, 24});
    SEND1(void, it, "setMinValue:", 0.0);
    SEND1(void, it, "setMaxValue:", 100.0);
    SEND1(void, it, "setContinuous:", YES);
    return does(it, in, command);
}

static int is_label(id it)
{
    return SEND1(Bool, it, "isKindOfClass:", get_class("NSTextField"));
}

void ui_text(Part it, const char *text)
{
    if (is_label(it))
        SEND1(void, it, "setStringValue:", string(text));
    else
        SEND1(void, it, "setTitle:", string(text));
}

/* It holds a title once only; two controllers alike are numbered (app.c). */
void ui_add(Part menu, const char *text)
{
    SEND1(void, menu, "addItemWithTitle:", string(text));
}

void ui_cut(Part menu, int rows)
{
    while (SEND0(long, menu, "numberOfItems") > rows)
        SEND1(void, menu, "removeItemAtIndex:", (long)rows);
}

void ui_set(Part it, int value)
{
    if (SEND1(Bool, it, "isKindOfClass:", get_class("NSPopUpButton")))
        SEND1(void, it, "selectItemAtIndex:", (long)value);
    else if (SEND1(Bool, it, "isKindOfClass:", get_class("NSSlider")))
        SEND1(void, it, "setDoubleValue:", (double)value);
    else
        SEND1(void, it, "setState:", (long)(value != 0));
}

void ui_show(Part it, int yes)
{
    SEND1(void, it, "setHidden:", yes ? NO : YES);
}

void ui_enable(Part it, int yes)
{
    SEND1(void, it, "setEnabled:", yes ? YES : NO);
}

void ui_listen(void)
{
    SEND1(Bool, settings, "makeFirstResponder:", settings_view);
}

void ui_main_button(Part it, int yes)
{
    SEND1(void, it, "setKeyEquivalent:", string(yes ? "\r" : ""));
}

static void on_choice_key(id self, SEL name, id event)
{
    int code = key_code(event);
    if (app_waits())
        app_waiting_key(code);
    else if (code == 53 && app_playing)
        app_do(DO_CLOSE, 0);
}

static void on_choice_flags(id self, SEL name, id event)
{
    int code = key_code(event);
    if (modifier_held(event, code))
        app_waiting_key(code);
}

static void on_choice_button(id self, SEL name, id event) { app_waiting_mouse(mouse_button(event)); }
static void on_choice_wheel(id self, SEL name, id event) { app_waiting_mouse(wheel_step(event)); }

/* The pointer is on the button just clicked: they too hear the mouse. */
static void hear_mouse(id cls)
{
    add_to(cls, "rightMouseDown:", (void *)on_choice_button, "v@:@");
    add_to(cls, "otherMouseDown:", (void *)on_choice_button, "v@:@");
    add_to(cls, "scrollWheel:", (void *)on_choice_wheel, "v@:@");
}

static void on_tab(id self, SEL name, id in, id item)
{
    app_waiting_key(53);
}

/* Its close button: what the window's own does. */
static Bool on_close(id self, SEL name, id which)
{
    if (which != settings)
        return YES;
    app_do(app_playing ? DO_CLOSE : DO_QUIT, 0);
    return NO;
}

static void make_classes(void)
{
    id cls = new_class(get_class("NSView"), "RecodedSettings", 0); /* its places are counted from the top */
    add_to(cls, "keyDown:", (void *)on_choice_key, "v@:@");
    add_to(cls, "flagsChanged:", (void *)on_choice_flags, "v@:@");
    add_to(cls, "acceptsFirstResponder", (void *)always, BOOL_CODE "@:");
    add_to(cls, "isFlipped", (void *)always, BOOL_CODE "@:");
    hear_mouse(cls);
    use_class(cls);
    cls = new_class(get_class("NSView"), "RecodedPage", 0);
    add_to(cls, "isFlipped", (void *)always, BOOL_CODE "@:");
    hear_mouse(cls);
    use_class(cls);
    cls = new_class(get_class("NSButton"), "RecodedButton", 0);
    hear_mouse(cls);
    use_class(cls);
}

/* Before the game it is alone; during it, it stays over the game's window. */
void ui_make_settings(const char *title, const char *const names[PAGES], int is_first)
{
    Rect frame = {0, 0, SETTINGS_WIDE, SETTINGS_HIGH};
    if (!get_class("RecodedSettings"))
        make_classes();
    settings = SEND4(id, SEND0(id, get_class("NSWindow"), "alloc"), "initWithContentRect:styleMask:backing:defer:", frame,
                     1ul | 2ul | (is_first ? 4ul : 0ul) /* title, close, miniaturize */, 2ul, NO);
    SEND1(void, settings, "setTitle:", string(title));
    SEND1(void, settings, "setReleasedWhenClosed:", NO);
    SEND1(void, settings, "setDelegate:", delegate);
    if (!is_first) {
        SEND1(void, settings, "setLevel:", 3l); /* floats over the game's */
        SEND1(void, settings, "setHidesOnDeactivate:", YES);
        if (understands(settings, "setCollectionBehavior:"))
            SEND1(void, settings, "setCollectionBehavior:", 1ul << 8); /* also over full screen */
    }
    settings_view = made("RecodedSettings", frame);
    SEND1(void, settings, "setContentView:", settings_view);
    id picture = made("NSImageView", (Rect){14, 10, 64, 64});
    SEND1(void, picture, "setImage:", SEND0(id, SEND0(id, get_class("NSApplication"), "sharedApplication"), "applicationIconImage"));
    SEND1(void, settings_view, "addSubview:", picture);
    tabs = made("NSTabView", (Rect){PAGE_X, PAGE_Y, PAGE_WIDE, PAGE_HIGH});
    SEND1(void, settings_view, "addSubview:", tabs);
    Rect inside = RECT(tabs, "contentRect");
    for (int i = 0; i < PAGES; i++) {
        id item = SEND1(id, SEND0(id, get_class("NSTabViewItem"), "alloc"), "initWithIdentifier:", string(names[i]));
        pages[i] = made("RecodedPage", inside);
        SEND1(void, item, "setLabel:", string(names[i]));
        SEND1(void, item, "setView:", pages[i]);
        SEND1(void, tabs, "addTabViewItem:", item);
    }
    SEND1(void, tabs, "setDelegate:", delegate);
}

static Rect was_at; /* the launcher that this one follows */

/* The launcher is in the middle; during the game, the window is beside the
   game's, as far as there is room. */
static void place_settings(void)
{
    id monitor = app_playing ? SEND0(id, window, "screen") : 0;
    if (!monitor) {
        if (was_at.w)
            SEND1(void, settings, "setFrameOrigin:", ((Point){was_at.x, was_at.y}));
        else
            SEND0(void, settings, "center");
        return;
    }
    Rect room = RECT(monitor, "visibleFrame"), by = RECT(window, "frame"), it = RECT(settings, "frame");
    double right = room.x + room.w, top = room.y + room.h;
    Point at = {right - by.x - by.w >= by.x - room.x ? by.x + by.w : by.x - it.w, by.y + (by.h - it.h) / 2};
    at.x = at.x + it.w > right ? right - it.w : at.x;
    at.y = at.y + it.h > top ? top - it.h : at.y;
    at.x = at.x < room.x ? room.x : at.x;
    at.y = at.y < room.y ? room.y : at.y;
    SEND1(void, settings, "setFrameOrigin:", at);
}

void ui_show_settings(int page)
{
    SEND1(void, tabs, "selectTabViewItemAtIndex:", (long)page);
    if (!SEND0(Bool, settings, "isVisible"))
        place_settings();
    SEND1(void, settings, "makeKeyAndOrderFront:", (id)0);
    ui_listen();
}

void ui_hide_settings(void)
{
    SEND1(void, settings, "orderOut:", (id)0);
    if (window)
        SEND1(void, window, "makeKeyAndOrderFront:", (id)0);
}

/* It is kept, unseen: the click that asked for this is still in it. */
void ui_drop_settings(void)
{
    if (settings) {
        was_at = RECT(settings, "frame");
        SEND1(void, settings, "orderOut:", (id)0);
    }
    settings = 0;
}

/* --- Menus ------------------------------------------------------------------- */

static id items[DO_PLAY - DO_SETTINGS], level_slider, level_label;

static id menu_in(id bar, const char *title)
{
    id menu = SEND1(id, SEND0(id, get_class("NSMenu"), "alloc"), "initWithTitle:", string(title));
    id item = NEW("NSMenuItem");
    SEND1(void, item, "setTitle:", string(title));
    SEND1(void, bar, "addItem:", item);
    SEND1(void, item, "setSubmenu:", menu);
    return menu;
}

static id entry(id menu, int command, const char *key)
{
    id item = SEND3(id, menu, "addItemWithTitle:action:keyEquivalent:", string(app_title(command)), selector("do:"), string(key));
    items[command - DO_SETTINGS] = item;
    return does(item, 0, command);
}

static void line(id menu)
{
    SEND1(void, menu, "addItem:", SEND0(id, get_class("NSMenuItem"), "separatorItem"));
}

/* The volume, in the menu itself: a slider between its name and its value. */
static void make_level(id menu)
{
    id box = made("NSView", (Rect){0, 0, 260, 30}), item = SEND0(id, get_class("NSMenuItem"), "new");
    label(box, (Rect){20, 6, 60, 18}, "Volume", PLAIN);
    level_slider = ui_slider(box, 82, 3, 120, DO_LEVEL);
    level_label = label(box, (Rect){206, 6, 50, 18}, "", PLAIN);
    if (understands(item, "setView:"))
        SEND1(void, item, "setView:", box);
    SEND1(void, menu, "addItem:", item);
}

void sys_words(void)
{
    id bar = NEW("NSMenu"), menu = menu_in(bar, "Re:coded");
    entry(menu, DO_SETTINGS, ",");
    entry(menu, DO_KEYS, "k");
    line(menu);
    SEND3(id, menu, "addItemWithTitle:action:keyEquivalent:", string(say("Hide Re:coded")), selector("hide:"), string("h"));
    line(menu);
    entry(menu, DO_LAUNCHER, "");
    entry(menu, DO_QUIT, "q");
    menu = menu_in(bar, say("File"));
    entry(menu, DO_ROM, "o");
    entry(menu, DO_FOLDER, "");
    entry(menu, DO_EXPORT, "");
    menu = menu_in(bar, say("View"));
    entry(menu, DO_SIDE, "l");
    line(menu);
    entry(menu, DO_SIZE + 2, "1");
    entry(menu, DO_SIZE + 3, "2");
    entry(menu, DO_SIZE + 4, "3");
    entry(menu, DO_SIZE + 6, "4");
    line(menu);
    for (int i = 1; i <= 4; i *= 2)
        entry(menu, DO_DETAIL + i, "");
    entry(menu, DO_FINE, "");
    entry(menu, DO_CRISP, "");
    entry(menu, DO_SMOOTH, "");
    line(menu);
    entry(menu, DO_ENGINE + DRAW_SYSTEM, "");
    entry(menu, DO_ENGINE + DRAW_VULKAN, "");
    entry(menu, DO_ENGINE + DRAW_PROCESSOR, "");
    line(menu);
    entry(menu, DO_WIDE, "e");
    entry(menu, DO_LOWER, "");
    entry(menu, DO_STRETCH, "");
    entry(menu, DO_CORNER, "");
    entry(menu, DO_HIDDEN, "b");
    line(menu);
    entry(menu, DO_RATE, "");
    /* The system's own command: it would add another one to the menu. */
    id full = SEND3(id, menu, "addItemWithTitle:action:keyEquivalent:", string(app_title(DO_FULL)), selector("toggleFullScreen:"), string("f"));
    SEND1(void, full, "setKeyEquivalentModifierMask:", 1ul << 20 | 1ul << 18); /* control and command */
    menu = menu_in(bar, say("Sound"));
    entry(menu, DO_SOUND, "u");
    make_level(menu);
    entry(menu, DO_LOUDER, "+");
    entry(menu, DO_SOFTER, "-");
    menu = menu_in(bar, say("Help"));
    entry(menu, DO_LATEST, "");
    entry(menu, DO_STATE, "d");
    SEND1(void, SEND0(id, get_class("NSApplication"), "sharedApplication"), "setMainMenu:", bar);
    sys_menus();
}

void sys_menus(void)
{
    char text[16];
    for (int i = 0; i < DO_PLAY - DO_SETTINGS; i++)
        if (items[i])
            SEND1(void, items[i], "setState:", (long)app_is_on(DO_SETTINGS + i));
    snprintf(text, sizeof text, "%d %%", sound_on ? sound_level : 0);
    SEND1(void, level_slider, "setDoubleValue:", sound_on ? (double)sound_level : 0.0);
    SEND1(void, level_label, "setStringValue:", string(text));
}

/* ----------------------------------------------------------------------------- */

static int play_now; /* the program was started again for another ROM */

static void on_launch(id self, SEL name, id note)
{
    launched = 1;
    hear_sleep(self);
    SEND1(void, SEND0(id, get_class("NSApplication"), "sharedApplication"), "activateIgnoringOtherApps:", YES);
    if (play_now)
        app_do(DO_PLAY, 0);
    if (!app_playing)
        app_open_settings(PAGE_PICTURE);
    id timer = SEND5(id, get_class("NSTimer"), "timerWithTimeInterval:target:selector:userInfo:repeats:", 1.0 / 120, self,
                     selector("tick:"), (id)0, YES);
    for (int i = 0; i < 3; i++)
        SEND2(void, SEND0(id, get_class("NSRunLoop"), "currentRunLoop"), "addTimer:forMode:", timer, run_mode(i));
    if (*dropped)
        app_offer_rom(dropped, 0);
}

int main(int count, char **words)
{
    for (int i = 1; i < count; i++)
        play_now |= !strcmp(words[i], "--play");
    find_places();
    open_system();
    id pool = autorelease_push ? autorelease_push() : NEW("NSAutoreleasePool");
    id application = SEND0(id, get_class("NSApplication"), "sharedApplication");
    app_read_choices();
    id cls = new_class(get_class("NSObject"), "RecodedDelegate", 0);
    add_to(cls, "applicationDidFinishLaunching:", (void *)on_launch, "v@:@");
    add_to(cls, "application:openFile:", (void *)on_open, BOOL_CODE "@:@@");
    add_to(cls, "applicationSupportsSecureRestorableState:", (void *)always_for, BOOL_CODE "@:@");
    add_to(cls, "applicationWillTerminate:", (void *)on_quit, "v@:@");
    add_to(cls, "windowShouldClose:", (void *)on_close, BOOL_CODE "@:@");
    add_to(cls, "windowWillClose:", (void *)on_quit, "v@:@");
    add_to(cls, "windowDidEnterFullScreen:", (void *)on_full, "v@:@");
    add_to(cls, "windowDidExitFullScreen:", (void *)on_not_full, "v@:@");
    add_to(cls, "tabView:didSelectTabViewItem:", (void *)on_tab, "v@:@@");
    add_to(cls, "tick:", (void *)on_tick, "v@:@");
    add_to(cls, "beat:", (void *)on_beat, "v@:@");
    add_to(cls, "do:", (void *)on_do, "v@:@");
    add_to(cls, "sleep:", (void *)on_sleep, "v@:@");
    add_to(cls, "wake:", (void *)on_wake, "v@:@");
    add_to(cls, "dark:", (void *)on_dark, "v@:@");
    add_to(cls, "light:", (void *)on_light, "v@:@");
    use_class(cls);
    delegate = NEW("RecodedDelegate");
    if (understands(application, "setActivationPolicy:"))
        SEND1(Bool, application, "setActivationPolicy:", 0l); /* a normal application, with a menu bar */
    sys_words();
    SEND1(void, application, "setDelegate:", delegate);
    SEND0(void, application, "run");
    if (autorelease_pop)
        autorelease_pop(pool);
    return 0;
}
