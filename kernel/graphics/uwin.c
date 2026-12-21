/* NovaOS — user windows (see nova/uwin.h). */
#include <arch/x86_64/cpu.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/syscall.h>
#include <nova/timer.h>
#include <nova/uwin.h>
#include <nova/wm.h>
#include <nova/uaccess.h>

#define EVENT_RING 128

struct uwin {
    uint32_t handle;
    struct process *owner;
    int32_t w, h;
    char title[40];
    struct window *win;          /* touched by the desktop thread only */
    uint32_t *pending;           /* latest frame from the process */
    bool dirty;
    bool created, destroy, owner_gone, closed;
    struct nova_event ev[EVENT_RING];
    unsigned ev_head, ev_tail;
    struct uwin *next;
};

static struct uwin *wins;
static spinlock_t lock = SPINLOCK_INIT;
static uint32_t next_handle = 1;
static bool desktop_running;
static unsigned cascade;

void uwin_set_desktop_running(void)
{
    desktop_running = true;
}

/* Caller holds the lock. */
static void push_event(struct uwin *u, uint32_t type, int32_t x, int32_t y, uint32_t data)
{
    unsigned next = (u->ev_head + 1) % EVENT_RING;
    if (next == u->ev_tail)
        return;                                  /* full: drop */
    u->ev[u->ev_head] = (struct nova_event){ type, x, y, data };
    u->ev_head = next;
}

static struct uwin *find(struct process *p, uint32_t handle)
{
    for (struct uwin *u = wins; u; u = u->next)
        if (u->handle == handle && u->owner == p && !u->owner_gone)
            return u;
    return NULL;
}

/* ------------------------------------------------------------ syscalls */

int64_t uwin_create(struct process *p, int32_t w, int32_t h, const char *title)
{
    if (!desktop_running)
        return -E_NODEV;
    if (w < 16 || h < 16 || w > UWIN_MAX_W || h > UWIN_MAX_H)
        return -E_INVAL;
    struct uwin *u = kcalloc(1, sizeof(*u));
    uint32_t *px = kmalloc((size_t)w * (size_t)h * 4);
    if (!u || !px) {
        kfree(u);
        kfree(px);
        return -E_NOMEM;
    }
    memset(px, 0, (size_t)w * (size_t)h * 4);
    u->owner = p;
    u->w = w;
    u->h = h;
    u->pending = px;
    snprintf(u->title, sizeof(u->title), "%s", title);

    uint64_t f = spin_lock_irqsave(&lock);
    u->handle = next_handle++;
    u->next = wins;
    wins = u;
    spin_unlock_irqrestore(&lock, f);

    /* Wait for the desktop thread to create the window. */
    uint64_t until = timer_uptime_ms() + 2000;
    while (!__atomic_load_n(&u->created, __ATOMIC_ACQUIRE)) {
        if (timer_uptime_ms() > until) {
            u->destroy = true;
            return -E_NOMEM;
        }
        sched_sleep_ms(1);
    }
    return u->handle;
}

int64_t uwin_present(struct process *p, uint32_t handle, const uint32_t *pixels,
                     uint64_t count)
{
    uint64_t f = spin_lock_irqsave(&lock);
    struct uwin *u = find(p, handle);
    if (!u || u->closed) {
        spin_unlock_irqrestore(&lock, f);
        return -E_BADF;
    }
    if (count != (uint64_t)u->w * (uint64_t)u->h) {
        spin_unlock_irqrestore(&lock, f);
        return -E_INVAL;
    }
    /* Copy with the lock held so the desktop never reads half a frame.
     * user_copy is fault-safe (EFAULT instead of a kernel crash). */
    int64_t r = copy_from_user(u->pending, (uint64_t)pixels, (size_t)u->w * (size_t)u->h * 4);
    if (!r)
        u->dirty = true;
    spin_unlock_irqrestore(&lock, f);
    return r ? -E_FAULT : 0;
}

