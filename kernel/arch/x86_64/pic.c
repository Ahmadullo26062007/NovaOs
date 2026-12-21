/* NovaOS — legacy 8259A PIC pair, routed to the CPU through the local APIC
 * in "virtual wire" mode.
 *
 * Limine (base revision >= 5) leaves the local APIC enabled with LINT0
 * masked and all PIC lines masked, so PIC interrupts would never reach the
 * CPU. We therefore:
 *   1. remap the PICs to vectors 32..47 (away from CPU exceptions),
 *   2. program LAPIC LINT0 as ExtINT and LINT1 as NMI (virtual wire mode).
 * ExtINT interrupts are acknowledged at the PIC only — no LAPIC EOI.
 * Phase 3 replaces this with the I/O APIC once ACPI (MADT) is parsed.
 */
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/io.h>
#include <nova/irq.h>
#include <nova/kprintf.h>
#include <nova/vmm.h>

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define PIC_EOI       0x20
#define PIC_READ_ISR  0x0B

/* Local APIC registers (byte offsets) */
#define LAPIC_ID      0x020
#define LAPIC_VERSION 0x030
#define LAPIC_TPR     0x080
#define LAPIC_SVR     0x0F0
#define LAPIC_LINT0   0x350
#define LAPIC_LINT1   0x360

#define LVT_MASKED    (1u << 16)
#define LVT_EXTINT    (7u << 8)
#define LVT_NMI       (4u << 8)

static volatile uint32_t *lapic;
static uint16_t irq_mask = 0xFFFF;   /* 1 = masked */

static inline uint32_t lapic_read(uint32_t reg) { return lapic[reg / 4]; }
static inline void lapic_write(uint32_t reg, uint32_t v) { lapic[reg / 4] = v; }

static void pic_write_mask(void)
{
    outb(PIC1_DATA, irq_mask & 0xFF);
    outb(PIC2_DATA, irq_mask >> 8);
}

static void pic_remap(void)
{
    outb(PIC1_CMD, 0x11);  io_wait();     /* ICW1: init, expect ICW4 */
    outb(PIC2_CMD, 0x11);  io_wait();
    outb(PIC1_DATA, IRQ_BASE_VECTOR);     io_wait();   /* ICW2: offsets */
    outb(PIC2_DATA, IRQ_BASE_VECTOR + 8); io_wait();
    outb(PIC1_DATA, 0x04); io_wait();     /* ICW3: slave on IRQ2 */
    outb(PIC2_DATA, 0x02); io_wait();
    outb(PIC1_DATA, 0x01); io_wait();     /* ICW4: 8086 mode */
    outb(PIC2_DATA, 0x01); io_wait();
    pic_write_mask();
}

static void lapic_virtual_wire(void)
{
    uint64_t base = rdmsr(MSR_APIC_BASE);
    if (!(base & (1ull << 11))) {
        klog("irq", "local APIC disabled: PIC drives the INTR pin directly");
        return;
    }
    lapic = vmm_map_mmio(base & 0xFFFFFF000ull, 4096);

    lapic_write(LAPIC_TPR, 0);
    lapic_write(LAPIC_SVR, lapic_read(LAPIC_SVR) | 0x100 | SPURIOUS_VECTOR);
    lapic_write(LAPIC_LINT0, LVT_EXTINT);         /* unmasked, edge */
    lapic_write(LAPIC_LINT1, LVT_NMI);

    klog("irq", "LAPIC id %u ver %#x at phys %#lx: virtual wire mode",
         lapic_read(LAPIC_ID) >> 24, lapic_read(LAPIC_VERSION) & 0xFF,
         (uint64_t)(base & 0xFFFFFF000ull));
}

static void pic_vector_handler(struct interrupt_frame *f)
{
    irq_dispatch((unsigned)(f->vector - IRQ_BASE_VECTOR));
}

void arch_irq_init(void)
{
    pic_remap();
    for (unsigned i = 0; i < IRQ_COUNT; i++)
        interrupt_register((uint8_t)(IRQ_BASE_VECTOR + i), pic_vector_handler);
    lapic_virtual_wire();
    arch_irq_unmask(IRQ_CASCADE);                 /* let slave IRQs through */
    klog("irq", "8259 PIC remapped to vectors %d-%d",
         IRQ_BASE_VECTOR, IRQ_BASE_VECTOR + 15);
}

void arch_irq_unmask(unsigned irq)
{
    uint64_t f = irq_save();
    irq_mask &= (uint16_t)~(1u << irq);
    pic_write_mask();
    irq_restore(f);
}

void arch_irq_mask(unsigned irq)
{
    uint64_t f = irq_save();
    irq_mask |= (uint16_t)(1u << irq);
    pic_write_mask();
    irq_restore(f);
}

void arch_irq_eoi(unsigned irq)
{
    if (irq >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

/* IRQ7/IRQ15 can fire spuriously; the in-service register tells. */
bool arch_irq_is_spurious(unsigned irq)
{
    if (irq == 7) {
        outb(PIC1_CMD, PIC_READ_ISR);
        return !(inb(PIC1_CMD) & 0x80);
    }
    if (irq == 15) {
        outb(PIC2_CMD, PIC_READ_ISR);
        if (!(inb(PIC2_CMD) & 0x80)) {
            outb(PIC1_CMD, PIC_EOI);     /* master still saw IRQ2 */
            return true;
        }
    }
    return false;
}
