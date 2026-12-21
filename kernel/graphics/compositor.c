/* NovaOS — compositor.
 *
 * Keeps a small list of damaged screen rectangles. compositor_render()
 * redraws each one bottom-up into the back buffer (background, windows,
 * taskbar/menu, cursor) with the surface clip set to that rectangle, and
 * flushes only those rectangles to the framebuffer.
 */
#include <arch/x86_64/cpu.h>
#include <nova/display.h>
#include <nova/kprintf.h>
#include <nova/version.h>
#include <nova/spinlock.h>
#include <nova/wm.h>

#define MAX_DAMAGE 32

static struct surface *back;
static struct surface background;
static struct rect damage[MAX_DAMAGE];
static int damage_count;
static spinlock_t damage_lock = SPINLOCK_INIT;   /* console output on any CPU */
static int32_t cursor_x, cursor_y;
static uint64_t frames;

/* ---- cursor: 12x19 arrow, 'X' = outline, '.' = fill ---- */
static const char *const cursor_shape[] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X......XXXXX",
    "X...X..X    ",
    "X..XX..X    ",
    "X.X  X..X   ",
    "XX   X..X   ",
    "X     X..X  ",
    "      X..X  ",
    "       XX   ",
};
#define CURSOR_W 12
#define CURSOR_H 19

static struct rect cursor_rect(void)
{
    return rect_make(cursor_x, cursor_y, CURSOR_W, CURSOR_H);
}

static void draw_cursor(struct surface *s)
{
    for (int y = 0; y < CURSOR_H; y++)
        for (int x = 0; x < CURSOR_W; x++) {
            char c = cursor_shape[y][x];
            if (c == 'X')
                gfx_fill(s, rect_make(cursor_x + x, cursor_y + y, 1, 1), RGB(10, 10, 16));
            else if (c == '.')
                gfx_fill(s, rect_make(cursor_x + x, cursor_y + y, 1, 1), RGB(255, 255, 255));
        }
}

/* ---- background, rendered once ---- */
static void render_background(void)
{
    struct rect all = rect_make(0, 0, background.w, background.h);
    gfx_gradient_v(&background, all, RGB(14, 22, 44), RGB(52, 30, 78));

    /* Watermark in the bottom-right corner, where windows rarely are. */
    const char *mark = "NovaOS";
    int32_t sc = 4;
    int32_t tw = gfx_text_width(mark, sc), th = gfx_font_height(sc);
    int32_t mx = background.w - tw - 40, my = background.h - WM_TASKBAR_H - th - 48;
    gfx_text(&background, mx, my, mark, RGB(62, 66, 112), sc);
    const char *ver = "Version " NOVA_VERSION_STRING;
    gfx_text(&background, mx + tw - gfx_text_width(ver, 1), my + th + 6, ver,
             RGB(86, 90, 136), 1);
}

void compositor_init(struct surface *b)
{
    back = b;
    if (!surface_alloc(&background, back->w, back->h)) {
        klog("comp", "no memory for the background; using a flat colour");
        background.px = NULL;
    } else {
        render_background();
    }
    cursor_x = back->w / 2;
    cursor_y = back->h / 2;
    compositor_damage(rect_make(0, 0, back->w, back->h));
}

static void damage_locked(struct rect r);

/* May be called from any thread (e.g. console output of a process), so the
 * list is updated with interrupts off (scheduling is single-CPU). */
void compositor_damage(struct rect r)
{
    if (!back)
        return;
    r = rect_intersect(r, rect_make(0, 0, back->w, back->h));
    if (rect_empty(r))
        return;
    uint64_t f = spin_lock_irqsave(&damage_lock);
    damage_locked(r);
    spin_unlock_irqrestore(&damage_lock, f);
}

static void damage_locked(struct rect r)
{
    for (int i = 0; i < damage_count; i++) {
        if (rect_overlaps(damage[i], r)) {
            damage[i] = rect_union(damage[i], r);
            return;
        }
    }
    if (damage_count < MAX_DAMAGE) {
        damage[damage_count++] = r;
        return;
    }
    /* Too fragmented: collapse everything into one rectangle. */
    struct rect u = r;
    for (int i = 0; i < damage_count; i++)
        u = rect_union(u, damage[i]);
    damage[0] = u;
    damage_count = 1;
}

void compositor_set_cursor(int32_t x, int32_t y)
{
    if (x == cursor_x && y == cursor_y)
        return;
    compositor_damage(cursor_rect());
    cursor_x = x;
    cursor_y = y;
    compositor_damage(cursor_rect());
}

void compositor_render(void)
{
    if (!back || damage_count == 0)
        return;
    /* Copy the list: drawing must not see rectangles added meanwhile. */
    struct rect list[MAX_DAMAGE];
    uint64_t f = spin_lock_irqsave(&damage_lock);
    int n = damage_count;
    for (int i = 0; i < n; i++)
        list[i] = damage[i];
    damage_count = 0;
    spin_unlock_irqrestore(&damage_lock, f);

    for (int i = 0; i < n; i++) {
        struct rect r = list[i];
        back->clip = r;
        if (background.px)
            gfx_blit(back, r.x, r.y, &background, r);
        else
            gfx_fill(back, r, RGB(20, 26, 48));
        wm_draw_windows(back);
        wm_draw_overlay(back);
        if (rect_overlaps(r, cursor_rect()))
            draw_cursor(back);
        surface_reset_clip(back);
        display_flush(r);
    }
    if (++frames == 1)
        klog("comp", "first frame rendered");
}
