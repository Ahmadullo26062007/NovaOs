/* NovaOS — Intel 8253/8254 Programmable Interval Timer.
 *
 * Channel 0: periodic tick on IRQ0 (fallback tick source).
 * Channel 2: one-shot, polled through port 0x61 — used as a precise,
 *            interrupt-free reference to calibrate the LAPIC timer.
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <arch/x86_64/pit.h>
#include <nova/irq.h>
#include <nova/kprintf.h>
#include <nova/timer.h>

#define PIT_CH0      0x40
#define PIT_CH2      0x42
#define PIT_CMD      0x43
#define PORT_B       0x61     /* bit0: ch2 gate, bit1: speaker, bit5: OUT2 */

static void pit_irq(void)
{
    timer_tick();
}

void pit_start_periodic(uint32_t hz, uint32_t *actual_hz)
{
    uint32_t divisor = (PIT_BASE_HZ + hz / 2) / hz;
    if (divisor > 0xFFFF)
        divisor = 0xFFFF;
    outb(PIT_CMD, 0x34);                  /* ch0, lo/hi byte, mode 2 */
    outb(PIT_CH0, divisor & 0xFF);
    outb(PIT_CH0, divisor >> 8);
    *actual_hz = PIT_BASE_HZ / divisor;
    irq_register(IRQ_TIMER, pit_irq);
    klog("pit", "channel 0 periodic: divisor %u (%u Hz)", divisor, *actual_hz);
}

bool pit_delay_us(uint32_t us)
{
    uint32_t count = (uint32_t)((uint64_t)PIT_BASE_HZ * us / 1000000u);
    if (count == 0 || count > 0xFFFF)
        return false;

    uint8_t b = inb(PORT_B);
    outb(PORT_B, (uint8_t)((b & ~0x02) | 0x01)); /* speaker off, gate on */
    outb(PIT_CMD, 0xB0);                  /* ch2, lo/hi byte, mode 0 */
    outb(PIT_CH2, count & 0xFF);
    outb(PIT_CH2, count >> 8);

    /* Restart counting by toggling the gate low -> high. */
    b = inb(PORT_B) & (uint8_t)~0x01;
    outb(PORT_B, b);
    outb(PORT_B, b | 0x01);

    for (uint64_t spins = 0; spins < 100000000ull; spins++)
        if (inb(PORT_B) & 0x20)           /* OUT2 goes high at terminal count */
            return true;
    return false;
}
