/* NovaOS — local APIC (xAPIC MMIO mode). */
#ifndef ARCH_X86_64_LAPIC_H
#define ARCH_X86_64_LAPIC_H

#include <stdbool.h>
#include <stdint.h>

#define LAPIC_TIMER_VECTOR 0x40

/* Maps the LAPIC registers (address from MADT if given, else the MSR). */
bool lapic_init(uint64_t madt_phys);
bool lapic_present(void);
uint32_t lapic_id(void);
void lapic_eoi(void);

/* Virtual wire: LINT0 = ExtINT (8259 PIC output), LINT1 = NMI. */
void lapic_enable_virtual_wire(void);
/* I/O APIC mode: LINT0 masked, LINT1 = NMI. */
void lapic_disable_virtual_wire(void);

/* Calibrates against the PIT and starts a periodic timer that calls
 * timer_tick(). Returns false if calibration failed. */
bool lapic_timer_start(uint32_t hz, uint32_t *actual_hz);
uint64_t lapic_timer_ticks_per_ms(void);

/* Application processors */
void lapic_init_ap(void);
/* Starts the AP's periodic timer with the BSP's calibration. */
bool lapic_timer_start_ap(void);
void lapic_send_nmi_all_but_self(void);
void lapic_send_ipi_all_but_self(uint8_t vector);

#endif
