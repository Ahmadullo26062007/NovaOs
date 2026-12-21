/* NovaOS — legacy 8259A PIC pair.
 *
 * Remapped to vectors 32..47 even when unused, so a stray PIC interrupt can
 * never be mistaken for a CPU exception.
 */
#include <arch/x86_64/io.h>
#include <arch/x86_64/pic.h>

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define PIC_EOI       0x20
#define PIC_READ_ISR  0x0B

void pic_set_mask(uint16_t mask)
{
    outb(PIC1_DATA, mask & 0xFF);
    outb(PIC2_DATA, mask >> 8);
}

void pic_remap(uint8_t base)
{
    outb(PIC1_CMD, 0x11);  io_wait();     /* ICW1: init, expect ICW4 */
    outb(PIC2_CMD, 0x11);  io_wait();
    outb(PIC1_DATA, base);     io_wait(); /* ICW2: vector offsets */
    outb(PIC2_DATA, base + 8); io_wait();
    outb(PIC1_DATA, 0x04); io_wait();     /* ICW3: slave on IRQ2 */
    outb(PIC2_DATA, 0x02); io_wait();
    outb(PIC1_DATA, 0x01); io_wait();     /* ICW4: 8086 mode */
    outb(PIC2_DATA, 0x01); io_wait();
    pic_set_mask(0xFFFF);
}

void pic_disable(void)
{
    pic_set_mask(0xFFFF);
}

void pic_eoi(unsigned irq)
{
    if (irq >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

/* IRQ7/IRQ15 can fire spuriously; the in-service register tells. */
bool pic_is_spurious(unsigned irq)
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
