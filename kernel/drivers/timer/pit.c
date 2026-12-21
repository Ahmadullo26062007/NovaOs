/* NovaOS — Intel 8253/8254 Programmable Interval Timer, channel 0 on IRQ0.
 *
 * The PIT is used as the Phase 2 tick source because it needs no
 * calibration. Phase 3 will calibrate the LAPIC timer against it.
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/irq.h>
#include <nova/kprintf.h>
#include <nova/panic.h>
#include <nova/timer.h>

#define PIT_BASE_HZ  1193182u
#define PIT_CH0      0x40
#define PIT_CMD      0x43

static volatile uint64_t ticks;
static uint64_t tick_ns;
static uint32_t actual_hz;

static void pit_irq(void)
{
    ticks++;
}

void timer_init(uint32_t hz)
{
    kassert(hz >= 19 && hz <= PIT_BASE_HZ);
    uint32_t divisor = (PIT_BASE_HZ + hz / 2) / hz;
    if (divisor > 0xFFFF)
        divisor = 0xFFFF;

    outb(PIT_CMD, 0x34);                  /* ch0, lo/hi byte, mode 2 */
    outb(PIT_CH0, divisor & 0xFF);
    outb(PIT_CH0, divisor >> 8);

    tick_ns = (uint64_t)divisor * 1000000000ull / PIT_BASE_HZ;
    actual_hz = PIT_BASE_HZ / divisor;
    irq_register(IRQ_TIMER, pit_irq);
    klog("timer", "PIT: %u Hz requested, divisor %u, %lu ns per tick",
         hz, divisor, tick_ns);
}

uint64_t timer_ticks(void) { return ticks; }
uint32_t timer_frequency(void) { return actual_hz; }

uint64_t timer_uptime_ms(void)
{
    return ticks * tick_ns / 1000000ull;
}

void timer_sleep_ms(uint64_t ms)
{
    kassert(cpu_interrupts_enabled());
    uint64_t until = timer_uptime_ms() + ms;
    while (timer_uptime_ms() < until)
        cpu_hlt();
}
