/*
 * sys/support.c - freestanding memory primitives for the kernel build.
 *
 * gma900.sys is linked with -nostdlib, so the compiler helpers that GCC emits
 * for structure zeroing (RtlZeroMemory expands to memset) and for the copies
 * done by dxgkrnl-facing code must be provided here.  They are trivial and
 * compiled with -fno-builtin so that the compiler cannot turn them into calls
 * to themselves.
 *
 * preview.73: the byte loops were the reason the desktop repainted top-to-
 * bottom at ~20-30 Hz (3 MB of byte stores into the WC BAR2 window per
 * frame, on DISPATCH_LEVEL).  On x86 use rep movsl / rep stosl (no FPU/XMM,
 * safe at DISPATCH_LEVEL); the byte tail handles the rest.
 */
#include <stddef.h>

void *memset(void *destination, int value, size_t count)
{
#if defined(__i386__)
    unsigned char *to = (unsigned char *)destination;
    unsigned int dwords = (unsigned int)(count >> 2);
    unsigned int pattern = (unsigned char)value;

    pattern |= pattern << 8;
    pattern |= pattern << 16;
    if (dwords != 0u) {
        __asm__ __volatile__("cld\n\t"
                             "rep stosl"
                             : "+D"(to), "+c"(dwords)
                             : "a"(pattern)
                             : "memory");
    }
    count &= 3u;
    while (count-- > 0u) {
        *to++ = (unsigned char)value;
    }
#else
    volatile unsigned char *bytes = (volatile unsigned char *)destination;

    while (count-- > 0u) {
        *bytes++ = (unsigned char)value;
    }
#endif
    return destination;
}

void *memcpy(void *destination, const void *source, size_t count)
{
#if defined(__i386__)
    unsigned char *to = (unsigned char *)destination;
    const unsigned char *from = (const unsigned char *)source;
    unsigned int dwords = (unsigned int)(count >> 2);

    if (dwords != 0u) {
        __asm__ __volatile__("cld\n\t"
                             "rep movsl"
                             : "+S"(from), "+D"(to), "+c"(dwords)
                             :
                             : "memory");
    }
    count &= 3u;
    while (count-- > 0u) {
        *to++ = *from++;
    }
#else
    volatile unsigned char *to = (volatile unsigned char *)destination;
    const unsigned char *from = (const unsigned char *)source;

    while (count-- > 0u) {
        *to++ = *from++;
    }
#endif
    return destination;
}

void *memmove(void *destination, const void *source, size_t count)
{
#if defined(__i386__)
    const unsigned char *from = (const unsigned char *)source;
    unsigned char *to = (unsigned char *)destination;

    if (to <= from) {
        return memcpy(destination, source, count);
    }
    from += count;
    to += count;
    {
        unsigned int tail = (unsigned int)(count & 3u);
        unsigned int dwords = (unsigned int)(count >> 2);
        /* rep movsl with DF=1 works on the DWORD at ESI/EDI: point at the
         * last DWORD (not one past the end). */
        from -= tail;
        to -= tail;
        from -= 4;
        to -= 4;
        if (dwords != 0u) {
            __asm__ __volatile__("std\n\t"
                                 "rep movsl\n\t"
                                 "cld"
                                 : "+S"(from), "+D"(to), "+c"(dwords)
                                 :
                                 : "memory");
        }
        count = tail;
    }
    while (count-- > 0u) {
        *--to = *--from;
    }
#else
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
#endif
    return destination;
}
