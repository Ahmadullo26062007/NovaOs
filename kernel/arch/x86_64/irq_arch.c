/* NovaOS — x86_64 IRQ backend: I/O APIC (preferred) or 8259 PIC.
 *
 * In both modes ISA IRQ n arrives on vector 32 + n, so the generic layer
 * does not care which one is active.
 *   - I/O APIC mode: PIC fully masked, LAPIC LINT0 masked, EOI to the LAPIC.
 *   - PIC mode (no I/O APIC, or "irq=pic"): LAPIC virtual wire, EOI to PIC.
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/ioapic.h>
#include <arch/x86_64/lapic.h>
#include <arch/x86_64/pic.h>
#include <nova/acpi.h>
#include <nova/cmdline.h>
#include <nova/irq.h>
#include <nova/kprintf.h>

static bool use_ioapic;
static uint16_t pic_mask = 0xFFFF;

static void irq_vector_handler(struct interrupt_frame *f)
{
    irq_dispatch((unsigned)(f->vector - IRQ_BASE_VECTOR));
}

void arch_irq_init(void)
{
    pic_remap(IRQ_BASE_VECTOR);   /* masked; keeps stray IRQs off exceptions */

    const struct acpi_madt_info *m = acpi_madt();
    if (!lapic_init(acpi_available() ? m->lapic_phys : 0))
        klog("irq", "no usable local APIC");

    bool force_pic = cmdline_has("irq", "pic");
    if (!force_pic && lapic_present() && ioapic_init()) {
        use_ioapic = true;
        pic_disable();
        lapic_disable_virtual_wire();
        for (unsigned irq = 0; irq < IRQ_COUNT; irq++)
            if (irq != IRQ_CASCADE)
                ioapic_route_isa_irq(irq, (uint8_t)(IRQ_BASE_VECTOR + irq),
                                     (uint8_t)lapic_id());
    } else {
        use_ioapic = false;
        if (lapic_present())
            lapic_enable_virtual_wire();
        pic_mask = (uint16_t)~(1u << IRQ_CASCADE);
        pic_set_mask(pic_mask);
    }

    for (unsigned i = 0; i < IRQ_COUNT; i++)
        interrupt_register((uint8_t)(IRQ_BASE_VECTOR + i), irq_vector_handler);

    klog("irq", "mode: %s%s", use_ioapic ? "I/O APIC" : "8259 PIC (LAPIC virtual wire)",
         force_pic ? " (forced by irq=pic)" : "");
}

bool arch_irq_uses_ioapic(void)
{
    return use_ioapic;
}

void arch_irq_unmask(unsigned irq)
{
    uint64_t f = irq_save();
    if (use_ioapic) {
        ioapic_set_isa_masked(irq, false);
    } else {
        pic_mask &= (uint16_t)~(1u << irq);
        pic_set_mask(pic_mask);
    }
    irq_restore(f);
}

void arch_irq_mask(unsigned irq)
{
    uint64_t f = irq_save();
    if (use_ioapic) {
        ioapic_set_isa_masked(irq, true);
    } else {
        pic_mask |= (uint16_t)(1u << irq);
        pic_set_mask(pic_mask);
    }
    irq_restore(f);
}

void arch_irq_eoi(unsigned irq)
{
    if (use_ioapic)
        lapic_eoi();
    else
        pic_eoi(irq);      /* ExtINT: no LAPIC EOI */
}

bool arch_irq_is_spurious(unsigned irq)
{
    return use_ioapic ? false : pic_is_spurious(irq);
}
