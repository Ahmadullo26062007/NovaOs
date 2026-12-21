/* NovaOS — window manager: windows, decorations, input, taskbar, start menu.
 *
 * Mouse: left click focuses and raises a window; dragging the title bar
 * moves it; the title bar buttons minimise or close. The taskbar shows one
 * button per window (click: restore/focus, or minimise if already focused)
 * and the clock; the "Nova" button opens the start menu.
 * Keyboard input goes to the focused window.
 */
#include <arch/x86_64/cpu.h>
#include <nova/apps.h>
#include <nova/display.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/mouse.h>
#include <nova/power.h>
#include <nova/sched.h>
#include <nova/smp.h>
#include <nova/string.h>
#include <nova/timer.h>
#include <nova/usb.h>
#include <nova/uwin.h>
#include <nova/process.h>
#include <nova/wm.h>

/* ---- palette ---- */
#define C_ACCENT       RGB(94, 200, 255)
#define C_TITLE_TOP    RGB(42, 64, 108)
#define C_TITLE_BOT    RGB(28, 42, 76)
#define C_TITLE_IN_TOP RGB(52, 56, 68)
#define C_TITLE_IN_BOT RGB(40, 43, 53)
#define C_BORDER       RGB(70, 80, 108)
#define C_TEXT         RGB(236, 240, 248)
#define C_TEXT_DIM     RGB(150, 158, 178)
#define C_CLOSE        RGB(214, 66, 78)
#define C_BUTTON       RGB(70, 76, 92)
#define C_TASKBAR_TOP  RGB(24, 28, 42)
#define C_TASKBAR_BOT  RGB(12, 14, 22)

#define BTN 18

static struct surface *screen;
static struct window *bottom;            /* z-order list head */
static struct window *tasks;             /* taskbar list, creation order */
static struct window *focused;
static uint32_t next_id = 1;

/* drag state */
static struct window *dragging;
static int32_t drag_dx, drag_dy;
static uint32_t last_buttons;
static int32_t mouse_x, mouse_y;

/* start menu */
static bool menu_open;
static int menu_hover = -1;
static const char *const menu_items[] = {
    "Terminal", "System Monitor", "Snake", "Mandelbrot", "About NovaOS",
    "Reboot", "Shut down",
};
#define MENU_COUNT ((int)(sizeof(menu_items) / sizeof(menu_items[0])))
#define MENU_ITEM_H 28
#define MENU_W 210

/* ------------------------------------------------------------ geometry */

static struct rect outer(const struct window *w)
{
    return rect_make(w->frame.x, w->frame.y, w->frame.w + WM_SHADOW,
                     w->frame.h + WM_SHADOW);
}

struct rect wm_content_rect(const struct window *w)
{
    return rect_make(w->frame.x + WM_BORDER, w->frame.y + WM_BORDER + WM_TITLE_H,
                     w->content.w, w->content.h);
}

static struct rect title_rect(const struct window *w)
{
    return rect_make(w->frame.x, w->frame.y, w->frame.w, WM_TITLE_H + WM_BORDER);
}

static struct rect close_btn(const struct window *w)
{
    return rect_make(w->frame.x + w->frame.w - BTN - 6, w->frame.y + 4, BTN, BTN);
}

static struct rect min_btn(const struct window *w)
{
    return rect_make(w->frame.x + w->frame.w - 2 * BTN - 12, w->frame.y + 4, BTN, BTN);
}

static struct rect taskbar_rect(void)
{
    return rect_make(0, screen->h - WM_TASKBAR_H, screen->w, WM_TASKBAR_H);
}

static struct rect start_btn(void)
{
    return rect_make(6, screen->h - WM_TASKBAR_H + 4, 84, WM_TASKBAR_H - 8);
}

static struct rect menu_rect(void)
{
    int32_t h = MENU_COUNT * MENU_ITEM_H + 8;
    return rect_make(6, screen->h - WM_TASKBAR_H - h - 4, MENU_W, h);
}

