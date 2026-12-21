/* NovaOS — printf-style formatter shared by all kernel output sinks.
 *
 * Supported conversions: %c %s %d %i %u %x %X %p %%
 * Supported flags/width: '-', '0', '#' (0x prefix), width (number or '*'),
 *                        precision for %s ('.N' or '.*')
 * Supported length modifiers: l, ll, z
 */
#ifndef NOVA_FORMAT_H
#define NOVA_FORMAT_H

#include <stdarg.h>
#include <stddef.h>

/* Called once per output character. */
typedef void (*format_putc_fn)(char c, void *ctx);

/* Returns the number of characters emitted. */
int format_v(format_putc_fn out, void *ctx, const char *fmt, va_list ap);

/* Bounded string formatting; always NUL-terminates when size > 0.
 * Returns the length the full output would have had. */
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif
