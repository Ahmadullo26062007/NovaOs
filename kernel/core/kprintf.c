/* NovaOS — kernel output multiplexer (serial + framebuffer console). */
#include <nova/console.h>
#include <nova/format.h>
#include <nova/kprintf.h>
#include <nova/serial.h>

static void sink_all(char c, void *ctx)
{
    (void)ctx;
    serial_putc(c);
    console_putc(c);
}

static void sink_serial(char c, void *ctx)
{
    (void)ctx;
    serial_putc(c);
}

int vkprintf(const char *fmt, va_list ap)
{
    return format_v(sink_all, NULL, fmt, ap);
}

int kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vkprintf(fmt, ap);
    va_end(ap);
    return n;
}

static int serial_printf(const char *fmt, ...) NOVA_PRINTF(1, 2);
static int serial_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = format_v(sink_serial, NULL, fmt, ap);
    va_end(ap);
    return n;
}

int klog(const char *tag, const char *fmt, ...)
{
    int n = serial_printf("[%-6s] ", tag);
    va_list ap;
    va_start(ap, fmt);
    n += format_v(sink_serial, NULL, fmt, ap);
    va_end(ap);
    serial_putc('\n');
    return n + 1;
}
