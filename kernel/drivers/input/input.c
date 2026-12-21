/* NovaOS — shared keyboard buffer and mouse state. */
#include <nova/framebuffer.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/mouse.h>
#include <nova/spinlock.h>

#define BUF_SIZE 256

static char buf[BUF_SIZE];
static unsigned head, tail;
static spinlock_t kbd_lock = SPINLOCK_INIT;

void keyboard_push_char(char c)
{
    uint64_t f = spin_lock_irqsave(&kbd_lock);
    unsigned next = (head + 1) % BUF_SIZE;
    if (next != tail) {              /* drop when full */
        buf[head] = c;
        head = next;
    }
    spin_unlock_irqrestore(&kbd_lock, f);
}

bool keyboard_getchar(char *out)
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

static struct mouse_state mouse;
static spinlock_t mouse_lock = SPINLOCK_INIT;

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
    spin_unlock_irqrestore(&mouse_lock, f);

    klog("mouse", "dx=%d dy=%d -> (%d, %d) buttons=%#x%s", dx, dy, snap.x,
         snap.y, buttons, changed ? " (changed)" : "");
}

void mouse_get(struct mouse_state *out)
{
    uint64_t f = spin_lock_irqsave(&mouse_lock);
    *out = mouse;
    spin_unlock_irqrestore(&mouse_lock, f);
}
