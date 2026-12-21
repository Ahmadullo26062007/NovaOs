/* NovaOS — Interrupt Descriptor Table and interrupt dispatch. */
#ifndef ARCH_X86_64_IDT_H
#define ARCH_X86_64_IDT_H

#include <stdint.h>

/* Register state pushed by isr.asm. Field order mirrors the stack layout. */
struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error_code;
    /* pushed by the CPU */
    uint64_t rip, cs, rflags, rsp, ss;
};

typedef void (*interrupt_handler_t)(struct interrupt_frame *frame);

#define IRQ_BASE_VECTOR   32      /* legacy IRQ 0..15 -> vectors 32..47 */
#define SPURIOUS_VECTOR   0xFF    /* LAPIC spurious vector (set by Limine) */

void idt_init(void);
/* Loads the (shared) IDT on the calling CPU — used by APs. */
void idt_load(void);
void interrupt_register(uint8_t vector, interrupt_handler_t handler);

/* Defined in exceptions.c */
void exception_handle(struct interrupt_frame *frame);
const char *exception_name(uint64_t vector);

#endif
