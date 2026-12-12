/*
 * core/format.h - tiny, allocation-free formatting for kernel and test code.
 *
 * The Windows kernel has no snprintf(), and the core layer must not depend on
 * a C library, so the project ships this minimal formatter.  It supports the
 * subset that the driver actually uses:
 *
 *   %s %c %d %i %u %x %X %p
 *   with optional '0' padding and a decimal field width, e.g. %08x, %4u.
 *   Length modifiers 'h', 'l', 'll', 'z' are accepted (and ignored, values
 *   are read as 32 bit for d/i/u/x/X and as a pointer for %p).
 *
 * Semantics follow C99 snprintf(): the return value is the number of
 * characters (excluding the terminating NUL) that *would* have been written,
 * and the output is always NUL terminated when cap > 0.
 */
#ifndef GMA900_CORE_FORMAT_H
#define GMA900_CORE_FORMAT_H

#include <stddef.h>
#include <stdarg.h>

int gma900_vsnprintf(char *buffer, size_t cap, const char *fmt, va_list args);
int gma900_snprintf(char *buffer, size_t cap, const char *fmt, ...);

#endif /* GMA900_CORE_FORMAT_H */
