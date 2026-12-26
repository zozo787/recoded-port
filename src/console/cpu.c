/*
 * The ARM9 as the game sees it: the CPSR interrupt bit and mode, the IRQ
 * handler, thread contexts, CP15 and lock IDs.
 *
 * Interrupts are taken at safe points: when the game halts, waits for an
 * interrupt, or enables interrupts (OS_EnableInterrupts, OS_RestoreInterrupts),
 * when IME is set, the CPSR I bit is clear and IE & IF is not zero. The handler
 * runs in IRQ mode, so a thread woken by it is only rescheduled afterwards, as
 * OS_IrqHandler_ThreadSwitch does on the DS.
 *
 * Thread contexts are x86: OS_SaveContext keeps the callee-saved registers,
 * the stack pointer and the return address in the OSContext fields, and each
 * thread runs on a host stack of its own (DS thread stacks are sized for ARM
 * code). The DS stack the game gives a thread is left alone.
 */
#include "host.h"

#define CPSR_I 0x80
#define CPSR_F 0x40
#define MODE_IRQ 0x12
#define MODE_SYS 0x1F

kh_u32 kh_cpsr = MODE_SYS;
static int kh_in_irq;

/* OSContext offsets (include/nitro/os.h). */
#define CTX_CPSR 0x00
#define CTX_R(n) (0x04 + 4 * (n))
#define CTX_SP 0x38
#define CTX_LR 0x3C
#define CTX_PC 0x40
#define CTX_SP_SVC 0x44

/* OSi_ThreadInfo (DS 0x02056B6C) and OSi_ThreadSystemState (0x02056B50). */
typedef struct {
    kh_u16 isNeedRescheduling;
    kh_u16 irqDepth;
    void *current;
    void *list;
    void *switchCallback;
} KhThreadInfo;
extern KhThreadInfo OSi_ThreadInfo;
extern void OSi_RescheduleThread(void);

/* ------------------------------------------------------------------ */
/* CPSR */

kh_u32 OS_DisableInterrupts(void)
{
    kh_u32 old = kh_cpsr & CPSR_I;
    kh_cpsr |= CPSR_I;
    return old;
}

kh_u32 OS_EnableInterrupts(void)
{
    kh_u32 old = kh_cpsr & CPSR_I;
    kh_cpsr &= ~CPSR_I;
    kh_irq_poll();
    return old;
}

kh_u32 OS_RestoreInterrupts(kh_u32 state)
{
    kh_u32 old = kh_cpsr & CPSR_I;
    kh_cpsr = (kh_cpsr & ~CPSR_I) | (state & CPSR_I);
    if (!(kh_cpsr & CPSR_I))
        kh_irq_poll();
    return old;
}

kh_u32 OS_DisableInterrupts_IrqAndFiq(void)
{
    kh_u32 old = kh_cpsr & (CPSR_I | CPSR_F);
    kh_cpsr |= CPSR_I | CPSR_F;
    return old;
}

kh_u32 OS_RestoreInterrupts_IrqAndFiq(kh_u32 state)
{
    kh_u32 old = kh_cpsr & (CPSR_I | CPSR_F);
    kh_cpsr = (kh_cpsr & ~(CPSR_I | CPSR_F)) | (state & (CPSR_I | CPSR_F));
    if (!(kh_cpsr & CPSR_I))
        kh_irq_poll();
    return old;
}

kh_u32 OS_GetCpsrIrq(void)
{
    return kh_cpsr & CPSR_I;
}

kh_u32 OS_GetProcMode(void)
{
    return kh_cpsr & 0x1F;
}

/* ------------------------------------------------------------------ */
/* Interrupts */

extern void (*OS_IRQTable[22])(void);

/* The DS OS_IrqHandler: take the lowest pending enabled interrupt, acknowledge
   it and call its entry of OS_IRQTable. */
void OS_IrqHandler(void)
{
    kh_u32 pending = KH_REG32(0x04000210) & kh_if_pending();
    if (!pending)
        return;
    int bit = __builtin_ctz(pending);
    kh_if_ack(1u << bit);
    if (kh_trace("irq"))
        kh_log("[irq] %d\n", bit);
    if (bit < 22 && OS_IRQTable[bit])
        OS_IRQTable[bit]();
}

/* Threads sleeping in OS_WaitIrq / OS_WaitVBlankIntr (data TCM 0x027E00A0). */
extern struct {
    kh_u8 *head;
    kh_u8 *tail;
} gIrqWaitThreadQueue;

