/* NovaOS — desktop: compositor and window manager.
 *
 * Windows are kernel-side objects for now (userspace arrives in Phase 5).
 * Each has its own content surface; the compositor combines background,
 * windows (with decorations and shadows), taskbar, start menu and the mouse
 * cursor into the back buffer, redrawing only damaged rectangles.
 */
#ifndef NOVA_WM_H
#define NOVA_WM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <nova/compiler.h>
#include <nova/gfx.h>

#define WM_TITLE_H    26
#define WM_BORDER     1
#define WM_SHADOW     6
#define WM_TASKBAR_H  36

#define WM_MOUSE_MOVE 0
#define WM_MOUSE_DOWN 1
#define WM_MOUSE_UP   2

struct window {
    uint32_t id;
    char title[40];
    struct rect frame;                /* outer frame, screen coordinates */
    struct surface content;           /* client area pixels */
    bool minimized;
    /* key: a character or KEY_* code | KEYMOD_* bits (see keyboard.h) */
    void (*on_key)(struct window *w, uint16_t key);
    void (*on_tick)(struct window *w);    /* about once per second */
    void (*on_close)(struct window *w);
    /* Mouse inside the client area (x, y relative to it). */
    void (*on_mouse)(struct window *w, int32_t x, int32_t y, uint32_t buttons, int type);
    void *data;
    struct window *next;              /* z-order, bottom to top */
    struct window *task_next;         /* taskbar order (creation order) */
};

/* Sets up the back buffer, compositor and window manager. */
bool desktop_init(void);
/* Main loop: input, timers, rendering. Never returns. */
NOVA_NORETURN void desktop_run(void);

/* Window management */
struct window *wm_create(const char *title, int32_t x, int32_t y,
                         int32_t content_w, int32_t content_h);
void wm_close(struct window *w);
void wm_focus(struct window *w);
struct window *wm_focused(void);
struct window *wm_find(const char *title);
struct rect wm_content_rect(const struct window *w);   /* screen coords */
/* Marks part of the content (content coordinates) for redraw. */
void wm_damage_content(struct window *w, struct rect r);

/* Compositor (used by wm.c) */
void compositor_init(struct surface *back);
void compositor_damage(struct rect r);
void compositor_render(void);
void compositor_set_cursor(int32_t x, int32_t y);

/* Drawing hooks implemented by wm.c, called by the compositor. */
void wm_draw_windows(struct surface *s);
void wm_draw_overlay(struct surface *s);   /* taskbar + start menu */

#endif