static struct rect menu_item_rect(int i)
{
    struct rect m = menu_rect();
    return rect_make(m.x + 4, m.y + 4 + i * MENU_ITEM_H, m.w - 8, MENU_ITEM_H);
}

static int window_count(void)
{
    int n = 0;
    for (struct window *w = bottom; w; w = w->next)
        n++;
    return n;
}

static int32_t task_button_width(void)
{
    int n = window_count();
    int32_t avail = screen->w - 100 - 190;
    int32_t wdt = n ? avail / n : 170;
    return wdt > 170 ? 170 : wdt;
}

static struct rect task_btn(int index)
{
    int32_t wdt = task_button_width();
    return rect_make(100 + index * wdt, screen->h - WM_TASKBAR_H + 4, wdt - 6,
                     WM_TASKBAR_H - 8);
}

static struct rect clock_rect(void)
{
    return rect_make(screen->w - 190, screen->h - WM_TASKBAR_H, 190, WM_TASKBAR_H);
}

/* ------------------------------------------------------------ z-order */

static void unlink(struct window *w)
{
    struct window **pp = &bottom;
    while (*pp && *pp != w)
        pp = &(*pp)->next;
    if (*pp)
        *pp = w->next;
    w->next = NULL;
}

static void push_top(struct window *w)
{
    struct window **pp = &bottom;
    while (*pp)
        pp = &(*pp)->next;
    *pp = w;
    w->next = NULL;
}

static struct window *topmost_visible(void)
{
    struct window *top = NULL;
    for (struct window *w = bottom; w; w = w->next)
        if (!w->minimized)
            top = w;
    return top;
}

static void task_append(struct window *w)
{
    struct window **pp = &tasks;
    while (*pp)
        pp = &(*pp)->task_next;
    *pp = w;
    w->task_next = NULL;
}

static void task_remove(struct window *w)
{
    struct window **pp = &tasks;
    while (*pp && *pp != w)
        pp = &(*pp)->task_next;
    if (*pp)
        *pp = w->task_next;
}

static void set_focus(struct window *w)
{
    if (focused == w)
        return;
    if (focused)
        compositor_damage(title_rect(focused));
    focused = w;
    if (w) {
        compositor_damage(title_rect(w));
        klog("wm", "focus '%s'", w->title);
    }
    compositor_damage(taskbar_rect());
}

/* ------------------------------------------------------------ public API */

struct window *wm_create(const char *title, int32_t x, int32_t y,
                         int32_t cw, int32_t ch)
{
    struct window *w = kcalloc(1, sizeof(*w));
    if (!w)
        return NULL;
    if (!surface_alloc(&w->content, cw, ch)) {
        kfree(w);
        return NULL;
    }
    gfx_fill(&w->content, rect_make(0, 0, cw, ch), RGB(16, 20, 32));
    w->id = next_id++;
    snprintf(w->title, sizeof(w->title), "%s", title);
    w->frame = rect_make(x, y, cw + 2 * WM_BORDER, ch + WM_TITLE_H + 2 * WM_BORDER);
    push_top(w);
    task_append(w);
    set_focus(w);
    compositor_damage(outer(w));
    compositor_damage(taskbar_rect());
    klog("wm", "created '%s' at (%d, %d), %dx%d", w->title, x, y, cw, ch);
    return w;
}

void wm_close(struct window *w)
{
    klog("wm", "closed '%s'", w->title);
    if (w->on_close)
        w->on_close(w);
    if (dragging == w)
        dragging = NULL;
    compositor_damage(outer(w));
    compositor_damage(taskbar_rect());
    unlink(w);
    task_remove(w);
    if (focused == w) {
        focused = NULL;
        set_focus(topmost_visible());
    }
    surface_free(&w->content);
    kfree(w);
}

