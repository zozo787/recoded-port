/*
 * Host view of a DS hardware address.
 *
 * Host builds compile every game source with `-include kh_hw.h`.
 * `KH_HW(a)` then names the byte of `kh_ds_space` that stands for the DS
 * address `a`, instead of the address itself. `kh_ds_space` covers the DS
 * range 0x02000000-0x07FFFFFF: main RAM, the data TCM, shared WRAM, I/O,
 * palettes, VRAM and OAM.
 *
 * Main RAM is mirrored every 4 MB as on the DS, so 0x027FFC80 and 0x02FFFC80
 * are the same byte. The data TCM (0x027E0000, 16 KB) is not mirrored: it
 * keeps its own bytes above the first 4 MB.
 *
 * The expansion is an address constant, so it may initialise a static pointer.
 */
#ifndef KH_HOST_KH_HW_H
#define KH_HOST_KH_HW_H

#define KH_DS_BASE 0x02000000UL
#define KH_DS_SIZE 0x06000000UL
#define KH_DS_MAIN_MASK 0x003FFFFFUL
#define KH_DS_DTCM 0x027E0000UL
#define KH_DS_DTCM_SIZE 0x00004000UL

#ifdef __cplusplus
extern "C" {
#endif
extern unsigned char kh_ds_space[];
#ifdef __cplusplus
}
#endif

#define KH_HW_IS_MAIN(a) ((__UINTPTR_TYPE__)(a) - KH_DS_BASE < 0x01000000UL && \
                          (__UINTPTR_TYPE__)(a) - KH_DS_DTCM >= KH_DS_DTCM_SIZE)
#define KH_HW_OFFSET(a) (KH_HW_IS_MAIN(a) ? ((__UINTPTR_TYPE__)(a) & KH_DS_MAIN_MASK) \
                                          : (__UINTPTR_TYPE__)(a) - KH_DS_BASE)
#define KH_HW(a) ((__UINTPTR_TYPE__)kh_ds_space + KH_HW_OFFSET(a))

#if defined(__wasm__)
/* The game finds variable arguments right after the last named one, as they
   lie on the DS and on i386. The converted build (tools/wasm_build.py)
   passes them in a block of their own. */
#define KH_VA_ARGS(last) \
    ({ __builtin_va_list kh_va; __builtin_va_start(kh_va, last); (char *)kh_va; })
#define KH_VA_COPY(to, last, n)                                  \
    do {                                                         \
        int *kh_from = (int *)KH_VA_ARGS(last);                  \
        (to)[0] = (int)(last);                                   \
        for (int kh_i = 1; kh_i < (n); kh_i++)                   \
            (to)[kh_i] = kh_from[kh_i - 1];                      \
    } while (0)
#endif

/* The host pointer for a DS address held in a variable (run time). */
#define KH_DS_PTR(a) ((void *)KH_HW(a))

#endif