int64_t uwin_poll_event(struct process *p, uint32_t handle, struct nova_event *out)
{
    uint64_t f = spin_lock_irqsave(&lock);
    struct uwin *u = find(p, handle);
    int64_t r = -E_BADF;
    if (u) {
        r = 0;
        if (u->ev_tail != u->ev_head) {
            *out = u->ev[u->ev_tail];
            u->ev_tail = (u->ev_tail + 1) % EVENT_RING;
            r = 1;
        }
    }
    spin_unlock_irqrestore(&lock, f);
    return r;
}

int64_t uwin_destroy(struct process *p, uint32_t handle)
{
    uint64_t f = spin_lock_irqsave(&lock);
    struct uwin *u = find(p, handle);
    if (u)
        u->destroy = true;
    spin_unlock_irqrestore(&lock, f);
    return u ? 0 : -E_BADF;
}

void uwin_process_exit(struct process *p)
{
    uint64_t f = spin_lock_irqsave(&lock);
    for (struct uwin *u = wins; u; u = u->next)
        if (u->owner == p)
            u->owner_gone = true;
    spin_unlock_irqrestore(&lock, f);
}

/* ------------------------------------------------------------ desktop side */

static struct uwin *of(struct window *w) { return w->data; }

static void on_key(struct window *w, char c)
{
    uint64_t f = spin_lock_irqsave(&lock);
    push_event(of(w), EV_KEY, 0, 0, (uint8_t)c);
    spin_unlock_irqrestore(&lock, f);
}

static void on_mouse(struct window *w, int32_t x, int32_t y, uint32_t buttons, int type)
{
    uint32_t t = type == WM_MOUSE_DOWN ? EV_MOUSE_DOWN :
                 type == WM_MOUSE_UP ? EV_MOUSE_UP : EV_MOUSE_MOVE;
    uint64_t f = spin_lock_irqsave(&lock);
    push_event(of(w), t, x, y, buttons);
    spin_unlock_irqrestore(&lock, f);
}

/* The user pressed the close button: the window goes away now and the
 * process is told; a well-behaved program exits. */
static void on_close(struct window *w)
{
    uint64_t f = spin_lock_irqsave(&lock);
    struct uwin *u = of(w);
    u->win = NULL;
    u->closed = true;
    push_event(u, EV_CLOSE, 0, 0, 0);
    spin_unlock_irqrestore(&lock, f);
}

void uwin_service(void)
{
    struct uwin **pp = &wins;
    while (*pp) {
        struct uwin *u = *pp;
        uint64_t f = spin_lock_irqsave(&lock);
        bool gone = u->owner_gone || u->destroy;
        bool create = !u->created && !gone;
        spin_unlock_irqrestore(&lock, f);

        if (create) {
            unsigned k = cascade++ % 8;
            struct window *w = wm_create(u->title, 120 + 30 * (int32_t)k,
                                         80 + 30 * (int32_t)k, u->w, u->h);
            if (w) {
                w->data = u;
                w->on_key = on_key;
                w->on_mouse = on_mouse;
                w->on_close = on_close;
                u->win = w;
            } else {
                u->closed = true;
            }
            __atomic_store_n(&u->created, true, __ATOMIC_RELEASE);
        }

        if (gone) {
            if (u->win) {
                u->win->on_close = NULL;           /* no event: owner is gone */
                wm_close(u->win);
            }
            f = spin_lock_irqsave(&lock);
            *pp = u->next;
            spin_unlock_irqrestore(&lock, f);
            /* Nobody references u any more: the owner is dead, asked for
             * destruction, or gave up waiting in uwin_create. */
            kfree(u->pending);
            kfree(u);
            continue;
        }

        f = spin_lock_irqsave(&lock);
        if (u->dirty && u->win) {
            memcpy(u->win->content.px, u->pending, (size_t)u->w * (size_t)u->h * 4);
            u->dirty = false;
            spin_unlock_irqrestore(&lock, f);
            wm_damage_content(u->win, rect_make(0, 0, u->w, u->h));
        } else {
            spin_unlock_irqrestore(&lock, f);
        }
        pp = &u->next;
    }
}
