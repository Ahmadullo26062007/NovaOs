/* NovaOS — system tick source.
 *
 * Backends: the LAPIC timer (preferred, calibrated against the PIT) or the
 * PIT itself on IRQ0 (fallback, or forced with "timer=pit").
 */
#ifndef NOVA_TIMER_H
#define NOVA_TIMER_H

#include <stdint.h>

void timer_init(uint32_t hz);
uint64_t timer_ticks(void);
uint32_t timer_frequency(void);       /* actual programmed rate in Hz */
const char *timer_source(void);       /* "LAPIC timer" / "PIT" */
uint64_t timer_uptime_ms(void);
/* Sleeps with the CPU halted; requires interrupts to be enabled. */
void timer_sleep_ms(uint64_t ms);

/* Called by the backend once per tick, in interrupt context. */
void timer_tick(void);

#endif
