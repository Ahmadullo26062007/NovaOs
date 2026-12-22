/* NovaOS — Terminal window: the kernel shell rendered into a window.
 *
 * The console is pointed at the window's content surface; every glyph the
 * console draws reports damage, which the compositor turns into a redraw.
 * Only one terminal exists because the console is a single global stream.
 */
#include <nova/apps.h>
#include <nova/console.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/shell.h>
#include <nova/string.h>
#include <nova/version.h>

static struct window *term;
static struct console_target target;

static void t_fill(void *ctx, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                   uint32_t rgb)
{
    struct window *win = ctx;
    gfx_fill(&win->content, rect_make((int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h), rgb);
}

static void t_move(void *ctx, uint32_t dst_y, uint32_t src_y, uint32_t h)
{
    struct window *win = ctx;
    struct surface *s = &win->content;
    memmove(s->px + (size_t)dst_y * (size_t)s->stride,
            s->px + (size_t)src_y * (size_t)s->stride,
            (size_t)h * (size_t)s->stride * 4);
}

static void t_damage(void *ctx, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    wm_damage_content(ctx, rect_make((int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h));
}

/* Output while no terminal is open goes nowhere (instead of over the desktop). */
static void null_fill(void *c, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t v)
{
    (void)c; (void)x; (void)y; (void)w; (void)h; (void)v;
}

static void null_move(void *c, uint32_t d, uint32_t s, uint32_t h)
{
    (void)c; (void)d; (void)s; (void)h;
}

static struct console_target null_target = {
    .width = 640, .height = 480, .margin = 8, .fill = null_fill, .move_rows = null_move,
};

static void on_key(struct window *w, uint16_t key)
{
    (void)w;
    if (!(key & (KEYMOD_CTRL | KEYMOD_ALT)))     /* no shell shortcuts yet */
        shell_input((char)(key & 0xFF));
}

static void on_close(struct window *w)
{
    (void)w;
    console_set_target(&null_target);
    term = NULL;
}

struct window *app_terminal_open(void)
{
    if (term) {
        wm_focus(term);
        return term;
    }
    term = wm_create("Terminal", 40, 40, 720, 440);
    if (!term)
        return NULL;
    term->on_key = on_key;
    term->on_close = on_close;

    target = (struct console_target){
        .width = (uint32_t)term->content.w, .height = (uint32_t)term->content.h,
        .margin = 8, .ctx = term,
        .fill = t_fill, .move_rows = t_move, .damage = t_damage,
    };
    console_set_target(&target);
    console_set_color(CONSOLE_FG, CONSOLE_BG);
    console_clear();

    console_set_color(CONSOLE_ACCENT, CONSOLE_BG);
    console_set_scale(2);
    console_write_centered("NOVA OS");
    console_set_scale(1);
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write_centered("Version " NOVA_VERSION_STRING);
    console_set_color(CONSOLE_OK, CONSOLE_BG);
    console_write_centered("Kernel initialized successfully.");
    console_set_color(CONSOLE_FG, CONSOLE_BG);
    console_write_centered("Welcome to NovaOS!");
    console_set_color(CONSOLE_DIM, CONSOLE_BG);
    console_write_centered("Type 'help' and press Enter.");
    console_write("\n");
    shell_start();
    return term;
}
