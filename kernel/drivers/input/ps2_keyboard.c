/* NovaOS — PS/2 keyboard driver (i8042 controller, scancode set 1).
 *
 * The controller's translation bit is enabled so the keyboard's set 2
 * codes arrive as set 1, which the table below decodes for a US layout.
 * The IRQ handler only decodes and pushes characters into the shared
 * keyboard buffer (drivers/input/input.c).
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
        if (release)
            return;
        switch (code) {              /* the grey keys of set 1 (E0 xx) */
        case 0x48: keyboard_push_char((char)KEY_UP); break;
        case 0x50: keyboard_push_char((char)KEY_DOWN); break;
        case 0x4B: keyboard_push_char((char)KEY_LEFT); break;
        case 0x4D: keyboard_push_char((char)KEY_RIGHT); break;
        case 0x47: keyboard_push_char((char)KEY_HOME); break;
        case 0x4F: keyboard_push_char((char)KEY_END); break;
        case 0x53: keyboard_push_char((char)KEY_DELETE); break;
        case 0x49: keyboard_push_char((char)KEY_PGUP); break;
        case 0x51: keyboard_push_char((char)KEY_PGDN); break;
        case 0x52: keyboard_push_char((char)KEY_INSERT); break;
        case 0x1C: keyboard_push_char('\n'); break;   /* keypad Enter */
        default: break;
        }
        return;
    }

    switch (code) {
    case SC_LSHIFT: shift_l = !release; return;
    case SC_RSHIFT: shift_r = !release; return;
    case SC_LCTRL:  ctrl = !release; return;
    case SC_CAPS:   if (!release) caps = !caps; return;
    default: break;
    }
    if (release)
        return;
    if (code >= 0x3B && code <= 0x44) {          /* F1..F10 */
        keyboard_push_char((char)(KEY_F1 + code - 0x3B));
        return;
    }
    if (code == 0x57 || code == 0x58) {          /* F11, F12 */
        keyboard_push_char((char)(KEY_F1 + 10 + code - 0x57));
        return;
    }
    if (code >= sizeof(normal))
        return;

    bool shift = shift_l || shift_r;
    char c = shift ? shifted[code] : normal[code];
    if (c >= 'a' && c <= 'z' && caps)
        c = (char)(c - 'a' + 'A');
    else if (c >= 'A' && c <= 'Z' && caps)
        c = (char)(c - 'A' + 'a');
    if (!c)
        return;
    if (ctrl)
        return;                      /* Ctrl shortcuts: later phases */
    keyboard_push_char(c);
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
