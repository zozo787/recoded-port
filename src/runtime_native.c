/*
 * The native program around the converted game: memory, files, clocks and
 * threads, for Linux and macOS (x86-64 and arm64) and for Windows (x86-64). The game asks for them
 * through the functions named khn_* in platform_wasm.c and cpu.c.
 *
 * Usage: kh_eu <your dump of the EU cartridge>
 */
#define _GNU_SOURCE
#include "game.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <execinfo.h>
#include <sys/mman.h>
#endif

#include "journal.h"
#include "khn_layout.h"
#include "khn_reset.h"
#include "runtime_native.h"

struct w2c_khn {
    int unused;
};
static struct w2c_khn host;
w2c_game khn_game;
static u8 *ram; /* the game's memory */
static int argument_count;
static char **arguments;

u8 *khn_memory(void)
{
    return ram;
}

/* --- Hooks (hooks.h) ------------------------------------------------------ */

#define IO_ALIAS (KHN_IO + 0x400000u) /* DS 0x04400000: host.h, KH_IO_ALIAS */

u64 khn_io_load(w2c_game *g, u32 off, int size)
{
    w2c_game_kh_io_before(g, 0x04000000u + off, (u32)size);
    u64 v = 0;
    memcpy(&v, ram + IO_ALIAS + off, (size_t)size);
    return v;
}

void khn_io_store(w2c_game *g, u32 off, int size, u64 value)
{
    w2c_game_kh_io_before(g, 0x04000000u + off, (u32)size);
    memcpy(ram + IO_ALIAS + off, &value, (size_t)size);
    w2c_game_kh_io_after_write(g, 0x04000000u + off, (u32)size);
}

static void report(const char *what)
{
    void *at[62]; /* the most Windows gives at once */
    journal_note("the game has stopped: %s", what);
    journal_last_words();
    w2c_game_kh_crash_context(&khn_game);
#if defined(_WIN32)
    int n = CaptureStackBackTrace(0, 62, at, 0);
    for (int i = 0; i < n; i++) /* from the program's start, for its .pdb */
        fprintf(stderr, "  +%llx\n", (unsigned long long)((char *)at[i] - (char *)GetModuleHandleW(0)));
#else
    int n = backtrace(at, 62);
    char **names = backtrace_symbols(at, n);
    for (int i = 0; names && i < n; i++)
        fprintf(stderr, "  %s\n", names[i]);
#endif
    khn_finish(1);
    exit(1);
}

void khn_trap(wasm_rt_trap_t code)
{
    report(wasm_rt_strerror(code));
}

