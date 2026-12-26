/*
 * DS Protect (overlay 104) on the host.
 *
 * The library's C sources build, but every check it runs is code that the
 * overlay decrypts at run time and that tests the cartridge and the console.
 * The host shell gives the six entry points the result they have with the
 * game's own cartridge in a console (eu/src/overlays/ov104/calls): each
 * Detect* check finds nothing, and each DetectNot* check passes and calls
 * its callback.
 *
 * Every entry point takes the same arguments: callback(param) is what runs
 * when the check reports; the value is the check's accumulated result, or
 * the callback's value when it ran.
 */
#include "host.h"

typedef kh_u32 (*DSProtCallback)(void *);

enum { PRIME_TRUE = 251, PRIME_FALSE = 241, PRIME_DSPROT_MAIN = 53 };

/* The base of dsprotMain plus one PRIME_FALSE-multiple per task: the
 * Detect* checks see nothing. */
static kh_u32 nothing_found(int tasks)
{
    kh_u32 result = PRIME_DSPROT_MAIN * PRIME_TRUE * PRIME_FALSE;
    while (tasks-- > 0)
        result += 181 * PRIME_FALSE;
    return result;
}

static kh_u32 passed(void *callback, void *param)
{
    return ((DSProtCallback)callback)(param);
}

kh_u32 __DSProt_DetectFlashcart(void *callback, void *param, kh_u32 unused)
{
    (void)callback, (void)param, (void)unused;
    return nothing_found(2);
}

kh_u32 __DSProt_DetectEmulator(void *callback, void *param, kh_u32 unused)
{
    (void)callback, (void)param, (void)unused;
    return nothing_found(2);
}

kh_u32 __DSProt_DetectDummy(void *callback, void *param, kh_u32 unused)
{
    (void)callback, (void)param, (void)unused;
    return nothing_found(1);
}

kh_u32 __DSProt_DetectNotFlashcart(void *callback, void *param, kh_u32 unused)
{
    (void)unused;
    return passed(callback, param);
}

kh_u32 __DSProt_DetectNotEmulator(void *callback, void *param, kh_u32 unused)
{
    (void)unused;
    return passed(callback, param);
}

kh_u32 __DSProt_DetectNotDummy(void *callback, void *param, kh_u32 unused)
{
    (void)unused;
    return passed(callback, param);
}
