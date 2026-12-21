/* NovaOS — About window. */
#include <nova/apps.h>
#include <nova/version.h>

static struct window *win;

static void on_close(struct window *w)
{
    (void)w;
    win = NULL;
}

struct window *app_about_open(void)
{
    if (win) {
        wm_focus(win);
        return win;
    }
    win = wm_create("About NovaOS", 420, 200, 440, 250);
    if (!win)
        return NULL;
    win->on_close = on_close;
    struct surface *s = &win->content;
    gfx_gradient_v(s, rect_make(0, 0, s->w, s->h), RGB(22, 30, 54), RGB(36, 24, 60));
    gfx_text(s, 24, 20, "NovaOS", RGB(94, 200, 255), 3);
    gfx_text(s, 24, 74, "Version " NOVA_VERSION_STRING, RGB(236, 240, 248), 1);
    gfx_text(s, 24, 100, "An operating system written from scratch.", RGB(190, 196, 212), 1);
    gfx_text(s, 24, 120, "x86_64 kernel in C and NASM, booted by Limine.", RGB(190, 196, 212), 1);
    gfx_text(s, 24, 152, "Done: boot, core kernel, hardware, graphics", RGB(125, 220, 140), 1);
    gfx_text(s, 24, 172, "Next: userspace, apps and games, Win32", RGB(150, 158, 178), 1);
    gfx_text(s, 24, 210, "Drag the title bar to move this window.", RGB(110, 118, 140), 1);
    wm_damage_content(win, rect_make(0, 0, s->w, s->h));
    return win;
}
