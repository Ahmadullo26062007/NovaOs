/* NovaOS SDK — memory, random numbers, windows and 2D drawing. */
#include <nova.h>
#include <nova/font.h>          /* shared with the kernel (Terminus 8x16) */

void *nova_map(size_t bytes)
{
    long r = nova_syscall(SYS_MAP, (long)bytes, 0, 0);
    return r < 0 ? NULL : (void *)r;
}

/* Bump allocator: grabs 1 MiB chunks (or more for big requests). */
static uint8_t *heap_cur, *heap_end;

void *malloc(size_t bytes)
{
    bytes = (bytes + 15) & ~(size_t)15;
    if (!heap_cur || (size_t)(heap_end - heap_cur) < bytes) {
        size_t chunk = bytes > (1u << 20) ? bytes : (1u << 20);
        uint8_t *m = nova_map(chunk);
        if (!m)
            return NULL;
        heap_cur = m;
        heap_end = m + chunk;
    }
    void *p = heap_cur;
    heap_cur += bytes;
    return p;
}

void free(void *p)
{
    (void)p;
}

static uint32_t rng = 2463534242u;

void nova_srand(uint32_t seed) { rng = seed ? seed : 2463534242u; }

uint32_t nova_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

int nova_window_open(nova_window *win, int w, int h, const char *title)
{
    win->px = malloc((size_t)w * (size_t)h * 4);
    if (!win->px)
        return -E_NOMEM;
    long r = nova_syscall(SYS_WIN_CREATE, w, h, (long)title);
    if (r < 0)
        return (int)r;
    win->handle = (int)r;
    win->w = w;
    win->h = h;
    return 0;
}

int nova_window_present(nova_window *win)
{
    return (int)nova_syscall(SYS_WIN_PRESENT, win->handle, (long)win->px,
                             (long)win->w * win->h);
}

int nova_window_event(nova_window *win, struct nova_event *ev)
{
    return (int)nova_syscall(SYS_WIN_EVENT, win->handle, (long)ev, 0);
}

void nova_window_close(nova_window *win)
{
    nova_syscall(SYS_WIN_DESTROY, win->handle, 0, 0);
}

void nova_fill_rect(nova_window *win, int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > win->w) w = win->w - x;
    if (y + h > win->h) h = win->h - y;
    for (int j = 0; j < h; j++) {
        uint32_t *row = win->px + (size_t)(y + j) * win->w + x;
        for (int i = 0; i < w; i++)
            row[i] = color;
    }
}

void nova_clear(nova_window *win, uint32_t color)
{
    nova_fill_rect(win, 0, 0, win->w, win->h, color);
}

int nova_text_width(const char *s, int scale)
{
    return (int)strlen(s) * font_terminus16.width * scale;
}

void nova_draw_text(nova_window *win, int x, int y, const char *s,
                    uint32_t color, int scale)
{
    const struct nova_font *f = &font_terminus16;
    for (; *s; s++, x += f->width * scale) {
        unsigned char c = (unsigned char)*s;
        if (c < f->first_char || c > f->last_char)
            c = '?';
        const uint8_t *g = f->glyphs + (c - f->first_char) * f->height;
        for (int gy = 0; gy < f->height; gy++)
            for (int gx = 0; gx < f->width; gx++)
                if (g[gy] & (0x80u >> gx))
                    nova_fill_rect(win, x + gx * scale, y + gy * scale, scale, scale, color);
    }
}
