/*
 * Linux i386: the only file of the host shell that talks to the operating
 * system. Process entry, files, monotonic clock, sleep, logging and the crash
 * report, through raw system calls: the game brings its own C library (MSL),
 * so the host links no other.
 *
 * Another platform replaces this file and keeps the interface of host.h.
 */
#include "host.h"
#include "raster.h"

#define SYS_exit_group 252
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS__llseek 140
#define SYS_nanosleep 162
#define SYS_rt_sigaction 174
#define SYS_rt_sigprocmask 175
#define SYS_clock_gettime 265
#define SYS_setitimer 104
#define SYS_mprotect 125
#define SYS_ftruncate 93
#define SYS_mmap2 192
#define SYS_memfd_create 356
#define SYS_fork 2
#define SYS_execve 11
#define SYS_pipe 42
#define SYS_dup2 63
#define SYS_fcntl64 221
#define SYS_getpid 20
#define SYS_pread64 180
#define SYS_pwrite64 181

static long kh_syscall(long n, long a, long b, long c, long d, long e)
{
    long r;
    __asm__ volatile("push %%ebx\n\tmov %2, %%ebx\n\tint $0x80\n\tpop %%ebx"
                     : "=a"(r)
                     : "a"(n), "r"(a), "c"(b), "d"(c), "S"(d), "D"(e)
                     : "memory");
    return r;
}

static char **kh_envp, **kh_argv;
enum { NAMES = 1024 }; /* variables, at most */

int kh_vformat(char *buf, int size, const char *fmt, __builtin_va_list ap);

static void write_all(int fd, const char *p, int n)
{
    while (n > 0) {
        long r = kh_syscall(SYS_write, fd, (long)p, n, 0, 0);
        if (r <= 0)
            return;
        p += r;
        n -= r;
    }
}

