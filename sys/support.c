/*
 * sys/support.c - freestanding memory primitives for the kernel build.
 *
 * gma900.sys is linked with -nostdlib, so the compiler helpers that GCC emits
 * for structure zeroing (RtlZeroMemory expands to memset) and for the copies
 * done by dxgkrnl-facing code must be provided here.  They are trivial and
 * compiled with -fno-builtin so that the compiler cannot turn them into calls
 * to themselves.
 */
#include <stddef.h>

void *memset(void *destination, int value, size_t count)
{
    volatile unsigned char *bytes = (volatile unsigned char *)destination;

    while (count-- > 0u) {
        *bytes++ = (unsigned char)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t count)
{
    volatile unsigned char *to = (volatile unsigned char *)destination;
    const unsigned char *from = (const unsigned char *)source;

    while (count-- > 0u) {
        *to++ = *from++;
    }
    return destination;
}

void *memmove(void *destination, const void *source, size_t count)
{
    volatile unsigned char *to = (volatile unsigned char *)destination;
    const unsigned char *from = (const unsigned char *)source;

    if (to < from) {
        while (count-- > 0u) {
            *to++ = *from++;
        }
    } else {
        to += count;
        from += count;
        while (count-- > 0u) {
            *--to = *--from;
        }
    }
    return destination;
}
