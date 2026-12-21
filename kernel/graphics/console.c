/* NovaOS — framebuffer text console.
 *
 * A simple glyph renderer with integer scaling, colours, line wrapping and
 * scrolling. It is intentionally stateless with respect to the screen
 * contents (no shadow buffer) — enough for boot/diagnostic output until the
 * real graphics stack arrives in Phase 4.
 */
#include <stdint.h>
#include <nova/console.h>
#include <nova/font.h>
#include <nova/framebuffer.h>

#define MARGIN_X 24
#define MARGIN_Y 24

static const struct nova_font *font = &font_terminus16;
static bool con_ok;
static uint32_t cur_x, cur_y;          /* pixel position of the cursor */
static uint32_t fg = CONSOLE_FG, bg = CONSOLE_BG;
static uint32_t scale = 1;

static uint32_t glyph_w(void) { return font->width * scale; }
static uint32_t glyph_h(void) { return font->height * scale; }

bool console_init(void)
{
    con_ok = fb_available();
    if (con_ok)
        console_clear();
    return con_ok;
}

bool console_ready(void)
{
    return con_ok;
}

void console_clear(void)
{
    if (!con_ok)
        return;
    fb_clear(bg);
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

static void newline(void)
{
    cur_x = MARGIN_X;
    cur_y += glyph_h();

    uint32_t bottom = fb_height() - MARGIN_Y;
    if (cur_y + glyph_h() > bottom) {
        /* Scroll everything up by one line. */
        uint32_t shift = cur_y + glyph_h() - bottom;
        fb_move_rows(MARGIN_Y, MARGIN_Y + shift, bottom - MARGIN_Y - shift);
        fb_fill_rect(0, bottom - shift, fb_width(), shift, bg);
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
            fb_fill_rect(x + gx * scale, y + gy * scale, scale, scale, colour);
        }
    }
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
            fb_fill_rect(cur_x, cur_y, glyph_w(), glyph_h(), bg);
        }
        return;
    case '\t': {
        uint32_t tab = glyph_w() * 4;
        cur_x = MARGIN_X + ((cur_x - MARGIN_X) / tab + 1) * tab;
        if (cur_x + glyph_w() > fb_width() - MARGIN_X)
            newline();
        return;
    }
    default:
        break;
    }

    if (cur_x + glyph_w() > fb_width() - MARGIN_X)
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
    uint32_t w = fb_width();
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

uint32_t console_glyph_width(void)
{
    return glyph_w();
}