#if defined(_WIN32)
/* A fault nobody wanted, in any thread. */
static LONG WINAPI fault(EXCEPTION_POINTERS *is)
{
    char text[120];
    const EXCEPTION_RECORD *what = is->ExceptionRecord;
    snprintf(text, sizeof text, "exception %08lx at +%llx, address %llx", what->ExceptionCode,
             (unsigned long long)((char *)what->ExceptionAddress - (char *)GetModuleHandleW(0)),
             what->NumberParameters > 1 ? (unsigned long long)what->ExceptionInformation[1] : 0ull);
    report(text);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
static void asked(int sig)
{
    report("stopped by SIGQUIT here");
}
#endif

u32 khn_redirect(w2c_game *g, u32 function)
{
    u32 fn = w2c_game_kh_code_redirect(g, function);
    if (!fn) {
        char text[80];
        snprintf(text, sizeof text, "call to %08x, where there is no function", function);
        report(text);
    }
    return fn;
}

/* --- Threads: a native stack each ------------------------------------------ */

/* void khn_switch(void **save, void *load): keep this stack's registers on it,
   leave its pointer in *save and go on from another. Windows does it itself
   (fibers), and there the pointer names a fiber. */
#if defined(__APPLE__)
#define SYM(name) "_" name
#else
#define SYM(name) name
#endif
void khn_switch(void **save, void *load);
void khn_enter(void);
void khn_thread_main(void);
#if defined(_WIN32)
void khn_switch(void **save, void *load)
{
    *save = GetCurrentFiber();
    SwitchToFiber(load);
}

static void WINAPI enter_fiber(void *unused)
{
    khn_thread_main();
}
#elif defined(__x86_64__)
__asm__(".text\n.globl " SYM("khn_switch") "\n" SYM("khn_switch") ":\n"
        "  push %rbp\n  push %rbx\n  push %r12\n  push %r13\n  push %r14\n  push %r15\n"
        "  mov %rsp, (%rdi)\n  mov %rsi, %rsp\n"
        "  pop %r15\n  pop %r14\n  pop %r13\n  pop %r12\n  pop %rbx\n  pop %rbp\n  ret\n"
        ".globl " SYM("khn_enter") "\n" SYM("khn_enter") ":\n"
        "  xor %ebp, %ebp\n  call " SYM("khn_thread_main") "\n  ud2\n");
#define FRAME_WORDS 9 /* six registers, the return address, and room so that calls find the stack aligned */
#define FRAME_RETURN 6
#elif defined(__aarch64__)
__asm__(".text\n.p2align 2\n.globl " SYM("khn_switch") "\n" SYM("khn_switch") ":\n"
        "  sub sp, sp, #160\n"
        "  stp x19, x20, [sp, #0]\n  stp x21, x22, [sp, #16]\n  stp x23, x24, [sp, #32]\n"
        "  stp x25, x26, [sp, #48]\n  stp x27, x28, [sp, #64]\n  stp x29, x30, [sp, #80]\n"
        "  stp d8, d9, [sp, #96]\n  stp d10, d11, [sp, #112]\n  stp d12, d13, [sp, #128]\n"
        "  stp d14, d15, [sp, #144]\n"
        "  mov x9, sp\n  str x9, [x0]\n  mov sp, x1\n"
        "  ldp x19, x20, [sp, #0]\n  ldp x21, x22, [sp, #16]\n  ldp x23, x24, [sp, #32]\n"
        "  ldp x25, x26, [sp, #48]\n  ldp x27, x28, [sp, #64]\n  ldp x29, x30, [sp, #80]\n"
        "  ldp d8, d9, [sp, #96]\n  ldp d10, d11, [sp, #112]\n  ldp d12, d13, [sp, #128]\n"
        "  ldp d14, d15, [sp, #144]\n"
        "  add sp, sp, #160\n  ret\n"
        ".p2align 2\n.globl " SYM("khn_enter") "\n" SYM("khn_enter") ":\n"
        "  mov x29, xzr\n  bl " SYM("khn_thread_main") "\n  brk #1\n");
#define FRAME_WORDS 22
#define FRAME_RETURN 11
#else
#error "no thread switch for this processor"
#endif

#define STACK_SIZE (1u << 20)
#define FIRST_STACK_SIZE (16u << 20) /* the game's main thread */
#define MAX_STACKS 32
typedef struct {
    void *sp;     /* where it stopped */
    u8 *memory;
    u32 shadow;   /* the game's stack pointer for it (memory variables) */
    int used, dead;
} Stack;
static Stack stacks[MAX_STACKS];
static Stack *running = &stacks[0];

/* What each context the game has goes to: a stack, or a fresh start. */
static struct {
    u32 context;
    Stack *stack;
    int fresh;
} contexts[64];

static int context_slot(u32 context)
{
    int free_slot = -1;
    for (int i = 0; i < 64; i++) {
        if (contexts[i].context == context)
            return i;
        if (!contexts[i].context && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        report("too many thread contexts");
    contexts[free_slot].context = context;
    return free_slot;
}

/* khn_run's own place while the game runs, on stacks of its own: it can be left
   from any of them, to end or to start again. */
static void *outside;
static int result, restarting;
static u32 restart_parameter;

static void go_outside(void)
{
    void *here;
    khn_switch(&here, outside);
}

void w2c_khn_restart(struct w2c_khn *h, u32 parameter)
{
    restarting = 1;
    restart_parameter = parameter;
    go_outside();
}

u32 w2c_khn_restart_parameter(struct w2c_khn *h) { return restart_parameter; }

/* The first thing a stack runs. */
void khn_thread_main(void)
{
    if (running == &stacks[0]) {
        result = (int)w2c_game_kh_start(&khn_game);
        go_outside();
    }
    w2c_game_kh_thread_start(&khn_game);
    report("a thread returned");
}

static void prepare_stack(Stack *s, size_t size)
{
#if defined(_WIN32)
    if (s->sp)
        DeleteFiber(s->sp);
    s->sp = CreateFiberEx(0x10000, size, FIBER_FLAG_FLOAT_SWITCH, enter_fiber, 0);
    if (!s->sp)
        report("no memory for a thread");
    s->used = 1;
    s->dead = 0;
#else
    if (!s->memory) {
        s->memory = mmap(0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (s->memory == MAP_FAILED)
            report("no memory for a thread");
        mprotect(s->memory, 0x4000, PROT_NONE);
    }
    s->used = 1;
    s->dead = 0;
    void **frame = (void **)(s->memory + size) - FRAME_WORDS;
    memset(frame, 0, FRAME_WORDS * sizeof *frame);
    frame[FRAME_RETURN] = (void *)khn_enter;
    s->sp = frame;
#endif
}

static Stack *new_stack(void)
{
    for (int i = 1; i < MAX_STACKS; i++) {
        Stack *s = &stacks[i];
        if (s->used && !(s->dead && s != running))
            continue;
        prepare_stack(s, STACK_SIZE);
        s->shadow = w2c_game_kh_shadow_top(&khn_game, (u32)i);
        return s;
    }
    report("too many threads");
    return 0;
}

/* OS_InitContext: whatever ran in this context is over. */
void w2c_khn_context_fresh(struct w2c_khn *h, u32 context)
{
    int i = context_slot(context);
    if (contexts[i].stack)
        contexts[i].stack->dead = 1;
    contexts[i].stack = 0;
    contexts[i].fresh = 1;
}

void w2c_khn_context_save(struct w2c_khn *h, u32 context)
{
    int i = context_slot(context);
    contexts[i].stack = running;
    contexts[i].fresh = 0;
}

void w2c_khn_context_load(struct w2c_khn *h, u32 context)
{
    int i = context_slot(context);
    if (contexts[i].fresh) {
        contexts[i].stack = new_stack();
        contexts[i].fresh = 0;
    }
    Stack *from = running, *to = contexts[i].stack;
    if (!to)
        report("a thread context nobody saved");
    if (to == from)
        return;
    u32 *pointer = w2c_game_0x5F_stack_pointer(&khn_game);
    from->shadow = *pointer;
    *pointer = to->shadow;
    running = to;
    khn_switch(&from->sp, to->sp);
}

/* --- Files, clocks, memory -------------------------------------------------- */

static _Atomic u64 last_write; /* to a file: the save */

void w2c_khn_sleep_ns(struct w2c_khn *h, u64 ns);

static u64 now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u64)t.tv_sec * 1000000000u + (u64)t.tv_nsec;
}

u64 w2c_khn_now_ns(struct w2c_khn *h)
{
    return front_clock(now_ns());
}

int khn_writing(void)
{
    return last_write && now_ns() - last_write < 700000000u;
}

void khn_wait_for_save(void)
{
    for (int i = 0; i < 300 && khn_writing(); i++)
        w2c_khn_sleep_ns(0, 10000000);
}

static char *text(u32 at)
{
    return (char *)ram + at;
}

static u32 give(const char *s, u32 out, u32 size)
{
    if (!s || strlen(s) >= size)
        return (u32)-1;
    strcpy(text(out), s);
    return (u32)strlen(s);
}

void w2c_khn_write(struct w2c_khn *h, u32 p, u32 n)
{
    char words[1100]; /* kh_log's are shorter */
    if (n >= sizeof words) {
        fwrite(ram + p, 1, n, stderr);
        return;
    }
    memcpy(words, ram + p, n);
    words[n] = 0;
    journal_clean(words); /* a file that cannot be read or written is named */
    fputs(words, stderr);
}
void w2c_khn_exit(struct w2c_khn *h, u32 code) { khn_finish((int)code); exit((int)code); }
u32 w2c_khn_env(struct w2c_khn *h, u32 name, u32 out, u32 size) { return give(getenv(text(name)), out, size); }
u32 w2c_khn_arg(struct w2c_khn *h, u32 i, u32 out, u32 size)
{
    return (int)i < argument_count ? give(arguments[i], out, size) : (u32)-1;
}

#if defined(_WIN32)
/* Names of files are UTF-8 everywhere in the port. */
static int open_file(const char *name, int writable)
{
    wchar_t wide[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 1024))
        return -1;
    return _wopen(wide, (writable ? _O_RDWR | _O_CREAT : _O_RDONLY) | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
}

FILE *khn_fopen(const char *path, const char *mode)
{
    wchar_t wide[1024], how[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024) || !MultiByteToWideChar(CP_UTF8, 0, mode, -1, how, 8))
        return 0;
    return _wfopen(wide, how);
}

int khn_put_in_place(const char *from, const char *to)
{
    wchar_t is[1024], will_be[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, from, -1, is, 1024))
        return 0;
    if (to && MultiByteToWideChar(CP_UTF8, 0, to, -1, will_be, 1024) && MoveFileExW(is, will_be, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return 1;
    DeleteFileW(is);
    return 0;
}

void khn_setenv(const char *name, const char *value)
{
    _putenv_s(name, value);
}

static ssize_t pread(int fd, void *to, unsigned n, s64 at)
{
    return _lseeki64(fd, at, SEEK_SET) < 0 ? -1 : _read(fd, to, n);
}

static ssize_t pwrite(int fd, const void *from, unsigned n, s64 at)
{
    return _lseeki64(fd, at, SEEK_SET) < 0 ? -1 : _write(fd, from, n);
}
#else
static int open_file(const char *name, int writable)
{
    return open(name, writable ? O_RDWR | O_CREAT : O_RDONLY, 0644);
}

FILE *khn_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int khn_put_in_place(const char *from, const char *to)
{
    if (to && !rename(from, to))
        return 1;
    remove(from);
    return 0;
}

void khn_setenv(const char *name, const char *value)
{
    setenv(name, value, 1);
}
#endif

#define FILES 64
static u8 is_open[FILES]; /* those of the game, to close when it starts again */

u32 w2c_khn_open(struct w2c_khn *h, u32 path, u32 writable)
{
    int fd = open_file(text(path), (int)writable);
    if (fd >= 0 && fd < FILES)
        is_open[fd] = 1;
    return (u32)fd;
}

void w2c_khn_close(struct w2c_khn *h, u32 fd)
{
    if (fd < FILES)
        is_open[fd] = 0;
    close((int)fd);
}

u32 w2c_khn_read_at(struct w2c_khn *h, u32 fd, u64 at, u32 p, u32 n)
{
    double from = journal_now();
    while (n) {
        ssize_t r = pread((int)fd, ram + p, n, (off_t)at);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return (u32)-1;
        at += (u64)r;
        p += (u32)r;
        n -= (u32)r;
    }
    journal_spent(SPENT_READING, journal_now() - from);
    return 0;
}

u32 w2c_khn_write_at(struct w2c_khn *h, u32 fd, u64 at, u32 p, u32 n)
{
    last_write = now_ns();
    while (n) {
        ssize_t r = pwrite((int)fd, ram + p, n, (off_t)at);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return (u32)-1;
        at += (u64)r;
        p += (u32)r;
        n -= (u32)r;
    }
    return 0;
}

u64 w2c_khn_file_size(struct w2c_khn *h, u32 fd)
{
#if defined(_WIN32)
    s64 size = _filelengthi64((int)fd);
    return size < 0 ? 0 : (u64)size;
#else
    struct stat st;
    return fstat((int)fd, &st) ? 0 : (u64)st.st_size;
#endif
}
u32 w2c_khn_truncate(struct w2c_khn *h, u32 fd, u32 n) { return ftruncate((int)fd, n) ? (u32)-1 : 0; }

u64 w2c_khn_wall_seconds(struct w2c_khn *h) { return (u64)time(0); }
void w2c_khn_sleep_ns(struct w2c_khn *h, u64 ns)
{
    double from = journal_now();
#if defined(_WIN32)
    /* A Sleep() lasts up to 15 ms more than asked. */
    static HANDLE timer;
    if (!timer)
        timer = CreateWaitableTimerExW(0, 0, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    LARGE_INTEGER units = {.QuadPart = -(s64)(ns / 100)};
    if (timer && SetWaitableTimer(timer, &units, 0, 0, 0, 0))
        WaitForSingleObject(timer, INFINITE);
    else
        Sleep((DWORD)(ns / 1000000));
#else
    struct timespec t = {(time_t)(ns / 1000000000u), (long)(ns % 1000000000u)};
    nanosleep(&t, 0);
#endif
    if (h) /* the game: the window waits too, for a save */
        journal_spent(SPENT_WAITING, journal_now() - from);
}

/* --- The window (front.c) ---------------------------------------------------- */

void w2c_khn_told(struct w2c_khn *h, u32 at) { journal_told((const Told *)(ram + at)); }
void w2c_khn_paused(struct w2c_khn *h, u32 how) { journal_paused((int)how, journal_now()); }
void w2c_khn_menu(struct w2c_khn *h, u32 page) { journal_menu((int)page, journal_now()); }
u32 w2c_khn_window_open(struct w2c_khn *h) { return (u32)front_open(); }
u32 w2c_khn_window_input(struct w2c_khn *h) { return front_input(); }
u32 w2c_khn_window_scale(struct w2c_khn *h) { return (u32)front_scale(); }
void w2c_khn_window_picture(struct w2c_khn *h, u32 top, u32 top_scale, u32 bottom, u32 bottom_scale)
{
    front_picture(ram + top, (int)top_scale, ram + bottom, (int)bottom_scale);
}
void w2c_khn_raster(struct w2c_khn *h, u32 frame) { raster_draw(ram, frame); }
u32 w2c_khn_raster_ahead(struct w2c_khn *h, u32 frame) { return (u32)raster_ahead(ram, frame); }
void w2c_khn_window_sound(struct w2c_khn *h, u32 samples, u32 frames)
{
    front_sound((const s16 *)(ram + samples), frames);
}

/* ---------------------------------------------------------------------------- */

/* The game as it is before it starts, whatever ran before. */
static void prepare_game(void)
{
    if (ram) {
        wasm2c_game_free(&khn_game);
        for (int i = 0; i < FILES; i++)
            if (is_open[i])
                w2c_khn_close(&host, (u32)i);
        memset(contexts, 0, sizeof contexts);
        for (int i = 0; i < MAX_STACKS; i++)
            stacks[i].used = 0;
    }
    memset(&khn_game, 0, sizeof khn_game);
    wasm2c_game_instantiate(&khn_game, &host);
    ram = w2c_game_memory(&khn_game)->data;
    if (w2c_game_kh_check_layout(&khn_game) != KHN_IO)
        report("khn_layout.h is not this build's");
    /* What the Linux build's tool writes into the program (overlay.c). */
    memcpy(ram + KHN_RESET_TABLE, khn_reset, sizeof khn_reset);
    *(u32 *)(ram + KHN_RESET_COUNT) = sizeof khn_reset / sizeof khn_reset[0];
    running = &stacks[0];
    prepare_stack(running, FIRST_STACK_SIZE);
}

int khn_run(int argc, char **argv)
{
    argument_count = argc;
    arguments = argv;
    wasm_rt_init();
#if defined(_WIN32)
    ConvertThreadToFiberEx(0, FIBER_FLAG_FLOAT_SWITCH);
    SetUnhandledExceptionFilter(fault);
#else
    signal(SIGQUIT, asked);
#endif
    do {
        prepare_game();
        restarting = 0;
        khn_switch(&outside, running->sp);
    } while (restarting);
    return result;
}
