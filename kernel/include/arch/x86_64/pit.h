/* NovaOS — 8253/8254 Programmable Interval Timer. */
#ifndef ARCH_X86_64_PIT_H
#define ARCH_X86_64_PIT_H

#include <stdbool.h>
#include <stdint.h>

#define PIT_BASE_HZ 1193182u

/* Channel 0 periodic interrupts on IRQ0 (fallback tick source). */
void pit_start_periodic(uint32_t hz, uint32_t *actual_hz);
/* Busy-waits `us` microseconds (<= 50000) using channel 2, without
 * interrupts. Returns false if the PIT did not respond. */
bool pit_delay_us(uint32_t us);

#endif
