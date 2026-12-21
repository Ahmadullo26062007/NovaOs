/* NovaOS — 2D graphics primitives (see nova/gfx.h). */
#include <nova/font.h>
#include <nova/gfx.h>
#include <nova/heap.h>
#include <nova/string.h>

struct rect rect_intersect(struct rect a, struct rect b)
{
    int32_t x0 = a.x > b.x ? a.x : b.x;
    int32_t y0 = a.y > b.y ? a.y : b.y;
    int32_t x1 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y1 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    if (x1 <= x0 || y1 <= y0)
        return rect_make(0, 0, 0, 0);
    return rect_make(x0, y0, x1 - x0, y1 - y0);
}

struct rect rect_union(struct rect a, struct rect b)
{
    if (rect_empty(a))
        return b;
    if (rect_empty(b))
        return a;
    int32_t x0 = a.x < b.x ? a.x : b.x;
    int32_t y0 = a.y < b.y ? a.y : b.y;
    int32_t x1 = (a.x + a.w) > (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y1 = (a.y + a.h) > (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return rect_make(x0, y0, x1 - x0, y1 - y0);
}

bool rect_overlaps(struct rect a, struct rect b)
{
    return !rect_empty(rect_intersect(a, b));
}

bool surface_alloc(struct surface *s, int32_t w, int32_t h)
{
    s->px = kmalloc((size_t)w * (size_t)h * 4);
    if (!s->px)
        return false;
    s->w = w;
    s->h = h;
    s->stride = w;
    surface_reset_clip(s);
    return true;
}

void surface_free(struct surface *s)
{
    kfree(s->px);
    s->px = NULL;
}

void surface_reset_clip(struct surface *s)
{
    s->clip = rect_make(0, 0, s->w, s->h);
}

struct surface surface_sub(const struct surface *parent, struct rect r)
{
    r = rect_intersect(r, rect_make(0, 0, parent->w, parent->h));
    struct surface s = {
        .px = parent->px + (int64_t)r.y * parent->stride + r.x,
        .w = r.w, .h = r.h, .stride = parent->stride,
    };
    surface_reset_clip(&s);
    return s;
}

/* Visible part of r on s. */
static inline struct rect clipped(const struct surface *s, struct rect r)
{
    return rect_intersect(rect_intersect(r, s->clip), rect_make(0, 0, s->w, s->h));
}

static inline uint32_t *row(const struct surface *s, int32_t y)
{
    return s->px + (int64_t)y * s->stride;
}

void gfx_fill(struct surface *s, struct rect r, uint32_t rgb)
{
    r = clipped(s, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint32_t *p = row(s, y) + r.x;
        for (int32_t x = 0; x < r.w; x++)
            p[x] = rgb;
    }
}

void gfx_fill_blend(struct surface *s, struct rect r, uint32_t argb)
{
    uint32_t a = argb >> 24;
    if (a == 0)
        return;
    if (a == 255) {
        gfx_fill(s, r, argb & 0xFFFFFF);
        return;
    }
    r = clipped(s, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint32_t *p = row(s, y) + r.x;
        for (int32_t x = 0; x < r.w; x++)
            p[x] = gfx_mix(p[x], argb);
    }
}

void gfx_frame(struct surface *s, struct rect r, uint32_t rgb)
{
    gfx_fill(s, rect_make(r.x, r.y, r.w, 1), rgb);
    gfx_fill(s, rect_make(r.x, r.y + r.h - 1, r.w, 1), rgb);
    gfx_fill(s, rect_make(r.x, r.y, 1, r.h), rgb);
    gfx_fill(s, rect_make(r.x + r.w - 1, r.y, 1, r.h), rgb);
}

void gfx_gradient_v(struct surface *s, struct rect r, uint32_t top, uint32_t bottom)
{
    struct rect c = clipped(s, r);
    for (int32_t y = c.y; y < c.y + c.h; y++) {
        uint32_t t = r.h > 1 ? (uint32_t)((y - r.y) * 255 / (r.h - 1)) : 0;
        uint32_t color = gfx_mix(top, (t << 24) | (bottom & 0xFFFFFF));
        uint32_t *p = row(s, y) + c.x;
        for (int32_t x = 0; x < c.w; x++)
            p[x] = color;
    }
}

void gfx_blit(struct surface *dst, int32_t x, int32_t y,
              const struct surface *src, struct rect sr)
{
    sr = rect_intersect(sr, rect_make(0, 0, src->w, src->h));
    struct rect d = clipped(dst, rect_make(x, y, sr.w, sr.h));
    if (rect_empty(d))
        return;
    int32_t sx = sr.x + (d.x - x), sy = sr.y + (d.y - y);
    for (int32_t i = 0; i < d.h; i++)
        memcpy(row(dst, d.y + i) + d.x, row(src, sy + i) + sx, (size_t)d.w * 4);
}

int32_t gfx_font_height(int32_t scale)
{
    return font_terminus16.height * scale;
}

int32_t gfx_text_width(const char *text, int32_t scale)
{
    return (int32_t)strlen(text) * font_terminus16.width * scale;
}

void gfx_text(struct surface *s, int32_t x, int32_t y, const char *text,
              uint32_t rgb, int32_t scale)
{
    const struct nova_font *f = &font_terminus16;
    struct rect area = clipped(s, rect_make(x, y, gfx_text_width(text, scale),
                                            f->height * scale));
    if (rect_empty(area))
        return;
    for (; *text; text++, x += f->width * scale) {
        unsigned char c = (unsigned char)*text;
        if (c < f->first_char || c > f->last_char)
            c = '?';
        const uint8_t *g = f->glyphs + (c - f->first_char) * f->height;
        for (int32_t gy = 0; gy < f->height; gy++) {
            for (int32_t gx = 0; gx < f->width; gx++) {
                if (!(g[gy] & (0x80u >> gx)))
                    continue;
                struct rect px = rect_make(x + gx * scale, y + gy * scale, scale, scale);
                if (scale == 1) {
                    if (rect_contains(area, px.x, px.y))
                        row(s, px.y)[px.x] = rgb;
                } else {
                    gfx_fill(s, px, rgb);
                }
            }
        }
    }
}
