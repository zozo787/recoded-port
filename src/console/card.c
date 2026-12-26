/*
 * Card ROM reads (CARDi_ReadRom) from the player's ROM file.
 *
 * The read itself is immediate. Its completion callback runs at once for a
 * synchronous read; an asynchronous one completes the next time the game
 * halts (all its threads wait), as the card thread does on the DS: the caller
 * (FSi_ReadRomCallback) first returns "pending".
 */
#include "host.h"

typedef void (*kh_callback)(void *);

#define KH_DEFERRED 32
static struct {
    kh_callback fn;
    void *arg;
} deferred[KH_DEFERRED];
static int deferred_head, deferred_tail;

void kh_defer(kh_callback fn, void *arg)
{
    int next = (deferred_tail + 1) % KH_DEFERRED;
    if (next == deferred_head)
        kh_fatal("deferred completion queue full");
    deferred[deferred_tail].fn = fn;
    deferred[deferred_tail].arg = arg;
    deferred_tail = next;
}

int kh_deferred_pending(void)
{
    return deferred_head != deferred_tail;
}

/* Run queued completions; called by OS_Halt, in thread context. */
void kh_deferred_run(void)
{
    while (deferred_head != deferred_tail) {
        kh_callback fn = deferred[deferred_head].fn;
        void *arg = deferred[deferred_head].arg;
        deferred_head = (deferred_head + 1) % KH_DEFERRED;
        if (fn)
            fn(arg);
    }
}

void CARDi_ReadRom(kh_u32 dma, const void *source, void *destination, kh_u32 length,
                   kh_callback callback, void *argument, int asynchronous)
{
    (void)dma;
    kh_u32 offset = (kh_u32)(unsigned long)source;
    void *dst = kh_ptr((kh_u32)(unsigned long)destination);
    if (kh_trace("rom"))
        kh_log("[card] read rom 0x%08x +0x%x -> %p%s\n", offset, length, dst,
               asynchronous ? " (async)" : "");
    if (kh_rom_read(offset, dst, length))
        kh_fatal("ROM read failed at 0x%08x", offset);
    if (!callback)
        return;
    if (asynchronous)
        kh_defer(callback, argument);
    else
        callback(argument);
}

/* CARDi_ReadRomWithCPU polls the card data registers page by page; the host
   reads the ROM file instead. Its unit also defines the page cache state,
   kept here with the DS initial values. */
struct {
    kh_u32 cachedPage;
    int enableCacheInvalidationDC;
} sCardRomConfig = {1, 1};
kh_u8 sCardRomCacheBuffer[0x200] __attribute__((aligned(32)));

int CARDi_ReadRomWithCPU(void *userdata, void *buffer, kh_u32 offset, kh_u32 length)
{
    (void)userdata;
    if (kh_trace("rom"))
        kh_log("[card] cpu read rom 0x%08x +0x%x -> %p\n", offset, length, buffer);
    if (kh_rom_read(offset, buffer, length))
        kh_fatal("ROM read failed at 0x%08x", offset);
    return (int)length;
}

/* KH_TRACE=fs: every file the game opens by name, and whether it exists. */
extern int kh_game_FS_OpenFile(void *file, const char *path);

int FS_OpenFile(void *file, const char *path)
{
    int ok = kh_game_FS_OpenFile(file, path);
    if (kh_trace("fs") || !ok)
        kh_log("[fs] open %s%s\n", path, ok ? "" : ": not found");
    return ok;
}
