/* NovaOS — kernel logging.
 *
 * kprintf() writes to every active sink: the serial port (always, once
 * initialised) and the framebuffer console (when available).
 * klog() writes only to the serial port, prefixed with a log tag, so that
 * diagnostic noise does not clutter the screen.
 */
#ifndef NOVA_KPRINTF_H
#define NOVA_KPRINTF_H

#include <stdarg.h>
#include <nova/compiler.h>

int kprintf(const char *fmt, ...) NOVA_PRINTF(1, 2);
int vkprintf(const char *fmt, va_list ap);

int klog(const char *tag, const char *fmt, ...) NOVA_PRINTF(2, 3);

/* Output stops taking the lock (used once by panic). */
void kprintf_enter_panic_mode(void);

#endif
