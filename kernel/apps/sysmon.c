/* NovaOS — System Monitor window: CPUs, memory, timers, devices; refreshed
 * once per second. */
#include <nova/apps.h>
#include <nova/blockdev.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/pci.h>
#include <nova/pmm.h>
#include <nova/smp.h>
#include <nova/timer.h>
#include <nova/usb.h>

#define W 400
#define H 300
#define BG RGB(18, 22, 36)

static struct window *win;
static uint64_t prev_ticks[SMP_MAX_CPUS];

static void line(int32_t *y, uint32_t color, const char *text)
{
    gfx_text(&win->content, 14, *y, text, color, 1);
    *y += 20;
}

static void bar(int32_t y, uint64_t used, uint64_t total)
{
    struct rect r = rect_make(14, y, W - 28, 12);
    gfx_fill(&win->content, r, RGB(40, 46, 64));
    int32_t filled = total ? (int32_t)((uint64_t)r.w * used / total) : 0;
    gfx_fill(&win->content, rect_make(r.x, r.y, filled, r.h), RGB(94, 200, 255));
}

static void redraw(struct window *w)
{
    (void)w;
    char buf[96];
    struct surface *s = &win->content;
    gfx_fill(s, rect_make(0, 0, s->w, s->h), BG);
    int32_t y = 12;

    uint64_t sec = timer_uptime_ms() / 1000;
    snprintf(buf, sizeof(buf), "Uptime  %02lu:%02lu:%02lu    Timer: %s %u Hz",
             sec / 3600, (sec / 60) % 60, sec % 60, timer_source(), timer_frequency());
    line(&y, RGB(236, 240, 248), buf);
    y += 6;

    snprintf(buf, sizeof(buf), "CPUs: %u online", smp_online_count());
    line(&y, RGB(94, 200, 255), buf);
    for (uint32_t i = 0; i < smp_cpu_count() && i < 8; i++) {
        struct cpu *c = smp_cpu(i);
        uint64_t rate = c->local_ticks - prev_ticks[i];
        prev_ticks[i] = c->local_ticks;
        snprintf(buf, sizeof(buf), "  CPU %u  APIC %u  %s  %lu ticks/s", i,
                 c->lapic_id, c->online ? "online " : "offline", rate);
        line(&y, RGB(190, 196, 212), buf);
    }
    y += 6;

    uint64_t total = pmm_total_pages() * PAGE_SIZE, free = pmm_free_count() * PAGE_SIZE;
    snprintf(buf, sizeof(buf), "Memory: %lu MiB used of %lu MiB",
             (total - free) >> 20, total >> 20);
    line(&y, RGB(94, 200, 255), buf);
    bar(y, total - free, total);
    y += 20;
    struct heap_stats hs;
    heap_get_stats(&hs);
    snprintf(buf, sizeof(buf), "  kernel heap: %zu KiB mapped, %zu KiB used",
             hs.mapped_bytes >> 10, hs.used_bytes >> 10);
    line(&y, RGB(190, 196, 212), buf);
    y += 6;

    struct usb_info ui;
    usb_get_info(&ui);
    snprintf(buf, sizeof(buf), "Devices: %zu PCI, %zu disk(s), %u USB",
             pci_device_count(), blockdev_count(), ui.devices);
    line(&y, RGB(94, 200, 255), buf);

    wm_damage_content(win, rect_make(0, 0, s->w, s->h));
}

static void on_close(struct window *w)
{
    (void)w;
    win = NULL;
}

struct window *app_sysmon_open(void)
{
    if (win) {
        wm_focus(win);
        return win;
    }
    win = wm_create("System Monitor", 800, 60, W, H);
    if (!win)
        return NULL;
    win->on_tick = redraw;
    win->on_close = on_close;
    for (uint32_t i = 0; i < smp_cpu_count() && i < SMP_MAX_CPUS; i++)
        prev_ticks[i] = smp_cpu(i)->local_ticks;
    redraw(win);
    return win;
}
