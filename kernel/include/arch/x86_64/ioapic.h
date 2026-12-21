/* NovaOS — I/O APIC interrupt routing. */
#ifndef ARCH_X86_64_IOAPIC_H
#define ARCH_X86_64_IOAPIC_H

#include <stdbool.h>
#include <stdint.h>

/* Maps every I/O APIC listed in the MADT and masks all their inputs. */
bool ioapic_init(void);
/* Routes ISA IRQ `irq` (honouring MADT overrides) to `vector` on the CPU
 * with APIC id `dest`. The entry starts masked. */
void ioapic_route_isa_irq(unsigned irq, uint8_t vector, uint8_t dest);
void ioapic_set_isa_masked(unsigned irq, bool masked);
/* GSI the ISA IRQ was routed to (for diagnostics). */
uint32_t ioapic_isa_gsi(unsigned irq);

#endif