void kh_log(const char *fmt, ...)
{
    char buf[1024];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = kh_vformat(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    write_all(2, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
}

void kh_fatal(const char *fmt, ...)
{
    char buf[1024];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = kh_vformat(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    write_all(2, "kh_eu: ", 7);
    write_all(2, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
    write_all(2, "\n", 1);
    kh_syscall(SYS_exit_group, 1, 0, 0, 0, 0);
    for (;;) {
    }
}

/* No window (common has one). */
void kh_told(const Told *is) { (void)is; }
void kh_paused(int how) { (void)how; }
void kh_menu(int page) { (void)page; }
int kh_raster_ahead(const Raster *frame) { (void)frame; return 0; } /* no graphics chip here */
int kh_window_open(void) { return 0; }
void kh_window_picture(const void *top, int top_scale, const void *bottom, int bottom_scale)
{
    (void)top; (void)top_scale; (void)bottom; (void)bottom_scale;
}
int kh_window_scale(void) { return 0; }
kh_u32 kh_window_input(void) { return 0; }
void kh_window_sound(const kh_s16 *samples, kh_u32 frames) { (void)samples; (void)frames; }

void kh_exit(int code)
{
    kh_syscall(SYS_exit_group, code, 0, 0, 0, 0);
    for (;;) {
    }
}

/* ------------------------------------------------------------------ */
/* Environment */

const char *kh_getenv(const char *name)
{
    for (char **e = kh_envp; e && *e; e++) {
        const char *a = name, *b = *e;
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (!*a && *b == '=')
            return b + 1;
    }
    return 0;
}

int kh_env_flag(const char *name)
{
    const char *v = kh_getenv(name);
    return v && *v && *v != '0';
}

struct kh_sigaction {
    void (*handler)(int, void *, void *);
    unsigned long flags;
    void (*restorer)(void);
    unsigned long mask[2];
};

/* ------------------------------------------------------------------ */
/* Files */

int kh_file_open(const char *path, int writable)
{
    /* O_RDONLY, or O_RDWR | O_CREAT. */
    long fd = kh_syscall(SYS_open, (long)path, writable ? (2 | 0100) : 0, 0644, 0, 0);
    return fd < 0 ? -1 : (int)fd;
}

void kh_file_close(int fd)
{
    kh_syscall(SYS_close, fd, 0, 0, 0, 0);
}

/* At an offset, without the descriptor's own position: runs forked from a
   checkpoint share their descriptors. */
int kh_file_read(int fd, kh_u64 offset, void *dst, kh_u32 size)
{
    char *p = dst;
    while (size) {
        long r = kh_syscall(SYS_pread64, fd, (long)p, size, (long)(offset & 0xFFFFFFFFu), (long)(offset >> 32));
        if (r <= 0)
            return -1;
        p += r;
        offset += (kh_u64)r;
        size -= r;
    }
    return 0;
}

int kh_file_write(int fd, kh_u64 offset, const void *src, kh_u32 size)
{
    const char *p = src;
    while (size) {
        long r = kh_syscall(SYS_pwrite64, fd, (long)p, size, (long)(offset & 0xFFFFFFFFu), (long)(offset >> 32));
        if (r <= 0)
            return -1;
        p += r;
        offset += (kh_u64)r;
        size -= r;
    }
    return 0;
}

kh_u64 kh_file_size(int fd)
{
    long long result = 0;
    if (kh_syscall(SYS__llseek, fd, 0, 0, (long)&result, 2 /* SEEK_END */) < 0)
        return 0;
    return (kh_u64)result;
}

int kh_file_truncate(int fd, kh_u32 size)
{
    return kh_syscall(SYS_ftruncate, fd, (long)size, 0, 0, 0) < 0 ? -1 : 0;
}

/* Write to a pipe: no seek, and a write cut short by the tick signal goes on. */
int kh_stream_write(int fd, const void *src, kh_u32 size)
{
    const char *p = src;
    while (size) {
        long r = kh_syscall(SYS_write, fd, (long)p, size, 0, 0);
        if (r == -4 /* EINTR */ || r == -11 /* EAGAIN */)
            continue;
        if (r <= 0)
            return -1;
        p += r;
        size -= r;
    }
    return 0;
}

/* Start `/bin/sh -c command` with its standard input on a pipe; returns the
   pipe's end to write to, or -1. A reader that goes away makes writes fail
   instead of killing the process (SIGPIPE ignored). */
int kh_spawn_writer(const char *command)
{
    int fds[2];
    if (kh_syscall(SYS_pipe, (long)fds, 0, 0, 0, 0) < 0)
        return -1;
    /* A deeper pipe (1 MB, F_SETPIPE_SZ) rides out a slow start of the reader. */
    kh_syscall(SYS_fcntl64, fds[1], 1031, 1 << 20, 0, 0);
    struct kh_sigaction ignore = {(void (*)(int, void *, void *))1 /* SIG_IGN */, 0, 0, {0, 0}};
    kh_syscall(SYS_rt_sigaction, 13 /* SIGPIPE */, (long)&ignore, 0, 8, 0);
    long pid = kh_syscall(SYS_fork, 0, 0, 0, 0, 0);
    if (pid == 0) {
        static const char sh[] = "/bin/sh", dash_c[] = "-c";
        const char *args[] = {sh, dash_c, command, 0};
        kh_syscall(SYS_close, fds[1], 0, 0, 0, 0);
        kh_syscall(SYS_dup2, fds[0], 0, 0, 0, 0);
        kh_syscall(SYS_close, fds[0], 0, 0, 0, 0);
        kh_syscall(SYS_execve, (long)sh, (long)args, (long)kh_envp, 0, 0);
        kh_syscall(SYS_exit_group, 127, 0, 0, 0, 0);
    }
    kh_syscall(SYS_close, fds[0], 0, 0, 0, 0);
    if (pid < 0) {
        kh_syscall(SYS_close, fds[1], 0, 0, 0, 0);
        return -1;
    }
    return fds[1];
}

/* ------------------------------------------------------------------ */
/* Time */

/* The kernel's vDSO clock_gettime, found at start-up (find_vdso_clock):
   the clock is read often, and a system call costs microseconds. */
static int (*vdso_clock_gettime)(long clock, void *ts);

kh_u64 kh_now_ns(void)
{
    struct {
        long sec, nsec;
    } ts;
    if (!vdso_clock_gettime || vdso_clock_gettime(1 /* CLOCK_MONOTONIC */, &ts))
        kh_syscall(SYS_clock_gettime, 1 /* CLOCK_MONOTONIC */, (long)&ts, 0, 0, 0);
    return (kh_u64)ts.sec * 1000000000ull + (kh_u64)ts.nsec;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* __vdso_clock_gettime in the vDSO image the kernel names in the auxiliary
   vector (AT_SYSINFO_EHDR), through its dynamic symbol table. */
static void find_vdso_clock(char **envp)
{
    while (*envp)
        envp++;
    const unsigned char *image = 0;
    for (unsigned *av = (unsigned *)(envp + 1); av[0]; av += 2)
        if (av[0] == 33 /* AT_SYSINFO_EHDR */)
            image = (const unsigned char *)(unsigned long)av[1];
    if (!image || image[0] != 0x7F || image[4] != 1 /* ELFCLASS32 */)
        return;
    unsigned phoff = *(const unsigned *)(image + 28);
    unsigned phnum = *(const unsigned short *)(image + 44);
    unsigned long bias = 0;
    int loaded = 0;
    const unsigned *dyn = 0;
    for (unsigned i = 0; i < phnum; i++) {
        const unsigned *ph = (const unsigned *)(image + phoff + i * 32);
        if (ph[0] == 1 && !loaded++) /* PT_LOAD: p_vaddr at [2] */
            bias = (unsigned long)image - ph[2];
        else if (ph[0] == 2) /* PT_DYNAMIC */
            dyn = (const unsigned *)(unsigned long)ph[2];
    }
    if (!loaded || !dyn)
        return;
    dyn = (const unsigned *)((const unsigned char *)dyn + bias);
    const unsigned *hash = 0;
    const char *strtab = 0;
    const unsigned *symtab = 0;
    for (; dyn[0]; dyn += 2) {
        const void *at = (const unsigned char *)(unsigned long)dyn[1] + bias;
        if (dyn[0] == 4)
            hash = at;
        else if (dyn[0] == 5)
            strtab = at;
        else if (dyn[0] == 6)
            symtab = at;
    }
    if (!hash || !strtab || !symtab)
        return;
    for (unsigned i = 0; i < hash[1]; i++) { /* nchain: the number of symbols */
        const unsigned *sym = symtab + i * 4; /* st_name, st_value, st_size, info */
        if (sym[1] && same(strtab + sym[0], "__vdso_clock_gettime"))
            vdso_clock_gettime = (int (*)(long, void *))(unsigned long)(sym[1] + bias);
    }
}

/* Seconds since 1970-01-01 UTC (the wall clock, for the DS real-time clock). */
kh_s64 kh_wall_seconds(void)
{
    struct {
        long sec, nsec;
    } ts = {0, 0};
    kh_syscall(SYS_clock_gettime, 0 /* CLOCK_REALTIME */, (long)&ts, 0, 0, 0);
    return (kh_s64)(unsigned long)ts.sec;
}

void kh_sleep_ns(kh_u64 ns)
{
    struct {
        long sec, nsec;
    } ts = {(long)(ns / 1000000000ull), (long)(ns % 1000000000ull)};
    kh_syscall(SYS_nanosleep, (long)&ts, 0, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Crash report */


static void crash(int sig, void *info, void *uctx)
{
    /* i386 ucontext: uc_mcontext.gregs at offset 20; EIP is gregs[14]. */
    unsigned *gregs = (unsigned *)((char *)uctx + 20);
    unsigned addr = info ? ((unsigned *)info)[3] : 0;
    kh_log("\nkh_eu: signal %d at eip %08x, address %08x", sig, gregs[14], addr);
    if (addr - (unsigned)(unsigned long)kh_ds_space < KH_DS_SIZE)
        kh_log(" (DS 0x%08x)", addr - (unsigned)(unsigned long)kh_ds_space + 0x02000000u);
    kh_log("\n  eax %08x ebx %08x ecx %08x edx %08x\n  esi %08x edi %08x ebp %08x esp %08x\n",
           gregs[11], gregs[8], gregs[10], gregs[9], gregs[5], gregs[4], gregs[6], gregs[7]);
    /* Return addresses along the frame-pointer chain (addr2line -e kh_eu.elf). */
    kh_log("  calls:");
    unsigned *fp = (unsigned *)(unsigned long)gregs[6];
    for (int i = 0; i < 24 && fp && ((unsigned long)fp & 3) == 0; i++) {
        unsigned long f = (unsigned long)fp;
        if (f < (unsigned long)gregs[7] || f - (unsigned long)gregs[7] > 0x800000)
            break;
        kh_log(" %08x", fp[1]);
        fp = (unsigned *)(unsigned long)fp[0];
    }
    kh_log("\n");
    kh_crash_context();
    kh_exit(128 + sig);
}

/* ------------------------------------------------------------------ */
/* Trapped page (io.c): the game's view of a page has no access rights, a
   second mapping of the same memory is the shell's. An access by the game
   stops with SIGSEGV; the faulting instruction is copied to a trampoline
   followed by ud2 and run there with the page open; the SIGILL at the ud2
   closes the page and resumes after the original instruction. */

static long kh_mmap2_at(void *addr, unsigned long len, long prot, long flags, long fd, unsigned long pgoff)
{
    long r;
    /* ebp holds the sixth argument; the others are pushed so that no input
       register is lost while ebx and ebp are loaded. */
    long args[6] = {(long)addr, (long)len, prot, flags, fd, (long)pgoff};
    __asm__ volatile("push %%ebx\n\tpush %%ebp\n\t"
                     "mov 0(%%ecx), %%ebx\n\tmov 8(%%ecx), %%edx\n\tmov 12(%%ecx), %%esi\n\t"
                     "mov 16(%%ecx), %%edi\n\tmov 20(%%ecx), %%ebp\n\tmov 4(%%ecx), %%ecx\n\t"
                     "int $0x80\n\tpop %%ebp\n\tpop %%ebx"
                     : "=a"(r)
                     : "a"(SYS_mmap2), "c"(args)
                     : "edx", "esi", "edi", "memory");
    return r;
}

static long kh_mmap2(void *addr, unsigned long len, long prot, long flags, long fd)
{
    return kh_mmap2_at(addr, len, prot, flags, fd, 0);
}

static int mapped(long r)
{
    return (unsigned long)r <= 0xFFFFF000ul;
}

static unsigned char *trap_page;
static unsigned long trap_size;
static unsigned char *trampoline;
static volatile unsigned char *io_alias;
static struct {
    int busy, write, size;
    unsigned next, addr;
} pending;

/* Length of the i386 instruction at p (32-bit code), whether it writes its
   memory operand and the operand's size. -1 for what the decoder does not
   know. */
static int decode(const unsigned char *p, unsigned fault, const unsigned *gregs, int *write, int *size)
{
    const unsigned char *start = p;
    int opsize = 4, twobyte = 0;
    for (;; p++) {
        if (*p == 0x66)
            opsize = 2;
        else if (*p == 0x67)
            return -1;
        else if (*p != 0xF0 && *p != 0xF2 && *p != 0xF3 && *p != 0x2E && *p != 0x36 && *p != 0x3E
                 && *p != 0x26 && *p != 0x64 && *p != 0x65)
            break;
    }
    unsigned op = *p++;
    if (op == 0x0F) {
        twobyte = 1;
        op = *p++;
        if (op == 0x38 || op == 0x3A)
            return -1;
    }
    int modrm = 0, imm = 0, sz = opsize, wr = 0;
    if (!twobyte) {
        if (op < 0x40 && (op & 7) < 4) {
            modrm = 1;
            if (!(op & 1))
                sz = 1;
            wr = !(op & 2) && (op & 0x38) != 0x38;
        } else if (op >= 0x80 && op <= 0x83) {
            modrm = 1;
            imm = op == 0x81 ? opsize : 1;
            if (op != 0x81 && op != 0x83)
                sz = 1;
            wr = ((*p >> 3) & 7) != 7;
        } else if (op >= 0x84 && op <= 0x8F) {
            modrm = 1;
            if (op == 0x84 || op == 0x86 || op == 0x88 || op == 0x8A)
                sz = 1;
            wr = op == 0x86 || op == 0x87 || op == 0x88 || op == 0x89 || op == 0x8C || op == 0x8F;
            if (op == 0x8C || op == 0x8E)
                sz = 2;
        } else if (op >= 0xA0 && op <= 0xA3) {
            imm = 4;
            sz = op & 1 ? opsize : 1;
            wr = op >= 0xA2;
        } else if (op >= 0xA4 && op <= 0xAF && op != 0xA8 && op != 0xA9) {
            sz = op & 1 ? opsize : 1;
            if (op == 0xA4 || op == 0xA5) /* movs: the destination is es:edi */
                wr = fault - gregs[4] < 4u;
            else
                wr = op == 0xAA || op == 0xAB;
        } else if (op == 0xC0 || op == 0xC1 || op == 0xD0 || op == 0xD1 || op == 0xD2 || op == 0xD3) {
            modrm = 1;
            imm = op <= 0xC1;
            if (!(op & 1))
                sz = 1;
            wr = 1;
        } else if (op == 0xC6 || op == 0xC7) {
            modrm = 1;
            imm = op == 0xC6 ? 1 : opsize;
            if (op == 0xC6)
                sz = 1;
            wr = 1;
        } else if (op == 0xF6 || op == 0xF7) {
            int reg = (*p >> 3) & 7;
            modrm = 1;
            if (reg < 2)
                imm = op == 0xF6 ? 1 : opsize;
            if (op == 0xF6)
                sz = 1;
            wr = reg == 2 || reg == 3;
        } else if (op == 0xFE || op == 0xFF) {
            int reg = (*p >> 3) & 7;
            modrm = 1;
            if (op == 0xFE)
                sz = 1;
            wr = reg < 2;
        } else if (op >= 0xD8 && op <= 0xDF) {
            int reg = (*p >> 3) & 7;
            modrm = 1;
            sz = 8;
            wr = (op == 0xD9 && reg >= 2 && reg != 4 && reg != 5) || (op == 0xDB && (reg == 1 || reg == 2 || reg == 3 || reg == 7))
                 || ((op == 0xDD || op == 0xDF) && reg != 0 && reg != 4 && reg != 5);
        } else {
            return -1;
        }
    } else {
        if (op >= 0x90 && op <= 0x9F) {
            modrm = 1;
            sz = 1;
            wr = 1;
        } else if (op == 0xB6 || op == 0xBE) {
            modrm = 1;
            sz = 1;
        } else if (op == 0xB7 || op == 0xBF) {
            modrm = 1;
            sz = 2;
        } else if ((op >= 0x40 && op <= 0x4F) || op == 0xAF || op == 0xA3) {
            modrm = 1;
        } else if (op == 0xAB || op == 0xB3 || op == 0xBB || op == 0xB0 || op == 0xB1 || op == 0xC0
                   || op == 0xC1 || op == 0xA5 || op == 0xAD) {
            modrm = 1;
            if (op == 0xB0 || op == 0xC0)
                sz = 1;
            wr = 1;
        } else if (op == 0xA4 || op == 0xAC || op == 0xBA) {
            modrm = 1;
            imm = 1;
            wr = op != 0xBA || ((*p >> 3) & 7) >= 5;
        } else {
            return -1;
        }
    }
    if (modrm) {
        unsigned m = *p++;
        int mod = m >> 6, rm = m & 7;
        if (mod == 3)
            return -1; /* no memory operand: cannot be the faulting access */
        if (rm == 4) {
            unsigned sib = *p++;
            if (mod == 0 && (sib & 7) == 5)
                p += 4;
        } else if (mod == 0 && rm == 5) {
            p += 4;
        }
        if (mod == 1)
            p += 1;
        else if (mod == 2)
            p += 4;
    }
    p += imm;
    *write = wr;
    *size = sz;
    return (int)(p - start);
}

static void crash(int sig, void *info, void *uctx);

static const int reg_slot[8] = {11, 10, 9, 8, 7, 6, 5, 4}; /* eax..edi in gregs */

/* Length of the ModRM memory operand at p (ModRM byte included); 0 for a
   register operand. */
static int modrm_length(const unsigned char *p)
{
    unsigned m = p[0];
    int mod = m >> 6, rm = m & 7, n = 1;
    if (mod == 3)
        return 0;
    if (rm == 4) {
        n++; /* SIB */
        if (mod == 0 && (p[1] & 7) == 5)
            n += 4;
    } else if (mod == 0 && rm == 5) {
        n += 4;
    }
    return n + (mod == 1 ? 1 : mod == 2 ? 4 : 0);
}

static unsigned get_reg(const unsigned *gregs, int reg, int size)
{
    if (size == 1)
        return reg < 4 ? gregs[reg_slot[reg]] & 0xFF : (gregs[reg_slot[reg - 4]] >> 8) & 0xFF;
    return size == 2 ? gregs[reg_slot[reg]] & 0xFFFF : gregs[reg_slot[reg]];
}

static void set_reg(unsigned *gregs, int reg, int size, unsigned v)
{
    unsigned *r = &gregs[reg_slot[size == 1 && reg >= 4 ? reg - 4 : reg]];
    if (size == 4)
        *r = v;
    else if (size == 2)
        *r = (*r & ~0xFFFFu) | (v & 0xFFFF);
    else if (reg < 4)
        *r = (*r & ~0xFFu) | (v & 0xFF);
    else
        *r = (*r & ~0xFF00u) | (v & 0xFF) << 8;
}

/* The plain loads and stores the compiler emits for register accesses
   (mov, movzx, movsx), done here on the alias: one signal, no page
   protection change. Returns 0 for anything else. */
static int emulate(unsigned *gregs, unsigned addr)
{
    const unsigned char *p = (const unsigned char *)(unsigned long)gregs[14], *start = p;
    int opsize = 4;
    if (*p == 0x66) {
        opsize = 2;
        p++;
    }
    unsigned op = *p++, imm = 0;
    int load = 0, size, reg = 0, ext = 0, n;
    if (op == 0x8B || op == 0x8A || op == 0x89 || op == 0x88) {
        size = op & 1 ? opsize : 1;
        load = op >= 0x8A;
        reg = (*p >> 3) & 7;
        n = modrm_length(p);
    } else if (op == 0xC7 || op == 0xC6) {
        size = op & 1 ? opsize : 1;
        if ((*p >> 3) & 7)
            return 0;
        n = modrm_length(p);
        if (n && size == 4)
            imm = *(const unsigned *)(p + n);
        else if (n && size == 2)
            imm = *(const unsigned short *)(p + n);
        else if (n)
            imm = p[n];
        if (n)
            n += size;
    } else if (op == 0x0F && opsize == 4 && (*p == 0xB6 || *p == 0xB7 || *p == 0xBE || *p == 0xBF)) {
        unsigned op2 = *p++;
        size = op2 & 1 ? 2 : 1;
        ext = op2 >= 0xBE ? 2 : 1;
        load = 1;
        reg = (*p >> 3) & 7;
        n = modrm_length(p);
    } else {
        return 0;
    }
    if (!n)
        return 0;
    unsigned off = addr - (unsigned)(unsigned long)trap_page;
    if (off + (unsigned)size > trap_size)
        return 0;
    unsigned ds = 0x04000000u + off;
    volatile unsigned char *io = io_alias + off;
    kh_io_before(ds, size);
    if (load) {
        unsigned v = size == 4 ? *(volatile unsigned *)io : size == 2 ? *(volatile unsigned short *)io : *io;
        if (ext == 2)
            v = size == 2 ? (unsigned)(int)(short)v : (unsigned)(int)(signed char)v;
        set_reg(gregs, reg, ext ? 4 : size, v);
    } else {
        unsigned v = (op == 0xC7 || op == 0xC6) ? imm : get_reg(gregs, reg, size);
        if (size == 4)
            *(volatile unsigned *)io = v;
        else if (size == 2)
            *(volatile unsigned short *)io = (unsigned short)v;
        else
            *io = (unsigned char)v;
    }
    gregs[14] += (unsigned)(p + n - start);
    if (!load)
        kh_io_after_write(ds, size);
    return 1;
}

/* KH_TRACE=iosite: the instructions that touch the I/O page most, every
   200000 accesses. */
static struct {
    unsigned eip, off, n;
} sites[256];

static void count_site(unsigned eip, unsigned off)
{
    static unsigned total;
    unsigned h = (eip * 2654435761u) >> 24;
    for (unsigned i = 0; i < 256; i++, h = (h + 1) & 255) {
        if (sites[h].eip == eip || !sites[h].n) {
            sites[h].eip = eip;
            sites[h].off = off;
            sites[h].n++;
            break;
        }
    }
    if (++total % 200000)
        return;
    kh_log("[iosite] top of %u:", total);
    for (int k = 0; k < 60; k++) {
        int best = 0;
        for (int i = 1; i < 256; i++)
            if (sites[i].n > sites[best].n)
                best = i;
        if (!sites[best].n)
            break;
        kh_log(" %08x(%03x)x%u", sites[best].eip, sites[best].off, sites[best].n);
        sites[best].n = 0;
    }
    kh_log("\n");
    for (int i = 0; i < 256; i++)
        sites[i].n = 0, sites[i].eip = 0;
}

static void trap(int sig, void *info, void *uctx)
{
    unsigned *gregs = (unsigned *)((char *)uctx + 20);
    unsigned eip = gregs[14];
    if (sig == 11) {
        unsigned addr = info ? ((unsigned *)info)[3] : 0;
        if (addr == eip) {
            /* A call to a DS code address: go to the host function there. */
            void *fn = kh_code_redirect(eip);
            if (fn) {
                gregs[14] = (unsigned)(unsigned long)fn;
                return;
            }
            crash(sig, info, uctx);
        }
        if (!trap_page || addr - (unsigned)(unsigned long)trap_page >= trap_size || pending.busy)
            crash(sig, info, uctx);
        if (kh_trace("iosite"))
            count_site(eip, addr - (unsigned)(unsigned long)trap_page);
        if (emulate(gregs, addr))
            return;
        int write, size;
        int len = decode((const unsigned char *)(unsigned long)eip, addr, gregs, &write, &size);
        if (len <= 0 || len > 15) {
            const unsigned char *b = (const unsigned char *)(unsigned long)eip;
            kh_log("\nkh_eu: unknown instruction %02x %02x %02x %02x touches the I/O page\n", b[0], b[1], b[2], b[3]);
            crash(sig, info, uctx);
        }
        unsigned ds = 0x04000000u + (addr - (unsigned)(unsigned long)trap_page);
        kh_io_before(ds, size);
        for (int i = 0; i < len; i++)
            trampoline[i] = ((const unsigned char *)(unsigned long)eip)[i];
        trampoline[len] = 0x0F; /* ud2 */
        trampoline[len + 1] = 0x0B;
        pending.busy = 1;
        pending.write = write;
        pending.size = size;
        pending.addr = ds;
        pending.next = eip + (unsigned)len;
        kh_syscall(SYS_mprotect, (long)trap_page, (long)trap_size, 3, 0, 0);
        gregs[14] = (unsigned)(unsigned long)trampoline;
        return;
    }
    /* SIGILL */
    if (!pending.busy || eip - (unsigned)(unsigned long)trampoline >= 32)
        crash(sig, info, uctx);
    kh_syscall(SYS_mprotect, (long)trap_page, (long)trap_size, 0, 0, 0);
    pending.busy = 0;
    gregs[14] = pending.next;
    if (pending.write)
        kh_io_after_write(pending.addr, pending.size);
}

/* Division by zero, and INT_MIN / -1: x86 faults where the ARM runtime's
   division returns. The faulting div or idiv gets the result the game's
   division routine gives (quotient 0, remainder the dividend; or INT_MIN,
   remainder 0) and execution goes on after it. */

static int divide_fault(unsigned *gregs)
{
    const unsigned char *p = (const unsigned char *)(unsigned long)gregs[14], *start = p;
    int opsize = 4;
    while (*p == 0x66 || *p == 0x2E || *p == 0x3E || *p == 0x26 || *p == 0x36 || *p == 0x64 || *p == 0x65) {
        if (*p == 0x66)
            opsize = 2;
        p++;
    }
    unsigned op = *p++;
    if (op != 0xF6 && op != 0xF7)
        return 0;
    if (op == 0xF6)
        opsize = 1;
    unsigned m = *p++;
    int mod = m >> 6, reg = (m >> 3) & 7, rm = m & 7;
    if (reg != 6 && reg != 7)
        return 0;
    unsigned long ea = 0;
    long divisor;
    if (mod == 3) {
        unsigned v = gregs[reg_slot[rm & (opsize == 1 ? 3 : 7)]];
        if (opsize == 1 && rm >= 4)
            v >>= 8;
        divisor = (long)v;
    } else {
        if (rm == 4) {
            unsigned sib = *p++;
            int base = sib & 7, index = (sib >> 3) & 7, scale = sib >> 6;
            if (index != 4)
                ea += (unsigned long)gregs[reg_slot[index]] << scale;
            if (base == 5 && mod == 0) {
                ea += *(const unsigned *)p;
                p += 4;
            } else {
                ea += gregs[reg_slot[base]];
            }
        } else if (rm == 5 && mod == 0) {
            ea = *(const unsigned *)p;
            p += 4;
        } else {
            ea = gregs[reg_slot[rm]];
        }
        if (mod == 1) {
            ea += (unsigned long)(long)(signed char)*p;
            p += 1;
        } else if (mod == 2) {
            ea += *(const unsigned *)p;
            p += 4;
        }
        divisor = opsize == 4 ? (long)*(const unsigned *)ea : opsize == 2 ? *(const unsigned short *)ea : *(const unsigned char *)ea;
    }
    unsigned mask = opsize == 4 ? 0xFFFFFFFFu : opsize == 2 ? 0xFFFFu : 0xFFu;
    unsigned dividend = gregs[11] & mask;
    if (opsize == 1)
        dividend = gregs[11] & 0xFFFFu;
    unsigned quotient, remainder;
    if ((divisor & mask) == 0) { /* as _s32_div_f/_u32_div_f: quotient n, remainder 0 */
        quotient = dividend;
        remainder = 0;
    } else { /* idiv overflow: the most negative value divided by -1 */
        quotient = opsize == 4 ? 0x80000000u : opsize == 2 ? 0x8000u : 0x80u;
        remainder = 0;
    }
    if (opsize == 4) {
        gregs[11] = quotient;
        gregs[9] = remainder;
    } else if (opsize == 2) {
        gregs[11] = (gregs[11] & ~0xFFFFu) | (quotient & 0xFFFFu);
        gregs[9] = (gregs[9] & ~0xFFFFu) | (remainder & 0xFFFFu);
    } else {
        gregs[11] = (gregs[11] & ~0xFFFFu) | (quotient & 0xFFu) | (remainder & 0xFFu) << 8;
    }
    gregs[14] += (unsigned)(p - start);
    return 1;
}

static void fpe(int sig, void *info, void *uctx)
{
    unsigned *gregs = (unsigned *)((char *)uctx + 20);
    static int reported;
    if (divide_fault(gregs)) {
        if (!reported++)
            kh_log("kh_eu: integer division by zero at %08x (given the ARM result; reported once)\n",
                   gregs[14]);
        return;
    }
    crash(sig, info, uctx);
}

void *kh_platform_trap_page(void *page, unsigned long size, void *alias_at)
{
    long fd = kh_syscall(SYS_memfd_create, (long)"kh_io", 0, 0, 0, 0);
    if (fd < 0 || kh_syscall(SYS_ftruncate, fd, (long)size, 0, 0, 0) < 0)
        return 0;
    long alias = kh_mmap2(alias_at, size, 3, alias_at ? 0x11 /* MAP_SHARED | MAP_FIXED */ : 1, fd);
    long code = kh_mmap2(0, 4096, 7, 0x22 /* MAP_PRIVATE | MAP_ANONYMOUS */, -1);
    if ((unsigned long)alias > 0xFFFFF000ul || (unsigned long)code > 0xFFFFF000ul)
        return 0;
    for (unsigned long i = 0; i < size; i++)
        ((unsigned char *)alias)[i] = ((unsigned char *)page)[i];
    if ((unsigned long)kh_mmap2(page, size, 0, 0x11 /* MAP_SHARED | MAP_FIXED */, fd) > 0xFFFFF000ul)
        return 0;
    kh_syscall(SYS_close, fd, 0, 0, 0, 0);
    trap_page = page;
    trap_size = size;
    io_alias = (volatile unsigned char *)alias;
    trampoline = (unsigned char *)code;
    /* SIGALRM (13 -> bit 13) waits while a trap is handled. */
    struct kh_sigaction sa = {trap, 4 /* SA_SIGINFO */, 0, {1u << 13, 0}};
    kh_syscall(SYS_rt_sigaction, 11, (long)&sa, 0, 8, 0);
    kh_syscall(SYS_rt_sigaction, 4, (long)&sa, 0, 8, 0);
    struct kh_sigaction fa = {fpe, 4 /* SA_SIGINFO */, 0, {1u << 13, 0}};
    kh_syscall(SYS_rt_sigaction, 8, (long)&fa, 0, 8, 0);
    return (void *)alias;
}

static void install_crash_report(void)
{
    static const int sigs[] = {4 /* ILL */, 7 /* BUS */, 8 /* FPE */, 11 /* SEGV */};
    struct kh_sigaction sa = {crash, 4 /* SA_SIGINFO */ | 0x40000000 /* SA_NODEFER */, 0, {0, 0}};
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++)
        kh_syscall(SYS_rt_sigaction, sigs[i], (long)&sa, 0, 8, 0);
}

/* ------------------------------------------------------------------ */
/* Periodic tick: DS registers the game polls in a loop (VCOUNT, timers)
   move about every millisecond, not only when the game halts. */

/* KH_TRACE=prof: where the program is when the tick comes, every 2000
   ticks, as the most frequent instruction addresses and the return address
   of their frame (addr2line -e kh_eu.elf). */
#define PROF_SLOTS 512
static struct {
    unsigned eip, caller, count;
} prof[PROF_SLOTS];
static unsigned prof_ticks;

static void sample(const unsigned *gregs)
{
    unsigned eip = gregs[14], caller = 0;
    const unsigned *fp = (const unsigned *)(unsigned long)gregs[6];
    if (fp && (unsigned long)fp - (unsigned long)gregs[7] < 0x100000)
        caller = fp[1];
    unsigned h = (eip * 2654435761u) % PROF_SLOTS;
    for (int i = 0; i < PROF_SLOTS; i++, h = (h + 1) % PROF_SLOTS) {
        if (prof[h].count && (prof[h].eip != eip || prof[h].caller != caller))
            continue;
        prof[h].eip = eip;
        prof[h].caller = caller;
        prof[h].count++;
        break;
    }
    if (++prof_ticks < 2000)
        return;
    kh_log("[prof]");
    for (int n = 0; n < 40; n++) {
        int best = -1;
        for (int i = 0; i < PROF_SLOTS; i++)
            if (prof[i].count && (best < 0 || prof[i].count > prof[best].count))
                best = i;
        if (best < 0)
            break;
        kh_log(" %08x<%08x:%u", prof[best].eip, prof[best].caller, prof[best].count);
        prof[best].count = 0;
    }
    kh_log("\n");
    for (int i = 0; i < PROF_SLOTS; i++)
        prof[i].count = 0;
    prof_ticks = 0;
}

static void tick(int sig, void *info, void *uctx)
{
    (void)sig;
    (void)info;
    if (kh_trace("prof"))
        sample((const unsigned *)((char *)uctx + 20));
    kh_tick();
}

void kh_platform_start_tick(void)
{
    if (kh_time_fixed())
        return; /* nothing may depend on when a signal comes */
    struct kh_sigaction sa = {tick, 4 /* SA_SIGINFO */ | 0x10000000 /* SA_RESTART */, 0, {0, 0}};
    struct {
        long interval_sec, interval_usec, value_sec, value_usec;
    } timer = {0, 1000, 0, 1000};
    kh_syscall(SYS_rt_sigaction, 14 /* SIGALRM */, (long)&sa, 0, 8, 0);
    kh_syscall(SYS_setitimer, 0 /* ITIMER_REAL */, (long)&timer, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Checkpoint (checkpoint.c) */

/* Give this process its own copy of the I/O page after a fork. */
static void unshare_trap_page(void)
{
    if (!trap_page)
        return;
    long fd = kh_syscall(SYS_memfd_create, (long)"kh_io", 0, 0, 0, 0);
    if (fd < 0 || kh_file_write((int)fd, 0, (const void *)io_alias, trap_size)
        || !mapped(kh_mmap2((void *)io_alias, trap_size, 3, 0x11 /* MAP_SHARED | MAP_FIXED */, fd))
        || !mapped(kh_mmap2(trap_page, trap_size, 0, 0x11, fd)))
        kh_fatal("checkpoint: cannot copy the I/O page");
    kh_syscall(SYS_close, fd, 0, 0, 0, 0);
}

/* Stop here and wait for requests on a FIFO, each a line naming a file of
   NAME=VALUE lines. Every request gets a fork, in which this returns with
   those variables set ahead of the environment's; the caller's process
   never goes on. KH_LOG names where the fork's messages go. */
void kh_platform_serve(const char *fifo)
{
    enum { TEXT = 1 << 17 };
    static char line[512];
    long off[4] = {0, 0, 0, 0};
    kh_syscall(SYS_setitimer, 0, (long)off, 0, 0, 0);
    struct kh_sigaction ignore = {(void (*)(int, void *, void *))1 /* SIG_IGN */, 0, 0, {0, 0}};
    kh_syscall(SYS_rt_sigaction, 17 /* SIGCHLD */, (long)&ignore, 0, 8, 0);
    kh_log("kh_eu: process %d waits for requests\n", (int)kh_syscall(SYS_getpid, 0, 0, 0, 0, 0));
    /* Read and write, so that the end of one writer is not an end of file. */
    int fd = kh_file_open(fifo, 1);
    if (fd < 0)
        kh_fatal("checkpoint: cannot open %s", fifo);
    for (int n = 0;;) {
        char c;
        long r = kh_syscall(SYS_read, fd, (long)&c, 1, 0, 0);
        if (r == -4 /* EINTR */)
            continue;
        if (r != 1)
            kh_fatal("checkpoint: %s closed", fifo);
        if (c != '\n') {
            if (n < (int)sizeof line - 1)
                line[n++] = c;
            continue;
        }
        line[n] = 0;
        n = 0;
        if (kh_syscall(SYS_fork, 0, 0, 0, 0, 0) == 0)
            break;
    }
    kh_file_close(fd);
    /* New memory each time: the variables of a copy that serves in turn stay
       in its own. */
    long block = kh_mmap2(0, TEXT + NAMES * sizeof(char *), 3, 0x22 /* MAP_PRIVATE | MAP_ANONYMOUS */, -1);
    if (!mapped(block))
        kh_fatal("checkpoint: no memory");
    char *text = (char *)block;
    char **env = (char **)(block + TEXT);
    fd = kh_file_open(line, 0);
    kh_u64 size = fd < 0 ? 0 : kh_file_size(fd);
    if (!size || size >= TEXT || kh_file_read(fd, 0, text, (kh_u32)size))
        kh_fatal("checkpoint: cannot read the request %s", line);
    kh_file_close(fd);
    int n = 0;
    for (char *p = text; *p && n < 512;) {
        env[n++] = p;
        while (*p && *p != '\n')
            p++;
        if (*p)
            *p++ = 0;
    }
    for (char **e = kh_envp; e && *e && n < NAMES - 1; e++)
        env[n++] = *e;
    env[n] = 0;
    kh_envp = env;
    const char *log = kh_getenv("KH_LOG");
    if (log && (fd = kh_file_open(log, 1)) >= 0) {
        kh_syscall(SYS_dup2, fd, 1, 0, 0, 0);
        kh_syscall(SYS_dup2, fd, 2, 0, 0, 0);
        kh_file_close(fd);
    }
    unshare_trap_page();
    kh_platform_start_tick();
}

/* The program takes its own place, with the word for the game in its environment. */
void kh_restart(kh_u32 parameter)
{
    static char *env[NAMES], word[32];
    int n = 0;
    kh_format(word, sizeof word, "KH_RESTART=%u", parameter);
    for (char **e = kh_envp; e && *e && n < NAMES - 2; e++) {
        int k = 0;
        while (k < 11 && (*e)[k] == word[k])
            k++;
        if (k < 11)
            env[n++] = *e;
    }
    env[n++] = word;
    env[n] = 0;
    static const kh_u32 none[2]; /* it may be the clock's signal that brought here: it is let in again */
    kh_syscall(SYS_rt_sigprocmask, 2 /* SIG_SETMASK */, (long)none, 0, 8, 0);
    kh_syscall(SYS_execve, (long)"/proc/self/exe", (long)kh_argv, (long)env, 0, 0);
    kh_fatal("cannot start again");
}

kh_u32 kh_restart_parameter(void)
{
    kh_u32 v = 0;
    for (const char *s = kh_getenv("KH_RESTART"); s && *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (kh_u32)(*s - '0');
    return v;
}

/* ------------------------------------------------------------------ */
/* Entry */

__attribute__((used)) static void kh_entry(int *sp)
{
    int argc = sp[0];
    char **argv = (char **)(sp + 1);
    kh_argv = argv;
    kh_envp = argv + argc + 1;
    find_vdso_clock(kh_envp);
    if (kh_trace("boot"))
        kh_log("[boot] vDSO clock_gettime at %p\n", (void *)vdso_clock_gettime);
    install_crash_report();
    kh_exit(kh_main(argc, argv));
}

/* The program runs on a stack of its own in the executable's memory: the
   process stack sits at the top of the address space, where bit 31 is set,
   and the game tells pointers from file IDs by that bit. */
__attribute__((used, aligned(16))) static unsigned char boot_stack[4 << 20];

__asm__(".globl _start\n"
        "_start:\n"
        "  xor %ebp, %ebp\n"
        "  mov %esp, %eax\n"
        "  lea boot_stack+4194304, %esp\n"
        "  sub $12, %esp\n"
        "  push %eax\n"
        "  call kh_entry\n"
        "  hlt\n");