/* The DS OS_IrqHandler_ThreadSwitch: wake every thread waiting for an
   interrupt, then reschedule once the handler is done. */
void OS_IrqHandler_ThreadSwitch(void)
{
    kh_u8 *t = gIrqWaitThreadQueue.head;
    if (t) {
        while (t) {
            kh_u8 *next = *(kh_u8 **)(t + 0x80);
            *(kh_u32 *)(t + 0x64) = 1;       /* state: ready */
            *(kh_u32 *)(t + 0x78) = 0;       /* queue */
            *(kh_u32 *)(t + 0x7C) = 0;       /* link.prev */
            *(kh_u32 *)(t + 0x80) = 0;       /* link.next */
            t = next;
        }
        gIrqWaitThreadQueue.head = gIrqWaitThreadQueue.tail = 0;
        OSi_ThreadInfo.isNeedRescheduling = 1;
    }
    if (OSi_ThreadInfo.isNeedRescheduling) {
        OSi_ThreadInfo.isNeedRescheduling = 0;
        OSi_RescheduleThread();
    }
}

static int irq_enabled(void)
{
    return (KH_REG16(0x04000208) & 1) && !(kh_cpsr & CPSR_I) && !kh_in_irq;
}

static int irq_deliverable(void)
{
    return irq_enabled() && (KH_REG32(0x04000210) & kh_if_pending());
}

/* Take every deliverable interrupt now. The ARM7 runs on as well, for
   loops that wait without halting (its alarms and the mixing go on). */
void kh_irq_poll(void)
{
    if (kh_in_irq)
        return;
    kh_time_update();
    kh_arm7_update();
    if (!irq_deliverable())
        return;
    while (irq_deliverable()) {
        kh_u32 saved = kh_cpsr;
        kh_in_irq = 1;
        kh_cpsr = (kh_cpsr & ~0x1F) | MODE_IRQ | CPSR_I;
        OS_IrqHandler();
        kh_cpsr = saved;
        kh_in_irq = 0;
    }
    OS_IrqHandler_ThreadSwitch();
}

/* Loops that wait for the VBlank interrupt without halting (the movie
   scene's subtitle loop) read this counter: on the DS the interrupt comes in
   between two reads, so it is taken here. */
extern int kh_game_GetVBlankCounter(void);

int GetVBlankCounter(void)
{
    kh_irq_poll();
    return kh_game_GetVBlankCounter();
}

/* Halt until an interrupt is requested (IE & IF), then take it if enabled. */
void OS_Halt(void)
{
    if (kh_in_irq)
        return;
    for (;;) {
        kh_time_update();
        kh_arm7_update();
        if (KH_REG32(0x04000210) & kh_if_pending())
            break;
        if (kh_deferred_pending()) {
            /* Card completions come from the card thread on the DS, not
               from an interrupt: they run here, whatever IME says. */
            kh_deferred_run();
            return;
        }
        kh_time_wait_event();
    }
    kh_irq_poll();
}

/* ------------------------------------------------------------------ */
/* Thread contexts */

#if defined(__wasm__)
/* The converted game (common) cannot save a place in its own code. The
   game only ever saves a context at the start of the two functions that
   switch threads and loads one at their end, so a thread can be a native
   stack: OS_LoadContext goes to the other thread's stack, and coming back is
   returning from it. The native side keeps the stacks. */
__attribute__((import_module("khn"), import_name("context_fresh"))) void khn_context_fresh(void *context);
__attribute__((import_module("khn"), import_name("context_save"))) void khn_context_save(void *context);
__attribute__((import_module("khn"), import_name("context_load"))) void khn_context_load(void *context);

void OS_InitContext(kh_u32 *ctx, kh_u32 newpc, kh_u32 newsp)
{
    for (int i = 0; i < 13; i++)
        ctx[CTX_R(i) / 4] = 0;
    ctx[CTX_CPSR / 4] = MODE_SYS;
    ctx[CTX_R(12) / 4] = newpc;
    ctx[CTX_SP_SVC / 4] = newsp;
    ctx[CTX_LR / 4] = 0;
    khn_context_fresh(ctx);
}

int OS_SaveContext(kh_u32 *ctx)
{
    ctx[CTX_CPSR / 4] = kh_cpsr;
    khn_context_save(ctx);
    return 0;
}

static kh_u32 *loading;

void OS_LoadContext(kh_u32 *ctx)
{
    loading = ctx;
    khn_context_load(ctx);
    kh_cpsr = loading[CTX_CPSR / 4]; /* back, some time later */
}

