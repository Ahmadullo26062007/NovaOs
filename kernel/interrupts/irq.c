/* NovaOS — generic IRQ handler table and dispatch. */
#include <nova/irq.h>
#include <nova/kprintf.h>
#include <nova/panic.h>

static irq_handler_t handlers[IRQ_COUNT];
static volatile uint64_t counts[IRQ_COUNT];

void irq_init(void)
{
    arch_irq_init();
}

void irq_register(unsigned irq, irq_handler_t handler)
{
    kassert(irq < IRQ_COUNT);
    handlers[irq] = handler;
    arch_irq_unmask(irq);
}

uint64_t irq_count(unsigned irq)
{
    return irq < IRQ_COUNT ? counts[irq] : 0;
}

void irq_dispatch(unsigned irq)
{
    if (arch_irq_is_spurious(irq))
        return;
    counts[irq]++;
    if (handlers[irq])
        handlers[irq]();
    else
        klog("irq", "unexpected IRQ %u", irq);
    arch_irq_eoi(irq);
}
