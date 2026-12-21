/* NovaOS — system timer (PIT channel 0 for now). */
#ifndef NOVA_TIMER_H
#define NOVA_TIMER_H

#include <stdint.h>

void timer_init(uint32_t hz);
uint64_t timer_ticks(void);
uint32_t timer_frequency(void);       /* actual programmed rate in Hz */
uint64_t timer_uptime_ms(void);
/* Sleeps with the CPU halted; requires interrupts to be enabled. */
void timer_sleep_ms(uint64_t ms);

#endif
