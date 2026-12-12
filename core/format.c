/*
 * core/format.c - minimal snprintf() subset, see core/format.h.
 *
 * Deliberately simple: no floating point, no locale, no allocation, no
 * dependency on libc.  Used by the kernel driver for DbgPrint() diagnostics
 * and by the native unit tests (which also test this code).
 */
#include "format.h"

#include <stdint.h>

struct out {
    char *buffer;
    size_t cap;
    size_t written; /* characters that would have been written */
};

static void out_char(struct out *o, char c)
{
    if (o->written + 1 < o->cap) {
        o->buffer[o->written] = c;
    }
    o->written++;
}

static void out_pad(struct out *o, char c, int count)
{
    for (int i = 0; i < count; i++) {
        out_char(o, c);
    }
}

static void out_str(struct out *o, const char *s)
{
    if (s == NULL) {
        s = "(null)";
    }
    while (*s != '\0') {
        out_char(o, *s++);
    }
}

/* Convert `value` to `base` (10 or 16) into tmp, return digit count. */
static int u32_to_base(uint32_t value, unsigned base, char *tmp, int upper)
{
    static const char lower[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = upper ? upper_digits : lower;
    char reversed[32];
    int n = 0;

    if (base < 2 || base > 16) {
        return 0;
    }
    do {
        reversed[n++] = digits[value % base];
        value /= base;
    } while (value != 0);

    for (int i = 0; i < n; i++) {
        tmp[i] = reversed[n - 1 - i];
    }
    return n;
}

static void out_number(struct out *o, uint32_t value, unsigned base, int upper,
                       int width, int zero_pad)
{
    char tmp[32];
    int n = u32_to_base(value, base, tmp, upper);

    if (width > n) {
        out_pad(o, zero_pad ? '0' : ' ', width - n);
    }
    for (int i = 0; i < n; i++) {
        out_char(o, tmp[i]);
    }
}

int gma900_vsnprintf(char *buffer, size_t cap, const char *fmt, va_list args)
{
    struct out o;
    o.buffer = buffer;
    o.cap = cap;
    o.written = 0;

    if (buffer == NULL || cap == 0) {
        /* Still count, but never dereference. */
        o.buffer = NULL;
        o.cap = 0;
    }

    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            out_char(&o, *p);
            continue;
        }
        p++;
        if (*p == '\0') {
            out_char(&o, '%');
            break;
        }
        if (*p == '%') {
            out_char(&o, '%');
            continue;
        }

        int zero_pad = 0;
        int width = 0;
        if (*p == '0') {
            zero_pad = 1;
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            if (width > 255) {
                width = 255; /* keep the padding bounded */
            }
            p++;
        }

        /* Length modifiers are accepted and ignored: all integer arguments
         * are read as 32 bit by design (see format.h). */
        while (*p == 'h' || *p == 'l' || *p == 'z' || *p == 'j' || *p == 't') {
            p++;
        }

        switch (*p) {
        case 'd':
        case 'i': {
            int32_t value = (int32_t)va_arg(args, int);
            uint32_t magnitude;
            if (value < 0) {
                out_char(&o, '-');
                magnitude = (uint32_t)(-(int64_t)value);
                if (width > 0) {
                    width--;
                }
            } else {
                magnitude = (uint32_t)value;
            }
            out_number(&o, magnitude, 10, 0, width, zero_pad);
            break;
        }
        case 'u':
            out_number(&o, va_arg(args, unsigned int), 10, 0, width, zero_pad);
            break;
        case 'x':
            out_number(&o, va_arg(args, unsigned int), 16, 0, width, zero_pad);
            break;
        case 'X':
            out_number(&o, va_arg(args, unsigned int), 16, 1, width, zero_pad);
            break;
        case 'p':
            out_pad(&o, ' ', width > 10 ? width - 10 : 0);
            out_char(&o, '0');
            out_char(&o, 'x');
            out_number(&o, (uint32_t)(uintptr_t)va_arg(args, void *), 16, 0, 8,
                       1);
            break;
        case 'c':
            out_char(&o, (char)va_arg(args, int));
            break;
        case 's':
            out_str(&o, va_arg(args, const char *));
            break;
        default:
            /* Unknown conversion: emit it literally so bugs are visible. */
            out_char(&o, '%');
            out_char(&o, *p);
            break;
        }
    }

    if (o.cap > 0 && o.buffer != NULL) {
        size_t index = o.written < o.cap - 1 ? o.written : o.cap - 1;
        o.buffer[index] = '\0';
    }
    return (int)o.written;
}

int gma900_snprintf(char *buffer, size_t cap, const char *fmt, ...)
{
    va_list args;
    int result;

    va_start(args, fmt);
    result = gma900_vsnprintf(buffer, cap, fmt, args);
    va_end(args);
    return result;
}