void wm_focus(struct window *w)
{
    if (w->minimized) {
        w->minimized = false;
        klog("wm", "restored '%s'", w->title);
    }
    unlink(w);
    push_top(w);
    compositor_damage(outer(w));
    set_focus(w);
}

struct window *wm_focused(void) { return focused; }

struct window *wm_find(const char *title)
{
    for (struct window *w = bottom; w; w = w->next)
        if (!strcmp(w->title, title))
            return w;
    return NULL;
}

void wm_damage_content(struct window *w, struct rect r)
{
    if (w->minimized)
        return;
    struct rect c = wm_content_rect(w);
    r = rect_intersect(rect_make(c.x + r.x, c.y + r.y, r.w, r.h), c);
    compositor_damage(r);
}

static void minimize(struct window *w)
{
    w->minimized = true;
    compositor_damage(outer(w));
    klog("wm", "minimized '%s'", w->title);
    if (focused == w) {
        focused = NULL;
        set_focus(topmost_visible());
    }
    compositor_damage(taskbar_rect());
}

/* ------------------------------------------------------------ drawing */

static void draw_button(struct surface *s, struct rect r, uint32_t bg, char glyph)
{
    gfx_fill(s, r, bg);
    char str[2] = { glyph, 0 };
    gfx_text(s, r.x + (r.w - 8) / 2, r.y + (r.h - 16) / 2, str, C_TEXT, 1);
}

static void draw_window(struct surface *s, struct window *w)
{
    bool active = w == focused;
    struct rect f = w->frame;

    gfx_fill_blend(s, rect_make(f.x + WM_SHADOW, f.y + WM_SHADOW, f.w, f.h),
                   ARGB(90, 0, 0, 0));
    gfx_frame(s, f, active ? C_ACCENT : C_BORDER);
    gfx_gradient_v(s, rect_make(f.x + 1, f.y + 1, f.w - 2, WM_TITLE_H),
                   active ? C_TITLE_TOP : C_TITLE_IN_TOP,
                   active ? C_TITLE_BOT : C_TITLE_IN_BOT);
    gfx_text(s, f.x + 10, f.y + 1 + (WM_TITLE_H - 16) / 2, w->title,
             active ? C_TEXT : C_TEXT_DIM, 1);
    draw_button(s, min_btn(w), C_BUTTON, '_');
    draw_button(s, close_btn(w), active ? C_CLOSE : C_BUTTON, 'x');

    struct rect c = wm_content_rect(w);
    gfx_blit(s, c.x, c.y, &w->content, rect_make(0, 0, c.w, c.h));
}

void wm_draw_windows(struct surface *s)
{
    for (struct window *w = bottom; w; w = w->next)
        if (!w->minimized && rect_overlaps(s->clip, outer(w)))
            draw_window(s, w);
}

static void draw_taskbar(struct surface *s)
{
    struct rect tb = taskbar_rect();
    gfx_gradient_v(s, tb, C_TASKBAR_TOP, C_TASKBAR_BOT);
    gfx_fill(s, rect_make(tb.x, tb.y, tb.w, 1), C_BORDER);

    struct rect sb = start_btn();
    gfx_gradient_v(s, sb, menu_open ? RGB(60, 150, 210) : RGB(48, 120, 190),
                   RGB(30, 80, 140));
    gfx_text(s, sb.x + (sb.w - gfx_text_width("Nova", 1)) / 2,
             sb.y + (sb.h - 16) / 2, "Nova", C_TEXT, 1);

    int i = 0;
    for (struct window *w = tasks; w; w = w->task_next, i++) {
        struct rect b = task_btn(i);
        bool active = w == focused;
        gfx_fill(s, b, active ? RGB(52, 64, 96) : RGB(34, 38, 54));
        if (active)
            gfx_fill(s, rect_make(b.x, b.y + b.h - 2, b.w, 2), C_ACCENT);
        char label[24];
        int max_chars = (b.w - 16) / 8;
        if (max_chars > (int)sizeof(label) - 1)
            max_chars = (int)sizeof(label) - 1;
        snprintf(label, (size_t)max_chars + 1, "%s", w->title);
        gfx_text(s, b.x + 8, b.y + (b.h - 16) / 2, label,
                 w->minimized ? C_TEXT_DIM : C_TEXT, 1);
    }

    char clock[48];
    uint64_t sec = timer_uptime_ms() / 1000;
    snprintf(clock, sizeof(clock), "%u CPU  up %02lu:%02lu:%02lu",
             smp_online_count(), sec / 3600, (sec / 60) % 60, sec % 60);
    struct rect cr = clock_rect();
    gfx_text(s, cr.x + cr.w - 12 - gfx_text_width(clock, 1),
             cr.y + (cr.h - 16) / 2, clock, C_TEXT_DIM, 1);
}

