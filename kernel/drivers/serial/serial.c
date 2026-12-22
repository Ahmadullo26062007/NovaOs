/* NovaOS — 16550 UART driver for COM1.
 *
 * Used as the primary debug channel: it works before the framebuffer is up
 * and QEMU can redirect it to the host terminal or a log file.
 */
#include <stdint.h>
#include <arch/x86_64/io.h>
#include <arch/x86_64/cpu.h>
#include <nova/serial.h>

#define COM1 0x3F8
#define COM2 0x2F8

/* Register offsets from the base port. */
#define UART_DATA        0   /* DLAB=0: RX/TX buffer; DLAB=1: divisor low  */
#define UART_IER         1   /* DLAB=0: interrupt enable; DLAB=1: div high */
#define UART_FCR         2   /* FIFO control                                */
#define UART_LCR         3   /* line control                                */
#define UART_MCR         4   /* modem control                               */
#define UART_LSR         5   /* line status                                 */

#define LSR_THR_EMPTY    0x20

static bool serial_ok;

bool serial_init(void)
{
    outb(COM1 + UART_IER, 0x00);     /* no interrupts (polling mode)        */
    outb(COM1 + UART_LCR, 0x80);     /* DLAB on                             */
    outb(COM1 + UART_DATA, 0x01);    /* divisor 1 -> 115200 baud            */
    outb(COM1 + UART_IER, 0x00);
    outb(COM1 + UART_LCR, 0x03);     /* DLAB off, 8 bits, no parity, 1 stop */
    outb(COM1 + UART_FCR, 0xC7);     /* enable + clear FIFOs, 14-byte level */
    outb(COM1 + UART_MCR, 0x1E);     /* loopback mode for self-test         */

    outb(COM1 + UART_DATA, 0xAE);
    if (inb(COM1 + UART_DATA) != 0xAE) {
        serial_ok = false;           /* no UART (or broken one) */
        return false;
    }

    outb(COM1 + UART_MCR, 0x0F);     /* normal mode: DTR, RTS, OUT1, OUT2   */
    serial_ok = true;
    return true;
}

bool serial_ready(void)
{
    return serial_ok;
}

static void serial_put_raw(char c)
{
    /* Bounded wait so a stuck UART cannot hang the kernel forever. */
    for (int spins = 0; spins < 100000; spins++) {
        if (inb(COM1 + UART_LSR) & LSR_THR_EMPTY) {
            outb(COM1 + UART_DATA, (uint8_t)c);
            return;
        }
        cpu_pause();
    }
}

void serial_putc(char c)
{
    if (!serial_ok)
        return;
    if (c == '\n')
        serial_put_raw('\r');
    serial_put_raw(c);
}

void serial_write(const char *s)
{
    while (*s)
        serial_putc(*s++);
}

/* ------------------------------------------------------------ COM2: test events
 *
 * A second UART, when there is one (QEMU: a second -serial), carries one
 * byte per event for the test tools (tools/qemu-test.sh counts the keys the
 * kernel has queued) without mixing into the COM1 log. */
static bool com2_ok;

static void com2_init(void)
{
    outb(COM2 + UART_IER, 0x00);
    outb(COM2 + UART_LCR, 0x80);
    outb(COM2 + UART_DATA, 0x01);
    outb(COM2 + UART_IER, 0x00);
    outb(COM2 + UART_LCR, 0x03);
    outb(COM2 + UART_FCR, 0xC7);
    outb(COM2 + UART_MCR, 0x1E);
    outb(COM2 + UART_DATA, 0x5A);
    com2_ok = inb(COM2 + UART_DATA) == 0x5A;
    outb(COM2 + UART_MCR, 0x0F);
}

void serial_event(char c)
{
    static bool tried;
    uint64_t f = irq_save();
    if (!tried) {
        tried = true;
        com2_init();
    }
    if (com2_ok)
        for (int spins = 0; spins < 100000; spins++)
            if (inb(COM2 + UART_LSR) & LSR_THR_EMPTY) {
                outb(COM2 + UART_DATA, (uint8_t)c);
                break;
            }
    irq_restore(f);
}

