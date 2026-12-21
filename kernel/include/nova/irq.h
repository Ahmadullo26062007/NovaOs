/* NovaOS — hardware interrupt (IRQ) layer.
 *
 * Generic part (kernel/interrupts/irq.c) keeps the handler table; the
 * architecture provides routing, masking and EOI (arch_irq_* below).
 * IRQ numbers are legacy ISA lines 0..15 for now (Phase 3: I/O APIC GSIs).
 */
#ifndef NOVA_IRQ_H
#define NOVA_IRQ_H

#include <stdbool.h>
#include <stdint.h>

#define IRQ_COUNT 16

#define IRQ_TIMER     0
#define IRQ_KEYBOARD  1
#define IRQ_CASCADE   2

typedef void (*irq_handler_t)(void);

void irq_init(void);
/* Installs the handler and unmasks the line. */
void irq_register(unsigned irq, irq_handler_t handler);
uint64_t irq_count(unsigned irq);

/* Called by the architecture's interrupt entry. */
void irq_dispatch(unsigned irq);

/* Architecture hooks */
void arch_irq_init(void);
void arch_irq_unmask(unsigned irq);
void arch_irq_mask(unsigned irq);
void arch_irq_eoi(unsigned irq);
bool arch_irq_is_spurious(unsigned irq);
bool arch_irq_uses_ioapic(void);

#endif