static void draw_menu(struct surface *s)
{
    struct rect m = menu_rect();
    gfx_fill_blend(s, rect_make(m.x + 4, m.y + 4, m.w, m.h), ARGB(90, 0, 0, 0));
    gfx_fill(s, m, RGB(26, 30, 46));
    gfx_frame(s, m, C_BORDER);
    for (int i = 0; i < MENU_COUNT; i++) {
        struct rect r = menu_item_rect(i);
        if (i == menu_hover)
            gfx_fill(s, r, RGB(48, 92, 150));
        gfx_text(s, r.x + 12, r.y + (r.h - 16) / 2, menu_items[i], C_TEXT, 1);
    }
}

void wm_draw_overlay(struct surface *s)
{
    if (rect_overlaps(s->clip, taskbar_rect()))
        draw_taskbar(s);
    if (menu_open) {
        struct rect m = menu_rect();
        if (rect_overlaps(s->clip, rect_make(m.x, m.y, m.w + 4, m.h + 4)))
            draw_menu(s);
    }
}

/* ------------------------------------------------------------ input */

static void set_menu(bool open)
{
    if (menu_open == open)
        return;
    menu_open = open;
    menu_hover = -1;
    struct rect m = menu_rect();
    compositor_damage(rect_make(m.x, m.y, m.w + 4, m.h + 4));
    compositor_damage(start_btn());
}

static void menu_activate(int item)
{
    set_menu(false);
    klog("menu", "'%s'", menu_items[item]);
    switch (item) {
    case 0: app_terminal_open(); break;
    case 1: app_sysmon_open(); break;
    case 2: process_spawn("snake"); break;
    case 3: process_spawn("mandel"); break;
    case 4: app_about_open(); break;
    case 5: power_reboot();
    case 6: power_shutdown();
    default: break;
    }
}

static struct window *window_at(int32_t x, int32_t y)
{
    struct window *hit = NULL;
    for (struct window *w = bottom; w; w = w->next)
        if (!w->minimized && rect_contains(w->frame, x, y))
            hit = w;
    return hit;
}

static void left_press(int32_t x, int32_t y)
{
    if (menu_open) {
        for (int i = 0; i < MENU_COUNT; i++)
            if (rect_contains(menu_item_rect(i), x, y)) {
                menu_activate(i);
                return;
            }
        if (!rect_contains(start_btn(), x, y)) {
            set_menu(false);
            return;
        }
    }

    if (rect_contains(taskbar_rect(), x, y)) {
        if (rect_contains(start_btn(), x, y)) {
            set_menu(!menu_open);
            return;
        }
        int i = 0;
        for (struct window *w = tasks; w; w = w->task_next, i++) {
            if (rect_contains(task_btn(i), x, y)) {
                if (w == focused && !w->minimized)
                    minimize(w);
                else
                    wm_focus(w);
                return;
            }
        }
        return;
    }

    struct window *w = window_at(x, y);
    if (!w)
        return;
    if (w != focused || w->next)
        wm_focus(w);
    if (rect_contains(close_btn(w), x, y)) {
        wm_close(w);
    } else if (rect_contains(min_btn(w), x, y)) {
        minimize(w);
    } else if (rect_contains(title_rect(w), x, y)) {
        dragging = w;
        drag_dx = x - w->frame.x;
        drag_dy = y - w->frame.y;
    }
}