/* The first thing a fresh context runs, on its own stack. */
__attribute__((export_name("kh_thread_start"))) void kh_thread_start(void)
{
    kh_u32 *ctx = loading;
    kh_cpsr = ctx[CTX_CPSR / 4];
    void (*exit_fn)(void) = (void (*)(void))(unsigned long)ctx[CTX_LR / 4];
    if (kh_trace("thread"))
        kh_log("[thread] start %p(%p) context %p\n", ctx[CTX_R(12) / 4], ctx[CTX_R(0) / 4], ctx);
    ((void (*)(void *))(unsigned long)ctx[CTX_R(12) / 4])((void *)(unsigned long)ctx[CTX_R(0) / 4]);
    if (exit_fn)
        exit_fn();
    kh_fatal("thread %p returned", ctx);
}
#else
#define KH_THREAD_STACKS 64
#define KH_THREAD_STACK_SIZE (512 * 1024)
static struct {
    void *owner;
} stack_slots[KH_THREAD_STACKS];
static unsigned char thread_stacks[KH_THREAD_STACKS][KH_THREAD_STACK_SIZE] __attribute__((aligned(16)));
void *kh_loading_context;

static unsigned char *host_stack_for(void *context)
{
    int free_slot = -1;
    for (int i = 0; i < KH_THREAD_STACKS; i++) {
        if (stack_slots[i].owner == context)
            return thread_stacks[i] + KH_THREAD_STACK_SIZE;
        if (!stack_slots[i].owner && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        kh_fatal("out of host thread stacks");
    stack_slots[free_slot].owner = context;
    return thread_stacks[free_slot] + KH_THREAD_STACK_SIZE;
}

__attribute__((noreturn, used)) static void kh_thread_start(void)
{
    kh_u32 *ctx = kh_loading_context;
    void (*entry)(void *) = (void (*)(void *))(unsigned long)ctx[CTX_R(12) / 4];
    void *arg = (void *)(unsigned long)ctx[CTX_R(0) / 4];
    void (*exit_fn)(void) = (void (*)(void))(unsigned long)ctx[CTX_LR / 4];
    if (kh_trace("thread"))
        kh_log("[thread] start %p(%p) context %p\n", entry, arg, ctx);
    entry(arg);
    if (exit_fn)
        exit_fn();
    kh_fatal("thread %p returned", ctx);
}

/* OS_InitContext(context, pc, sp): a fresh context starts kh_thread_start on
   a host stack; the entry point is kept in r12, which the SDK leaves zero. */
void OS_InitContext(kh_u32 *ctx, kh_u32 newpc, kh_u32 newsp)
{
    unsigned char *top = host_stack_for(ctx);
    for (int i = 0; i < 13; i++)
        ctx[CTX_R(i) / 4] = 0;
    ctx[CTX_CPSR / 4] = MODE_SYS;
    ctx[CTX_R(12) / 4] = newpc;
    ctx[CTX_SP / 4] = (kh_u32)(unsigned long)(top - 4);
    ctx[CTX_SP_SVC / 4] = newsp;
    ctx[CTX_LR / 4] = 0;
    ctx[CTX_PC / 4] = (kh_u32)(unsigned long)kh_thread_start;
    /* The coprocessor context (divider and square root) is not modeled. */
}

/* BOOL OS_SaveContext(OSContext *): 0 when saved, 1 when resumed by
   OS_LoadContext. r4-r7 hold ebx, esi, edi and ebp. */
__asm__(".globl OS_SaveContext\n"
        "OS_SaveContext:\n"
        "  mov 4(%esp), %eax\n"
        "  mov %ebx, 0x14(%eax)\n"
        "  mov %esi, 0x18(%eax)\n"
        "  mov %edi, 0x1c(%eax)\n"
        "  mov %ebp, 0x20(%eax)\n"
        "  lea 4(%esp), %ecx\n"
        "  mov %ecx, 0x38(%eax)\n"
        "  mov (%esp), %ecx\n"
        "  mov %ecx, 0x40(%eax)\n"
        "  movl $1, 0x04(%eax)\n"
        "  mov kh_cpsr, %ecx\n"
        "  mov %ecx, 0x00(%eax)\n"
        "  xor %eax, %eax\n"
        "  ret\n");

/* void OS_LoadContext(OSContext *): resume a saved context, or start a fresh
   one; never returns. */
__asm__(".globl OS_LoadContext\n"
        "OS_LoadContext:\n"
        "  mov 4(%esp), %eax\n"
        "  mov %eax, kh_loading_context\n"
        "  mov 0x00(%eax), %ecx\n"
        "  mov %ecx, kh_cpsr\n"
        "  mov 0x14(%eax), %ebx\n"
        "  mov 0x18(%eax), %esi\n"
        "  mov 0x1c(%eax), %edi\n"
        "  mov 0x20(%eax), %ebp\n"
        "  mov 0x38(%eax), %esp\n"
        "  mov 0x40(%eax), %ecx\n"
        "  mov 0x04(%eax), %eax\n"
        "  jmp *%ecx\n");
#endif

/* ------------------------------------------------------------------ */
/* CP15: caches, write buffer and protection unit have nothing to do on a host. */

void DC_FlushAll(void) {}
void DC_StoreAll(void) {}
void DC_InvalidateAll(void) {}
void DC_FlushRange(const void *p, kh_u32 n) { (void)p; (void)n; }
void DC_StoreRange(const void *p, kh_u32 n) { (void)p; (void)n; }
void DC_InvalidateRange(void *p, kh_u32 n) { (void)p; (void)n; }
void DC_WaitWriteBufferEmpty(void) {}
void IC_InvalidateAll(void) {}
void IC_InvalidateRange(void *p, kh_u32 n) { (void)p; (void)n; }

static kh_u32 protection_regions[8];
static kh_u32 cache_bits[4];
#define REGION(n)                                                            \
    kh_u32 OS_GetProtectionRegion##n(void) { return protection_regions[n]; } \
    void OS_SetProtectionRegion##n(kh_u32 v) { protection_regions[n] = v; }
REGION(0) REGION(1) REGION(2) REGION(3) REGION(4) REGION(5) REGION(6) REGION(7)
#undef REGION
void OS_EnableICacheForProtectionRegion(kh_u32 f) { cache_bits[0] |= f; }
void OS_DisableICacheForProtectionRegion(kh_u32 f) { cache_bits[0] &= ~f; }
void OS_EnableDCacheForProtectionRegion(kh_u32 f) { cache_bits[1] |= f; }
void OS_DisableDCacheForProtectionRegion(kh_u32 f) { cache_bits[1] &= ~f; }
void OS_EnableWriteBufferForProtectionRegion(kh_u32 f) { cache_bits[2] |= f; }
void OS_DisableWriteBufferForProtectionRegion(kh_u32 f) { cache_bits[2] &= ~f; }
void OS_SetDPermissionsForProtectionRegion(kh_u32 mask, kh_u32 v) { cache_bits[3] = (cache_bits[3] & ~mask) | v; }

kh_u32 OS_GetDTCMAddress(void)
{
    return (kh_u32)KH_HW(0x027E0000);
}

/* ------------------------------------------------------------------ */
/* Lock IDs: one bit per free ID in the shared work area (0x027FFFB0). */

int OS_GetLockID(void)
{
    volatile kh_u32 *flags = (volatile kh_u32 *)KH_HW(0x027FFFB0);
    for (int word = 0; word < 2; word++) {
        if (flags[word]) {
            int bit = 31 - __builtin_clz(flags[word]);
            flags[word] &= ~(1u << bit);
            return 0x40 + word * 32 + (31 - bit);
        }
    }
    return -3;
}

void OS_ReleaseLockID(kh_u16 id)
{
    volatile kh_u32 *flags = (volatile kh_u32 *)KH_HW(0x027FFFB0);
    int n = id - 0x40;
    if (n >= 0 && n < 64)
        flags[n / 32] |= 1u << (31 - n % 32);
}

/* Atomic swap: SWP. */
kh_u32 MI_SwapWord(kh_u32 value, volatile kh_u32 *address)
{
    kh_u32 old = *address;
    *address = value;
    return old;
}

/* The game starts itself again to go back to its title screen (from the avatar
   menu, after a film). Nothing stays but the save and this word. */
void OS_ResetSystem(kh_u32 parameter)
{
    kh_restart(parameter);
}

/* What the crash report adds: the CPU state the game sees. */
void kh_crash_context(void)
{
    kh_log("  cpsr %08x, in irq %d, IME %d IE %08x IF %08x\n", kh_cpsr, kh_in_irq,
           KH_REG16(0x04000208), KH_REG32(0x04000210), kh_if_pending());
}

/* The OS alarms' timer interrupt handler. The game's is a four-instruction
   assembly wrapper (keep r0 and lr) around OSi_ArrangeTimer, the C function
   that runs the alarms due and sets the timer for the next one. */
extern void OSi_ArrangeTimer(void);

void OSi_AlarmHandler(void)
{
    OSi_ArrangeTimer();
}
