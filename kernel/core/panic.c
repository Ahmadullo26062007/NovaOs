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
#include <nova/smp.h>

#define PANIC_BG 0x5a0f1au
#define PANIC_FG 0xffffffu

static volatile int panic_in_progress;

static volatile uint32_t cpus_stopped;

void panic_cpu_stopped(void)
{
    __atomic_add_fetch(&cpus_stopped, 1, __ATOMIC_ACQ_REL);
}

bool panic_active(void)
{
    return __atomic_load_n(&panic_in_progress, __ATOMIC_ACQUIRE);
}

void panic_at(const char *file, int line, const char *fmt, ...)
{
    cpu_cli();

    /* Only the first CPU reports; a second panic (same or other CPU) stops. */
    if (__atomic_exchange_n(&panic_in_progress, 1, __ATOMIC_ACQ_REL))
        cpu_halt_forever();

    /* Stop the other CPUs (they halt silently in their NMI handler), wait
     * briefly for them, then never wait for a lock they might hold. */
    smp_halt_others();
    uint32_t others = smp_online_count() - 1;
    for (int i = 0; i < 1000000 &&
                    __atomic_load_n(&cpus_stopped, __ATOMIC_ACQUIRE) < others; i++)
        cpu_pause();
    kprintf_enter_panic_mode();

    char msg[1536];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    serial_write("\n*** KERNEL PANIC ***\n");
    klog("panic", "%s", msg);
    klog("panic", "at %s:%d (CPU %u)", file, line, smp_current()->index);
    if (others)
        klog("panic", "%u of %u other CPU(s) stopped", cpus_stopped, others);
    serial_write("System halted.\n");

    if (console_ready()) {
        console_set_target(NULL);   /* draw straight to the framebuffer */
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
