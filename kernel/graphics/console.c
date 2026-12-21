/* NovaOS — text console.
 *
 * Renders glyphs with integer scaling, colours, wrapping and scrolling
 * onto a "target": the raw framebuffer (boot log, panic screen) or a
 * graphics surface (the desktop's terminal window), which reports damaged
 * rectangles so the compositor can redraw them.
 */
#include <stdint.h>
#include <nova/console.h>
#include <nova/font.h>
#include <nova/framebuffer.h>
#include <nova/string.h>

/* ---- framebuffer target ---- */

static void fb_t_fill(void *ctx, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t c)
{
    (void)ctx;
    fb_fill_rect(x, y, w, h, c);
}

static void fb_t_move(void *ctx, uint32_t dst_y, uint32_t src_y, uint32_t h)
{
    (void)ctx;
    fb_move_rows(dst_y, src_y, h);
}

static struct console_target fb_target = {
    .fill = fb_t_fill, .move_rows = fb_t_move, .margin = 24,
};

static struct console_target *target = &fb_target;

static const struct nova_font *font = &font_terminus16;
static bool con_ok;
static uint32_t cur_x, cur_y;          /* pixel position of the cursor */
static uint32_t fg = CONSOLE_FG, bg = CONSOLE_BG;
static uint32_t scale = 1;

#define MARGIN_X (target->margin)
#define MARGIN_Y (target->margin)

static uint32_t glyph_w(void) { return font->width * scale; }
static uint32_t glyph_h(void) { return font->height * scale; }

static inline void t_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t c)
{
    target->fill(target->ctx, x, y, w, h, c);
    if (target->damage)
        target->damage(target->ctx, x, y, w, h);
}

bool console_init(void)
{
    fb_target.width = fb_width();
    fb_target.height = fb_height();
    con_ok = fb_available();
    if (con_ok)
        console_clear();
    return con_ok;
}

void console_set_target(struct console_target *t)
{
    target = t ? t : &fb_target;
    if (!t) {
        fb_target.width = fb_width();
        fb_target.height = fb_height();
    }
    cur_x = MARGIN_X;
    cur_y = MARGIN_Y;
    scale = 1;
}

bool console_ready(void)
{
    return con_ok;
}

void console_clear(void)
{
    if (!con_ok)
        return;
    t_fill(0, 0, target->width, target->height, bg);
    cur_x = MARGIN_X;
    cur_y = MARGIN_Y;
}

void console_set_color(uint32_t new_fg, uint32_t new_bg)
{
    fg = new_fg;
    bg = new_bg;
}

uint32_t console_line_height(void)
{
    return glyph_h();
}

uint32_t console_glyph_width(void)
{
    return glyph_w();
}

static void newline(void)
{
    cur_x = MARGIN_X;
    cur_y += glyph_h();

    uint32_t bottom = target->height - MARGIN_Y;
    if (cur_y + glyph_h() > bottom) {
        /* Scroll the text area up. */
        uint32_t shift = cur_y + glyph_h() - bottom;
        target->move_rows(target->ctx, MARGIN_Y, MARGIN_Y + shift,
                          bottom - MARGIN_Y - shift);
        if (target->damage)
            target->damage(target->ctx, 0, MARGIN_Y, target->width, bottom - MARGIN_Y);
        t_fill(0, bottom - shift, target->width, shift, bg);
        cur_y -= shift;
    }
}

void console_set_scale(uint32_t s)
{
    if (s == 0)
        s = 1;
    if (cur_x != MARGIN_X)
        newline();
    scale = s;
}

void console_set_y(uint32_t y)
{
    cur_x = MARGIN_X;
    cur_y = y;
}

static void draw_glyph(char c, uint32_t x, uint32_t y)
{
    unsigned char uc = (unsigned char)c;
    if (uc < font->first_char || uc > font->last_char)
        uc = '?';
    const uint8_t *rows = font->glyphs + (uc - font->first_char) * font->height;

    for (uint32_t gy = 0; gy < font->height; gy++) {
        uint8_t bits = rows[gy];
        for (uint32_t gx = 0; gx < font->width; gx++) {
            uint32_t colour = (bits & (0x80u >> gx)) ? fg : bg;
            target->fill(target->ctx, x + gx * scale, y + gy * scale, scale,
                         scale, colour);
        }
    }
    if (target->damage)
        target->damage(target->ctx, x, y, glyph_w(), glyph_h());
}

void console_putc(char c)
{
    if (!con_ok)
        return;

    switch (c) {
    case '\n':
        newline();
        return;
    case '\r':
        cur_x = MARGIN_X;
        return;
    case '\b':
        if (cur_x >= MARGIN_X + glyph_w()) {
            cur_x -= glyph_w();
            t_fill(cur_x, cur_y, glyph_w(), glyph_h(), bg);
        }
        return;
    case '\t': {
        uint32_t tab = glyph_w() * 4;
        cur_x = MARGIN_X + ((cur_x - MARGIN_X) / tab + 1) * tab;
        if (cur_x + glyph_w() > target->width - MARGIN_X)
            newline();
        return;
    }
    default:
        break;
    }

    if (cur_x + glyph_w() > target->width - MARGIN_X)
        newline();
    draw_glyph(c, cur_x, cur_y);
    cur_x += glyph_w();
}

void console_write(const char *s)
{
    while (*s)
        console_putc(*s++);
}

void console_write_centered(const char *s)
{
    if (!con_ok)
        return;
    uint32_t len = 0;
    while (s[len] && s[len] != '\n')
        len++;

    uint32_t text_w = len * glyph_w();
    uint32_t w = target->width;
    if (cur_x != MARGIN_X)
        newline();
    cur_x = text_w < w ? (w - text_w) / 2 : MARGIN_X;
    for (uint32_t i = 0; i < len; i++)
        console_putc(s[i]);
    newline();
}

void console_draw_at(uint32_t x, uint32_t y, const char *s, uint32_t text_fg,
                     uint32_t text_bg)
{
    if (!con_ok)
        return;
    uint32_t save_fg = fg, save_bg = bg;
    fg = text_fg;
    bg = text_bg;
    for (; *s; s++, x += glyph_w())
        draw_glyph(*s, x, y);
    fg = save_fg;
    bg = save_bg;
}