static void handle_mouse(const struct mouse_event *ev)
{
    int32_t dx = ev->x - mouse_x, dy = ev->y - mouse_y;
    mouse_x = ev->x;
    mouse_y = ev->y;
    compositor_set_cursor(mouse_x, mouse_y);

    if (dragging && (dx || dy)) {
        struct window *w = dragging;
        compositor_damage(outer(w));
        w->frame.x = mouse_x - drag_dx;
        w->frame.y = mouse_y - drag_dy;
        /* Keep the title bar reachable. */
        if (w->frame.y < 0)
            w->frame.y = 0;
        if (w->frame.y > screen->h - WM_TASKBAR_H - WM_TITLE_H)
            w->frame.y = screen->h - WM_TASKBAR_H - WM_TITLE_H;
        compositor_damage(outer(w));
    }

    if (menu_open) {
        int hover = -1;
        for (int i = 0; i < MENU_COUNT; i++)
            if (rect_contains(menu_item_rect(i), mouse_x, mouse_y))
                hover = i;
        if (hover != menu_hover) {
            if (menu_hover >= 0)
                compositor_damage(menu_item_rect(menu_hover));
            if (hover >= 0)
                compositor_damage(menu_item_rect(hover));
            menu_hover = hover;
        }
    }

    bool was = last_buttons & MOUSE_LEFT, is = ev->buttons & MOUSE_LEFT;
    last_buttons = ev->buttons;
    if (is && !was) {
        left_press(mouse_x, mouse_y);
    } else if (!is && was && dragging) {
        klog("wm", "moved '%s' to (%d, %d)", dragging->title, dragging->frame.x,
             dragging->frame.y);
        dragging = NULL;
    }

    /* Client-area mouse events for the focused window. */
    struct window *f = focused;
    if (f && f->on_mouse && !dragging && !f->minimized) {
        struct rect c = wm_content_rect(f);
        if (rect_contains(c, mouse_x, mouse_y)) {
            int type = (is && !was) ? WM_MOUSE_DOWN : (!is && was) ? WM_MOUSE_UP :
                       WM_MOUSE_MOVE;
            if (type != WM_MOUSE_MOVE || dx || dy)
                f->on_mouse(f, mouse_x - c.x, mouse_y - c.y, ev->buttons, type);
        }
    }
}

/* ------------------------------------------------------------ main loop */

bool desktop_init(void)
{
    if (!display_init())
        return false;
    screen = display_back_buffer();
    compositor_init(screen);
    mouse_set_position(screen->w / 2, screen->h / 2);
    mouse_x = screen->w / 2;
    mouse_y = screen->h / 2;
    uwin_set_desktop_running();
    klog("wm", "desktop %dx%d ready", screen->w, screen->h);
    return true;
}

void desktop_run(void)
{
    uint64_t last_sec = timer_uptime_ms() / 1000;
    for (;;) {
        usb_poll();

        struct mouse_event ev;
        while (mouse_poll_event(&ev))
            handle_mouse(&ev);

        char c;
        while (keyboard_getchar(&c)) {
            if (focused && focused->on_key)
                focused->on_key(focused, c);
            else
                klog("wm", "key '%c' dropped: no focused window", c >= ' ' ? c : '?');
        }

        uint64_t sec = timer_uptime_ms() / 1000;
        if (sec != last_sec) {
            last_sec = sec;
            for (struct window *w = bottom; w; w = w->next)
                if (w->on_tick)
                    w->on_tick(w);
            compositor_damage(clock_rect());
        }

        uwin_service();         /* windows of user processes */
        compositor_render();
        sched_sleep_ms(1);      /* ~1 kHz input polling; idle otherwise */
    }
}
