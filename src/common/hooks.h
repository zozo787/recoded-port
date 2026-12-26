/*
 * Included by the C wasm2c generates from the game (tools/wasm_build.py),
 * after its own helpers: what the DS does differently from WebAssembly.
 *
 * - An access to the ARM9 I/O page (KHN_IO in the game's memory) goes through
 *   the shell's hooks (../console/io.c) and to the page's alias, as the trapped
 *   page does in the Linux build.
 * - A call to a DS code address the game holds as a number goes to the
 *   converted function there (kh_code_redirect).
 * - An integer division by zero gives what the ARM's routines give: the
 *   dividend, remainder 0.
 */
#define KHN_IS_IO(a) UNLIKELY((u32)((u32)(a) - KHN_IO) < 0x1000u)

u64 khn_io_load(w2c_game *instance, u32 off, int size);
void khn_io_store(w2c_game *instance, u32 off, int size, u64 value);
u32 khn_redirect(w2c_game *instance, u32 function);

#define KHN_LOAD(name, t, size, how)                                       \
    static inline t khn_##name(w2c_game *instance, wasm_rt_memory_t *mem, u64 a) \
    {                                                                      \
        if (KHN_IS_IO(a))                                                  \
            return (t)(how)khn_io_load(instance, (u32)a - KHN_IO, size);   \
        return name(mem, a);                                               \
    }
#define KHN_STORE(name, t, size)                                           \
    static inline void khn_##name(w2c_game *instance, wasm_rt_memory_t *mem, u64 a, t v) \
    {                                                                      \
        if (KHN_IS_IO(a))                                                  \
            khn_io_store(instance, (u32)a - KHN_IO, size, v);              \
        else                                                               \
            name(mem, a, v);                                               \
    }
KHN_LOAD(i32_load, u32, 4, u32)
KHN_LOAD(i64_load, u64, 8, u64)
KHN_LOAD(i32_load8_s, u32, 1, s8)
KHN_LOAD(i32_load8_u, u32, 1, u8)
KHN_LOAD(i32_load16_s, u32, 2, s16)
KHN_LOAD(i32_load16_u, u32, 2, u16)
KHN_LOAD(i64_load8_s, u64, 1, s8)
KHN_LOAD(i64_load8_u, u64, 1, u8)
KHN_LOAD(i64_load16_s, u64, 2, s16)
KHN_LOAD(i64_load16_u, u64, 2, u16)
KHN_LOAD(i64_load32_s, u64, 4, s32)
KHN_LOAD(i64_load32_u, u64, 4, u32)
KHN_STORE(i32_store, u32, 4)
KHN_STORE(i64_store, u64, 8)
KHN_STORE(i32_store8, u32, 1)
KHN_STORE(i32_store16, u32, 2)
KHN_STORE(i64_store8, u64, 1)
KHN_STORE(i64_store16, u64, 2)
KHN_STORE(i64_store32, u64, 4)
#define i32_load(m, a) khn_i32_load(instance, m, a)
#define i64_load(m, a) khn_i64_load(instance, m, a)
#define i32_load8_s(m, a) khn_i32_load8_s(instance, m, a)
#define i32_load8_u(m, a) khn_i32_load8_u(instance, m, a)
#define i32_load16_s(m, a) khn_i32_load16_s(instance, m, a)
#define i32_load16_u(m, a) khn_i32_load16_u(instance, m, a)
#define i64_load8_s(m, a) khn_i64_load8_s(instance, m, a)
#define i64_load8_u(m, a) khn_i64_load8_u(instance, m, a)
#define i64_load16_s(m, a) khn_i64_load16_s(instance, m, a)
#define i64_load16_u(m, a) khn_i64_load16_u(instance, m, a)
#define i64_load32_s(m, a) khn_i64_load32_s(instance, m, a)
#define i64_load32_u(m, a) khn_i64_load32_u(instance, m, a)
#define i32_store(m, a, v) khn_i32_store(instance, m, a, v)
#define i64_store(m, a, v) khn_i64_store(instance, m, a, v)
#define i32_store8(m, a, v) khn_i32_store8(instance, m, a, v)
#define i32_store16(m, a, v) khn_i32_store16(instance, m, a, v)
#define i64_store8(m, a, v) khn_i64_store8(instance, m, a, v)
#define i64_store16(m, a, v) khn_i64_store16(instance, m, a, v)
#define i64_store32(m, a, v) khn_i64_store32(instance, m, a, v)

/* Every function in the table takes and returns the same types (binaryen's
   fpcast-emu), and there is one instance. */
#undef CALL_INDIRECT
#define CALL_INDIRECT(table, t, ft, x, module, ...)                        \
    ({                                                                     \
        u32 khn_x = (x);                                                   \
        if (UNLIKELY(khn_x >= table.size || !table.data[khn_x].func))      \
            khn_x = khn_redirect(instance, khn_x);                         \
        ((t)table.data[khn_x].func)(instance, ##__VA_ARGS__);              \
    })

#undef DIV_S
#undef REM_S
#undef DIV_U
#undef REM_U
#undef I32_DIV_S
#undef I64_DIV_S
#undef I32_REM_S
#undef I64_REM_S
#define KHN_DIV(name, t, st, min)                                          \
    static inline t khn_div_##name(t x, t y)                               \
    {                                                                      \
        return y == 0 ? x : (x == (t)(min) && y == (t)-1) ? x : (t)((st)x / (st)y); \
    }                                                                      \
    static inline t khn_rem_##name(t x, t y)                               \
    {                                                                      \
        return y == 0 || (x == (t)(min) && y == (t)-1) ? 0 : (t)((st)x % (st)y); \
    }
KHN_DIV(i32, u32, s32, INT32_MIN)
KHN_DIV(i64, u64, s64, INT64_MIN)
#define I32_DIV_S(x, y) khn_div_i32(x, y)
#define I64_DIV_S(x, y) khn_div_i64(x, y)
#define I32_REM_S(x, y) khn_rem_i32(x, y)
#define I64_REM_S(x, y) khn_rem_i64(x, y)
#define DIV_U(x, y) ({ __typeof__(x) khn_n = (x); __typeof__(y) khn_d = (y); khn_d ? khn_n / khn_d : khn_n; })
#define REM_U(x, y) ({ __typeof__(x) khn_n = (x); __typeof__(y) khn_d = (y); khn_d ? khn_n % khn_d : 0; })
