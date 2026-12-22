/* NovaOS — IDT setup and central interrupt dispatcher. */
#include <stdint.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <nova/compiler.h>
#include <nova/kprintf.h>
#include <nova/sched.h>

struct NOVA_PACKED idt_gate {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;          /* bits 0..2: IST index, 0 = none */
    uint8_t  type_attr;    /* P | DPL | 0 | type */
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
};
_Static_assert(sizeof(struct idt_gate) == 16, "IDT gate must be 16 bytes");

struct NOVA_PACKED idtr {
    uint16_t limit;
    uint64_t base;
};

#define GATE_INTERRUPT 0x8E   /* present, DPL0, 64-bit interrupt gate (IF=0) */

static struct idt_gate idt[256] __attribute__((aligned(16)));
static interrupt_handler_t handlers[256];

extern const uint64_t isr_stub_table[256];

static void set_gate(uint8_t vector, uint64_t handler, uint8_t ist)
{
    idt[vector] = (struct idt_gate){
        .offset_low = handler & 0xFFFF,
        .selector = GDT_KERNEL_CODE,
        .ist = ist & 0x7,
        .type_attr = GATE_INTERRUPT,
        .offset_mid = (handler >> 16) & 0xFFFF,
        .offset_high = (uint32_t)(handler >> 32),
        .reserved = 0,
    };
}

void idt_load(void)
{
    struct idtr idtr = { .limit = sizeof(idt) - 1, .base = (uint64_t)idt };
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}

void idt_init(void)
{
    for (int v = 0; v < 256; v++)
        set_gate((uint8_t)v, isr_stub_table[v], 0);

    /* Faults that may happen with a broken stack get a known-good one. */
    set_gate(2, isr_stub_table[2], IST_NMI);
    set_gate(8, isr_stub_table[8], IST_DOUBLE_FAULT);
    set_gate(18, isr_stub_table[18], IST_MACHINE_CHECK);
    /* int3 and into may be executed by user programs (debug breaks,
     * Windows __debugbreak): DPL 3, otherwise ring 3 gets #GP instead. */
    idt[3].type_attr = GATE_INTERRUPT | 0x60;
    idt[4].type_attr = GATE_INTERRUPT | 0x60;

    idt_load();

    klog("idt", "loaded: 256 vectors (IST: NMI=%d, #DF=%d, #MC=%d)",
         IST_NMI, IST_DOUBLE_FAULT, IST_MACHINE_CHECK);
}

void interrupt_register(uint8_t vector, interrupt_handler_t handler)
{
    handlers[vector] = handler;
}

/* Called from isr_common with interrupts disabled. */
void interrupt_dispatch(struct interrupt_frame *frame);
void interrupt_dispatch(struct interrupt_frame *frame)
{
    interrupt_handler_t h = handlers[frame->vector];
    if (h) {
        h(frame);
        /* Handlers send their EOI themselves, so switching here is safe. */
        sched_preempt_point();
        sched_check_kill(frame->cs);     /* safe point: returning to ring 3 */
        return;
    }
    if (frame->vector < 32) {
        exception_handle(frame);
        return;
    }
    if (frame->vector == SPURIOUS_VECTOR)
        return;   /* LAPIC spurious interrupt: no EOI, just ignore */

    klog("int", "unhandled interrupt vector %lu", frame->vector);
}
