/*
 * printf-style formatting, just what the shell needs (it has no C library).
 */
#include "host.h"

static int fmt_u(char *out, unsigned long long v, int base, int width, char pad, int upper)
{
    char tmp[24];
    int n = 0, len = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v);
    while (n < width--)
        out[len++] = pad;
    while (n)
        out[len++] = tmp[--n];
    return len;
}

int kh_vformat(char *buf, int size, const char *fmt, __builtin_va_list ap)
{
    int len = 0;
    char tmp[64];
    for (; *fmt; fmt++) {
        int width = 0, longlong = 0, n = 0;
        char pad = ' ';
        const char *s = tmp;
        if (*fmt != '%') {
            if (len < size - 1)
                buf[len] = *fmt;
            len++;
            continue;
        }
        fmt++;
        if (*fmt == '0')
            pad = '0';
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') {
            longlong++;
            fmt++;
        }
        switch (*fmt) {
        case 'd': {
            long long v = longlong >= 2 ? __builtin_va_arg(ap, long long) : __builtin_va_arg(ap, int);
            if (v < 0) {
                tmp[n++] = '-';
                v = -v;
            }
            n += fmt_u(tmp + n, (unsigned long long)v, 10, width, pad, 0);
            break;
        }
        case 'u':
            n = fmt_u(tmp, longlong >= 2 ? __builtin_va_arg(ap, unsigned long long)
                                         : __builtin_va_arg(ap, unsigned), 10, width, pad, 0);
            break;
        case 'x':
        case 'X':
            n = fmt_u(tmp, longlong >= 2 ? __builtin_va_arg(ap, unsigned long long)
                                         : __builtin_va_arg(ap, unsigned), 16, width, pad, *fmt == 'X');
            break;
        case 'p':
            tmp[0] = '0';
            tmp[1] = 'x';
            n = 2 + fmt_u(tmp + 2, (unsigned long)__builtin_va_arg(ap, void *), 16, 8, '0', 0);
            break;
        case 'c':
            tmp[n++] = (char)__builtin_va_arg(ap, int);
            break;
        case 's':
            s = __builtin_va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            while (s[n])
                n++;
            break;
        case '%':
            tmp[n++] = '%';
            break;
        default:
            tmp[n++] = '?';
            break;
        }
        for (int i = 0; i < n; i++) {
            if (len < size - 1)
                buf[len] = s[i];
            len++;
        }
    }
    if (size > 0)
        buf[len < size ? len : size - 1] = 0;
    return len;
}

int kh_format(char *buf, int size, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = kh_vformat(buf, size, fmt, ap);
    __builtin_va_end(ap);
    return n;
}
