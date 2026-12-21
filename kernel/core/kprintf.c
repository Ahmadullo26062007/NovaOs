/* NovaOS — kernel output multiplexer (serial + framebuffer console). */
#include <nova/console.h>
#include <nova/format.h>
#include <nova/kprintf.h>
#include <nova/serial.h>
#include <nova/spinlock.h>

/* One lock for all kernel output so lines from different CPUs do not
 * interleave. In panic mode the lock is bypassed (the owner may be a CPU
 * that was just stopped). */
static spinlock_t out_lock = SPINLOCK_INIT;
static volatile int panic_mode;

void kprintf_enter_panic_mode(void)
{
    panic_mode = 1;
}

static uint64_t out_lock_take(void)
{
    uint64_t f = irq_save();
    if (!panic_mode)
        spin_lock(&out_lock);
    return f;
}

static void out_lock_drop(uint64_t f)
{
    if (!panic_mode)
        spin_unlock(&out_lock);
    irq_restore(f);
}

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
    uint64_t f = out_lock_take();
    int n = format_v(sink_all, NULL, fmt, ap);
    out_lock_drop(f);
    return n;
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
    uint64_t f = out_lock_take();
    int n = serial_printf("[%-6s] ", tag);
    va_list ap;
    va_start(ap, fmt);
    n += format_v(sink_serial, NULL, fmt, ap);
    va_end(ap);
    serial_putc('\n');
    out_lock_drop(f);
    return n + 1;
}
