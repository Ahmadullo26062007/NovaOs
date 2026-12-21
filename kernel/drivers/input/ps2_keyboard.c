/* NovaOS — PS/2 keyboard driver (i8042 controller, scancode set 1).
 *
 * The controller's translation bit is enabled so the keyboard's set 2
 * codes arrive as set 1, which the table below decodes for a US layout.
 * The IRQ handler only decodes and pushes characters into a ring buffer;
 * consumers poll keyboard_getchar() outside interrupt context.
 */
#include <stdint.h>
#include <arch/x86_64/cpu.h>
#include <arch/x86_64/io.h>
#include <nova/irq.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>

#define PS2_DATA    0x60
#define PS2_STATUS  0x64   /* read */
#define PS2_CMD     0x64   /* write */

#define ST_OUT_FULL 0x01
#define ST_IN_FULL  0x02

#define BUF_SIZE 128

static volatile char buf[BUF_SIZE];
static volatile unsigned buf_head, buf_tail;

static bool shift_l, shift_r, ctrl, caps, extended;

static const char normal[0x3A] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0, ' ',
};

static const char shifted[0x3A] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0, ' ',
};

#define SC_LCTRL   0x1D
#define SC_LSHIFT  0x2A
#define SC_RSHIFT  0x36
#define SC_CAPS    0x3A

static bool wait_input_empty(void)
{
    for (int i = 0; i < 100000; i++) {
        if (!(inb(PS2_STATUS) & ST_IN_FULL))
            return true;
        cpu_pause();
    }
    return false;
}

static bool wait_output_full(void)
{
    for (int i = 0; i < 100000; i++) {
        if (inb(PS2_STATUS) & ST_OUT_FULL)
            return true;
        cpu_pause();
    }
    return false;
}

static bool ctrl_cmd(uint8_t cmd)
{
    if (!wait_input_empty())
        return false;
    outb(PS2_CMD, cmd);
    return true;
}

static bool ctrl_write_data(uint8_t v)
{
    if (!wait_input_empty())
        return false;
    outb(PS2_DATA, v);
    return true;
}

static void push_char(char c)
{
    unsigned next = (buf_head + 1) % BUF_SIZE;
    if (next == buf_tail)
        return;                      /* buffer full: drop */
    buf[buf_head] = c;
    buf_head = next;
}

static void keyboard_irq(void)
{
    uint8_t sc = inb(PS2_DATA);

    if (sc == 0xE0) {
        extended = true;
        return;
    }
    bool release = sc & 0x80;
    uint8_t code = sc & 0x7F;

    if (extended) {
        extended = false;
        if (code == SC_LCTRL)        /* right Ctrl */
            ctrl = !release;
        return;                      /* arrows etc.: not handled yet */
    }

    switch (code) {
    case SC_LSHIFT: shift_l = !release; return;
    case SC_RSHIFT: shift_r = !release; return;
    case SC_LCTRL:  ctrl = !release; return;
    case SC_CAPS:   if (!release) caps = !caps; return;
    default: break;
    }
    if (release || code >= sizeof(normal))
        return;

    bool shift = shift_l || shift_r;
    char c = shift ? shifted[code] : normal[code];
    if (c >= 'a' && c <= 'z' && caps)
        c = (char)(c - 'a' + 'A');
    else if (c >= 'A' && c <= 'Z' && caps)
        c = (char)(c - 'A' + 'a');
    if (!c || c == 27)
        return;
    if (ctrl)
        return;                      /* Ctrl shortcuts: later phases */
    push_char(c);
}

bool keyboard_init(void)
{
    /* Disable both ports and flush stale data. */
    if (!ctrl_cmd(0xAD) || !ctrl_cmd(0xA7)) {
        klog("kbd", "no i8042 controller (timeout)");
        return false;
    }
    for (int i = 0; i < 64 && (inb(PS2_STATUS) & ST_OUT_FULL); i++)
        (void)inb(PS2_DATA);

    /* Configuration byte: IRQ1 on, IRQ12 off, port 1 clock on, translate. */
    ctrl_cmd(0x20);
    if (!wait_output_full()) {
        klog("kbd", "i8042 did not return its configuration byte");
        return false;
    }
    uint8_t cfg = inb(PS2_DATA);
    cfg |= 0x01 | 0x40;
    cfg &= (uint8_t)~(0x02 | 0x10);
    ctrl_cmd(0x60);
    ctrl_write_data(cfg);

    ctrl_cmd(0xAE);                  /* enable port 1 */

    /* Make sure the keyboard is scanning (0xF4), expect ACK (0xFA). */
    ctrl_write_data(0xF4);
    uint8_t ack = wait_output_full() ? inb(PS2_DATA) : 0;

    irq_register(IRQ_KEYBOARD, keyboard_irq);
    klog("kbd", "PS/2 keyboard ready (config %#x, enable-scan ack %#x)", cfg, ack);
    return true;
}

bool keyboard_getchar(char *out)
{
    if (buf_tail == buf_head)
        return false;
    *out = buf[buf_tail];
    buf_tail = (buf_tail + 1) % BUF_SIZE;
    return true;
}
