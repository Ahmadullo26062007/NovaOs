/* NovaOS — kernel panic handler.
 *
 * Deliberately simple and defensive: it only relies on the serial driver and
 * the framebuffer console, both of which are safe to call even if they were
 * never initialised (they turn into no-ops).
 */
#include <stdarg.h>
#include <arch/x86_64/cpu.h>
#include <nova/console.h>
#include <nova/format.h>
#include <nova/framebuffer.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/serial.h>

#define PANIC_BG 0x5a0f1au
#define PANIC_FG 0xffffffu

static volatile int panic_in_progress;

void panic_at(const char *file, int line, const char *fmt, ...)
{
    cpu_cli();

    /* A panic inside the panic handler: just stop. */
    if (panic_in_progress)
        cpu_halt_forever();
    panic_in_progress = 1;

    char msg[1536];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    serial_write("\n*** KERNEL PANIC ***\n");
    klog("panic", "%s", msg);
    klog("panic", "at %s:%d", file, line);
    serial_write("System halted.\n");

    if (console_ready()) {
        console_set_color(PANIC_FG, PANIC_BG);
        console_clear();
        console_set_scale(2);
        console_write("KERNEL PANIC\n");
        console_set_scale(1);
        console_write("\n");
        console_write(msg);
        console_write("\n\n");
        char where[160];
        snprintf(where, sizeof(where), "at %s:%d\n\n", file, line);
        console_write(where);
        console_write("System halted.\n");
    }

    cpu_halt_forever();
}
