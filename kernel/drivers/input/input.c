/* NovaOS — shared keyboard buffer and mouse state. */
#include <nova/framebuffer.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/mouse.h>
#include <nova/serial.h>
#include <nova/spinlock.h>
#include <stdbool.h>

#define BUF_SIZE 256

static uint16_t buf[BUF_SIZE];
static unsigned head, tail;
static spinlock_t kbd_lock = SPINLOCK_INIT;

static uint64_t n_scancodes, n_keys, n_dropped;

static void push(uint16_t key)
{
    uint64_t f = spin_lock_irqsave(&kbd_lock);
    unsigned next = (head + 1) % BUF_SIZE;
    bool full = next == tail;
    if (!full) {
        buf[head] = key;
        head = next;
        n_keys++;
    } else {
        n_dropped++;                 /* the consumer did not keep up */
    }
    spin_unlock_irqrestore(&kbd_lock, f);
    /* COM2: tools/qemu-test.sh types the next key once it sees this. */
    if (full)
        klog("kbd", "buffer full: key %#x dropped", key);
    else
        serial_event('k');
}

void keyboard_count_scancode(void)
{
    __atomic_add_fetch(&n_scancodes, 1, __ATOMIC_RELAXED);
}

void keyboard_get_stats(struct keyboard_stats *out)
{
    uint64_t f = spin_lock_irqsave(&kbd_lock);
    out->scancodes = __atomic_load_n(&n_scancodes, __ATOMIC_RELAXED);
    out->keys = n_keys;
    out->dropped = n_dropped;
    spin_unlock_irqrestore(&kbd_lock, f);
}

void keyboard_push_char(char c)
{
    push((uint8_t)c);
}

void keyboard_push_key(char plain, char typed, unsigned mods)
{
    uint8_t p = (uint8_t)plain, t = (uint8_t)typed;
    if (mods & (KEYMOD_CTRL | KEYMOD_ALT)) {
        if (p)
            push((uint16_t)(p | (mods & (KEYMOD_SHIFT | KEYMOD_CTRL | KEYMOD_ALT))));
    } else if (t) {
        push((uint16_t)(t | (mods & KEYMOD_SHIFT)));
    }
}

bool keyboard_getkey(uint16_t *out)
{
    uint64_t f = spin_lock_irqsave(&kbd_lock);
    bool ok = tail != head;
    if (ok) {
        *out = buf[tail];
        tail = (tail + 1) % BUF_SIZE;
    }
    spin_unlock_irqrestore(&kbd_lock, f);
    return ok;
}

bool keyboard_getchar(char *out)
{
    uint16_t k;
    while (keyboard_getkey(&k))
        if (!(k & (KEYMOD_CTRL | KEYMOD_ALT))) {
            *out = (char)(k & 0xFF);
            return true;
        }
    return false;
}

static struct mouse_state mouse;
static spinlock_t mouse_lock = SPINLOCK_INIT;

#define EVENT_RING 128
static struct mouse_event events[EVENT_RING];
static unsigned ev_head, ev_tail;

void mouse_set_position(int32_t x, int32_t y)
{
    uint64_t f = spin_lock_irqsave(&mouse_lock);
    mouse.x = x;
    mouse.y = y;
    spin_unlock_irqrestore(&mouse_lock, f);
}

bool mouse_poll_event(struct mouse_event *out)
{
    uint64_t f = spin_lock_irqsave(&mouse_lock);
    bool ok = ev_tail != ev_head;
    if (ok) {
        *out = events[ev_tail];
        ev_tail = (ev_tail + 1) % EVENT_RING;
    }
    spin_unlock_irqrestore(&mouse_lock, f);
    return ok;
}

void mouse_report(int32_t dx, int32_t dy, uint32_t buttons)
{
    uint64_t f = spin_lock_irqsave(&mouse_lock);
    int32_t w = (int32_t)fb_width(), h = (int32_t)fb_height();
    mouse.x += dx;
    mouse.y += dy;
    if (mouse.x < 0) mouse.x = 0;
    if (mouse.y < 0) mouse.y = 0;
    if (w && mouse.x >= w) mouse.x = w - 1;
    if (h && mouse.y >= h) mouse.y = h - 1;
    uint32_t changed = mouse.buttons ^ buttons;
    mouse.buttons = buttons;
    mouse.events++;
    struct mouse_state snap = mouse;
    unsigned next = (ev_head + 1) % EVENT_RING;
    if (next != ev_tail) {               /* drop when the consumer lags */
        events[ev_head] = (struct mouse_event){ snap.x, snap.y, buttons };
        ev_head = next;
    }
    spin_unlock_irqrestore(&mouse_lock, f);

    /* Logging every motion would make the UI crawl (115200 baud serial). */
    if (changed)
        klog("mouse", "(%d, %d) buttons=%#x", snap.x, snap.y, buttons);
}

void mouse_get(struct mouse_state *out)
{
    uint64_t f = spin_lock_irqsave(&mouse_lock);
    *out = mouse;
    spin_unlock_irqrestore(&mouse_lock, f);
}
