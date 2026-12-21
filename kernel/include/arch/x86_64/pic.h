/* NovaOS — legacy 8259A PIC pair. */
#ifndef ARCH_X86_64_PIC_H
#define ARCH_X86_64_PIC_H

#include <stdbool.h>
#include <stdint.h>

void pic_remap(uint8_t base_vector);   /* leaves every line masked */
void pic_set_mask(uint16_t mask);      /* bit n = IRQ n masked */
void pic_disable(void);                /* mask everything (I/O APIC mode) */
void pic_eoi(unsigned irq);
bool pic_is_spurious(unsigned irq);

#endif
