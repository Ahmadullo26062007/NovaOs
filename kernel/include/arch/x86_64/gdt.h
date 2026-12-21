/* NovaOS — Global Descriptor Table and Task State Segment.
 *
 * Layout (selector: descriptor):
 *   0x00 null
 *   0x08 kernel code (64-bit)       0x10 kernel data
 *   0x18 user data   (DPL 3)        0x20 user code (64-bit, DPL 3)
 *   0x28 TSS (16-byte system descriptor)
 * User data precedes user code so SYSRET can be used later (Phase 5).
 */
#ifndef ARCH_X86_64_GDT_H
#define ARCH_X86_64_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_DATA   (0x18 | 3)
#define GDT_USER_CODE   (0x20 | 3)
#define GDT_TSS         0x28

/* Interrupt Stack Table slots (1-based, as used in IDT gates). */
#define IST_DOUBLE_FAULT   1
#define IST_NMI            2
#define IST_MACHINE_CHECK  3

void gdt_init(void);
/* Stack used when entering ring 0 from ring 3 (Phase 5). */
void tss_set_kernel_stack(uint64_t rsp0);

#endif
