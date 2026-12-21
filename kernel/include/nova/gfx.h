/* NovaOS — 2D graphics primitives on in-memory surfaces.
 *
 * Pixels are 32-bit 0x00RRGGBB (alpha-carrying colours are 0xAARRGGBB and
 * only used as an input to blending). Every operation is clipped to the
 * surface bounds and to surface->clip.
 */
#ifndef NOVA_GFX_H
#define NOVA_GFX_H

#include <stdbool.h>
#include <stdint.h>

struct rect {
    int32_t x, y, w, h;
};

struct surface {
    uint32_t *px;
    int32_t w, h;
    int32_t stride;          /* pixels per row */
    struct rect clip;        /* drawing is restricted to this rectangle */
};

#define RGB(r, g, b)     ((uint32_t)(((r) << 16) | ((g) << 8) | (b)))
#define ARGB(a, r, g, b) ((uint32_t)(((uint32_t)(a) << 24) | RGB(r, g, b)))

static inline struct rect rect_make(int32_t x, int32_t y, int32_t w, int32_t h)
{
    return (struct rect){ x, y, w, h };
}

static inline bool rect_empty(struct rect r) { return r.w <= 0 || r.h <= 0; }

static inline bool rect_contains(struct rect r, int32_t x, int32_t y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

/* Intersection (may be empty). */
struct rect rect_intersect(struct rect a, struct rect b);
/* Smallest rectangle containing both (an empty one is ignored). */
struct rect rect_union(struct rect a, struct rect b);
bool rect_overlaps(struct rect a, struct rect b);

/* Heap-backed surface; clip = whole surface. */
bool surface_alloc(struct surface *s, int32_t w, int32_t h);
void surface_free(struct surface *s);
/* A window into another surface (shares its pixels). */
struct surface surface_sub(const struct surface *parent, struct rect r);
void surface_reset_clip(struct surface *s);

void gfx_fill(struct surface *s, struct rect r, uint32_t rgb);
/* Blends 0xAARRGGBB over the area (A = 255 opaque, 0 = invisible). */
void gfx_fill_blend(struct surface *s, struct rect r, uint32_t argb);
void gfx_frame(struct surface *s, struct rect r, uint32_t rgb);
void gfx_gradient_v(struct surface *s, struct rect r, uint32_t top, uint32_t bottom);
/* Copies src_r of src to (x, y) of dst. */
void gfx_blit(struct surface *dst, int32_t x, int32_t y,
              const struct surface *src, struct rect src_r);
/* Transparent-background text with the kernel font, integer scale. */
void gfx_text(struct surface *s, int32_t x, int32_t y, const char *text,
              uint32_t rgb, int32_t scale);
int32_t gfx_text_width(const char *text, int32_t scale);
int32_t gfx_font_height(int32_t scale);

static inline uint32_t gfx_mix(uint32_t dst, uint32_t argb)
{
    uint32_t a = argb >> 24, ia = 255 - a;
    uint32_t r = (((argb >> 16) & 0xFF) * a + ((dst >> 16) & 0xFF) * ia) / 255;
    uint32_t g = (((argb >> 8) & 0xFF) * a + ((dst >> 8) & 0xFF) * ia) / 255;
    uint32_t b = ((argb & 0xFF) * a + (dst & 0xFF) * ia) / 255;
    return (r << 16) | (g << 8) | b;
}

#endif
