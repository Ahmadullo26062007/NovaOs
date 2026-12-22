/* gdi32.dll for NovaOS (Phase 9.2) — a real PE32+ DLL.
 *
 * Device contexts draw into 32-bit pixel surfaces: a window's buffer
 * (user32 creates those DCs with NovaGdiCreateSurfaceDC) or a bitmap
 * selected into a memory DC. Objects: solid brushes, solid pens, the
 * system font (Terminus 8x16, scaled x2 for tall fonts), bitmaps.
 *
 * Not implemented: regions, paths, mapping modes, ROPs other than
 * copy/black/white, patterned pens and brushes, other fonts. */
#include "nt.h"
#include <nova/font.h>

extern const struct nova_font font_terminus16;
DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT void *memset(void *, int, size_t);
DLLIMPORT void *memcpy(void *, const void *, size_t);
DLLIMPORT size_t strlen(const char *);

typedef uint32_t COLORREF;                  /* 0x00BBGGRR */
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { LONG cx, cy; } SIZE;
typedef uint16_t WCHAR;

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }
static uint32_t to_px(COLORREF c) { return ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF); }
static COLORREF to_cref(uint32_t p) { return ((p & 0xFF) << 16) | (p & 0xFF00) | ((p >> 16) & 0xFF); }

/* ------------------------------------------------------------ objects */

#define GDI_MAGIC 0x47444930u               /* "GDI0" */
enum { OBJ_PEN_T = 1, OBJ_BRUSH_T = 2, OBJ_DC_T = 3, OBJ_FONT_T = 6, OBJ_BITMAP_T = 7 };

struct gdi_obj {
    uint32_t magic;
    int type;
    bool stock;
};

struct brush { struct gdi_obj h; COLORREF color; bool null; };
struct pen   { struct gdi_obj h; COLORREF color; int width; bool null; };
struct font  { struct gdi_obj h; int scale; };
struct bitmap { struct gdi_obj h; int w, h_; uint32_t *px; };

struct dc {
    struct gdi_obj h;
    uint32_t *px;                           /* surface */
    int w, hgt, stride;
    int ox, oy;                             /* logical (0,0) in the surface */
    RECT clip;                              /* in surface coordinates */
    COLORREF text, bk;
    int bkmode;                             /* 1 TRANSPARENT, 2 OPAQUE */
    struct brush *brush;
    struct pen *pen;
    struct font *font;
    struct bitmap *bitmap;                  /* memory DCs */
    POINT pos;
    bool memory;
};

#define STOCK(t) { GDI_MAGIC, t, true }
static struct brush stock_brushes[] = {
    { STOCK(OBJ_BRUSH_T), 0xFFFFFF, false }, { STOCK(OBJ_BRUSH_T), 0xC0C0C0, false },
    { STOCK(OBJ_BRUSH_T), 0x808080, false }, { STOCK(OBJ_BRUSH_T), 0x404040, false },
    { STOCK(OBJ_BRUSH_T), 0x000000, false }, { STOCK(OBJ_BRUSH_T), 0, true },
};
static struct pen stock_pens[] = {
    { STOCK(OBJ_PEN_T), 0xFFFFFF, 1, false }, { STOCK(OBJ_PEN_T), 0x000000, 1, false },
    { STOCK(OBJ_PEN_T), 0, 1, true },
};
static struct font system_font = { STOCK(OBJ_FONT_T), 1 };
static struct bitmap stock_bitmap = { STOCK(OBJ_BITMAP_T), 1, 1, NULL };
static uint32_t stock_bitmap_px[1];

DLLEXPORT HANDLE WINAPI GetStockObject(int i)
{
    if (i >= 0 && i <= 5)
        return &stock_brushes[i];           /* WHITE, LTGRAY, GRAY, DKGRAY, BLACK, NULL */
    if (i >= 6 && i <= 8)
        return &stock_pens[i - 6];          /* WHITE_PEN, BLACK_PEN, NULL_PEN */
    if (i >= 10 && i <= 17)
        return &system_font;                /* all stock fonts */
    if (i == 18)
        return &stock_brushes[0];           /* DC_BRUSH */
    if (i == 19)
        return &stock_pens[1];              /* DC_PEN */
    return NULL;
}

static void *obj_of(HANDLE h, int type)
{
    struct gdi_obj *o = h;
    return o && o->magic == GDI_MAGIC && (!type || o->type == type) ? o : NULL;
}

static void *obj_new(size_t size, int type)
{
    struct gdi_obj *o = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, size);
    if (o) {
        o->magic = GDI_MAGIC;
        o->type = type;
    }
    return o;
}

DLLEXPORT HANDLE WINAPI CreateSolidBrush(COLORREF c)
{
    struct brush *b = obj_new(sizeof(*b), OBJ_BRUSH_T);
    if (b)
        b->color = c & 0xFFFFFF;
    return b;
}

#define PS_NULL 5
DLLEXPORT HANDLE WINAPI CreatePen(int style, int width, COLORREF c)
{
    struct pen *p = obj_new(sizeof(*p), OBJ_PEN_T);
    if (p) {
        p->color = c & 0xFFFFFF;
        p->width = width < 1 ? 1 : width;
        p->null = (style & 0xF) == PS_NULL;
    }
    return p;
}

/* Every font is the system font; a height of 24 or more doubles it. */
static HANDLE font_for_height(int height)
{
    if (height < 0)
        height = -height;
    struct font *f = obj_new(sizeof(*f), OBJ_FONT_T);
    if (f)
        f->scale = height >= 24 ? 2 : 1;
    return f;
}

DLLEXPORT HANDLE WINAPI CreateFontA(int h, int w, int esc, int ori, int weight, DWORD it, DWORD ul,
                                    DWORD so, DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf,
                                    const char *face)
{
    (void)w; (void)esc; (void)ori; (void)weight; (void)it; (void)ul; (void)so; (void)cs;
    (void)op; (void)cp; (void)q; (void)pf; (void)face;
    return font_for_height(h);
}

DLLEXPORT HANDLE WINAPI CreateFontW(int h, int w, int esc, int ori, int weight, DWORD it, DWORD ul,
                                    DWORD so, DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf,
                                    const WCHAR *face)
{
    (void)face;
    return CreateFontA(h, w, esc, ori, weight, it, ul, so, cs, op, cp, q, pf, NULL);
}

DLLEXPORT HANDLE WINAPI CreateFontIndirectA(const LONG *logfont) { return font_for_height(logfont[0]); }
DLLEXPORT HANDLE WINAPI CreateFontIndirectW(const LONG *logfont) { return font_for_height(logfont[0]); }

DLLEXPORT HANDLE WINAPI CreateCompatibleBitmap(HANDLE hdc, int w, int h)
{
    (void)hdc;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192)
        return NULL;
    struct bitmap *b = obj_new(sizeof(*b), OBJ_BITMAP_T);
    if (!b)
        return NULL;
    b->w = w;
    b->h_ = h;
    b->px = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, (SIZE_T)w * h * 4);
    if (!b->px) {
        RtlFreeHeap(heap(), 0, b);
        return NULL;
    }
    return b;
}

DLLEXPORT BOOL WINAPI DeleteObject(HANDLE h)
{
    struct gdi_obj *o = obj_of(h, 0);
    if (!o || o->type == OBJ_DC_T)
        return 0;
    if (o->stock)
        return 1;
    if (o->type == OBJ_BITMAP_T)
        RtlFreeHeap(heap(), 0, ((struct bitmap *)o)->px);
    o->magic = 0;
    RtlFreeHeap(heap(), 0, o);
    return 1;
}

DLLEXPORT int WINAPI GetObjectType(HANDLE h)
{
    struct gdi_obj *o = obj_of(h, 0);
    return o ? (o->type == OBJ_DC_T ? (((struct dc *)o)->memory ? 10 : 3) : o->type) : 0;
}

/* ------------------------------------------------------------ DCs */

static struct dc *dc_new(void)
{
    struct dc *d = obj_new(sizeof(struct dc), OBJ_DC_T);
    if (!d)
        return NULL;
    d->text = 0x000000;
    d->bk = 0xFFFFFF;
    d->bkmode = 2;
    d->brush = &stock_brushes[0];
    d->pen = &stock_pens[1];
    d->font = &system_font;
    return d;
}

static void dc_set_surface(struct dc *d, uint32_t *px, int w, int h, int stride)
{
    d->px = px;
    d->w = w;
    d->hgt = h;
    d->stride = stride;
    d->clip = (RECT){ 0, 0, w, h };
}

/* For user32: a DC on a window surface, logical origin (ox, oy), drawing
 * limited to the clip rectangle (surface coordinates). */
DLLEXPORT HANDLE WINAPI NovaGdiCreateSurfaceDC(uint32_t *px, int w, int h, int stride, int ox, int oy,
                                               const RECT *clip)
{
    struct dc *d = dc_new();
    if (!d)
        return NULL;
    dc_set_surface(d, px, w, h, stride);
    d->ox = ox;
    d->oy = oy;
    if (clip) {
        d->clip.left = clip->left > 0 ? clip->left : 0;
        d->clip.top = clip->top > 0 ? clip->top : 0;
        d->clip.right = clip->right < w ? clip->right : w;
        d->clip.bottom = clip->bottom < h ? clip->bottom : h;
    }
    return d;
}

DLLEXPORT HANDLE WINAPI CreateCompatibleDC(HANDLE hdc)
{
    (void)hdc;
    struct dc *d = dc_new();
    if (!d)
        return NULL;
    d->memory = true;
    d->bitmap = &stock_bitmap;
    stock_bitmap.px = stock_bitmap_px;
    dc_set_surface(d, stock_bitmap_px, 1, 1, 1);
    return d;
}

DLLEXPORT BOOL WINAPI DeleteDC(HANDLE hdc)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    d->h.magic = 0;
    RtlFreeHeap(heap(), 0, d);
    return 1;
}

DLLEXPORT HANDLE WINAPI SelectObject(HANDLE hdc, HANDLE obj)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    struct gdi_obj *o = obj_of(obj, 0);
    if (!d || !o)
        return NULL;
    HANDLE old = NULL;
    switch (o->type) {
    case OBJ_BRUSH_T: old = d->brush; d->brush = (struct brush *)o; break;
    case OBJ_PEN_T:   old = d->pen;   d->pen = (struct pen *)o;     break;
    case OBJ_FONT_T:  old = d->font;  d->font = (struct font *)o;   break;
    case OBJ_BITMAP_T:
        if (!d->memory)
            return NULL;
        old = d->bitmap;
        d->bitmap = (struct bitmap *)o;
        dc_set_surface(d, d->bitmap->px, d->bitmap->w, d->bitmap->h_, d->bitmap->w);
        break;
    default:
        return NULL;
    }
    return old;
}

DLLEXPORT COLORREF WINAPI SetTextColor(HANDLE hdc, COLORREF c)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0xFFFFFFFF;
    COLORREF old = d->text;
    d->text = c & 0xFFFFFF;
    return old;
}

DLLEXPORT COLORREF WINAPI SetBkColor(HANDLE hdc, COLORREF c)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0xFFFFFFFF;
    COLORREF old = d->bk;
    d->bk = c & 0xFFFFFF;
    return old;
}

DLLEXPORT int WINAPI SetBkMode(HANDLE hdc, int mode)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d || (mode != 1 && mode != 2))
        return 0;
    int old = d->bkmode;
    d->bkmode = mode;
    return old;
}

DLLEXPORT COLORREF WINAPI GetTextColor(HANDLE hdc) { struct dc *d = obj_of(hdc, OBJ_DC_T); return d ? d->text : 0; }
DLLEXPORT COLORREF WINAPI GetBkColor(HANDLE hdc) { struct dc *d = obj_of(hdc, OBJ_DC_T); return d ? d->bk : 0; }

DLLEXPORT HANDLE WINAPI GetCurrentObject(HANDLE hdc, unsigned type)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return NULL;
    switch (type) {
    case OBJ_PEN_T: return d->pen;
    case OBJ_BRUSH_T: return d->brush;
    case OBJ_FONT_T: return d->font;
    case OBJ_BITMAP_T: return d->bitmap;
    default: return NULL;
    }
}

/* ------------------------------------------------------------ pixels */

static void put(struct dc *d, int x, int y, uint32_t px)
{
    x += d->ox;
    y += d->oy;
    if (x >= d->clip.left && x < d->clip.right && y >= d->clip.top && y < d->clip.bottom)
        d->px[(size_t)y * d->stride + x] = px;
}

/* Logical rectangle [x0,x1) x [y0,y1), clipped. */
static void fill(struct dc *d, int x0, int y0, int x1, int y1, uint32_t px)
{
    x0 += d->ox; x1 += d->ox; y0 += d->oy; y1 += d->oy;
    if (x0 < d->clip.left) x0 = d->clip.left;
    if (y0 < d->clip.top) y0 = d->clip.top;
    if (x1 > d->clip.right) x1 = d->clip.right;
    if (y1 > d->clip.bottom) y1 = d->clip.bottom;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = d->px + (size_t)y * d->stride;
        for (int x = x0; x < x1; x++)
            row[x] = px;
    }
}

DLLEXPORT COLORREF WINAPI SetPixel(HANDLE hdc, int x, int y, COLORREF c)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0xFFFFFFFF;
    put(d, x, y, to_px(c));
    return c & 0xFFFFFF;
}

DLLEXPORT COLORREF WINAPI GetPixel(HANDLE hdc, int x, int y)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0xFFFFFFFF;
    x += d->ox;
    y += d->oy;
    if (x < 0 || y < 0 || x >= d->w || y >= d->hgt)
        return 0xFFFFFFFF;                  /* CLR_INVALID */
    return to_cref(d->px[(size_t)y * d->stride + x]);
}

static void pen_dot(struct dc *d, int x, int y)
{
    if (d->pen->null)
        return;
    int w = d->pen->width, o = w / 2;
    if (w == 1)
        put(d, x, y, to_px(d->pen->color));
    else
        fill(d, x - o, y - o, x - o + w, y - o + w, to_px(d->pen->color));
}

/* Bresenham, without the end point (as Windows' LineTo). */
static void line(struct dc *d, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (x0 != x1 || y0 != y1) {
        pen_dot(d, x0, y0);
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

DLLEXPORT BOOL WINAPI MoveToEx(HANDLE hdc, int x, int y, POINT *old)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    if (old)
        *old = d->pos;
    d->pos = (POINT){ x, y };
    return 1;
}

DLLEXPORT BOOL WINAPI LineTo(HANDLE hdc, int x, int y)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    line(d, d->pos.x, d->pos.y, x, y);
    d->pos = (POINT){ x, y };
    return 1;
}

DLLEXPORT BOOL WINAPI Polyline(HANDLE hdc, const POINT *pts, int n)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d || n < 2)
        return 0;
    for (int i = 1; i < n; i++)
        line(d, pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y);
    return 1;
}

/* Interior with the brush, border with the pen; right/bottom exclusive. */
DLLEXPORT BOOL WINAPI Rectangle(HANDLE hdc, int l, int t, int r, int b)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    if (!d->brush->null)
        fill(d, l, t, r, b, to_px(d->brush->color));
    if (!d->pen->null) {
        line(d, l, t, r - 1, t);
        line(d, r - 1, t, r - 1, b - 1);
        line(d, r - 1, b - 1, l, b - 1);
        line(d, l, b - 1, l, t);
    }
    return 1;
}

/* Ellipse inscribed in [l,r) x [t,b): filled span by span, outlined by
 * plotting both coordinates of the boundary. */
DLLEXPORT BOOL WINAPI Ellipse(HANDLE hdc, int l, int t, int r, int b)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d || r - l < 2 || b - t < 2)
        return 0;
    int64_t a2 = (int64_t)(r - l) * (r - l), b2 = (int64_t)(b - t) * (b - t);
    int64_t cx2 = l + r - 1, cy2 = t + b - 1;   /* doubled centre */
    for (int y = t; y < b; y++) {
        int64_t dy = 2 * y - cy2;
        /* (2x - cx2)^2 / a2 + dy^2 / b2 <= 1 */
        int64_t rem = a2 * (b2 - dy * dy);
        if (rem < 0)
            continue;
        int64_t half = 0;
        while ((half + 1) * (half + 1) * b2 <= rem)
            half++;
        int x0 = (int)((cx2 - half + 1) / 2), x1 = (int)((cx2 + half) / 2) + 1;
        if (!d->brush->null)
            fill(d, x0, y, x1, y + 1, to_px(d->brush->color));
        if (!d->pen->null) {
            pen_dot(d, x0, y);
            pen_dot(d, x1 - 1, y);
        }
    }
    if (!d->pen->null)                      /* close the steep parts */
        for (int x = l; x < r; x++) {
            int64_t dx = 2 * x - cx2;
            int64_t rem = b2 * (a2 - dx * dx);
            if (rem < 0)
                continue;
            int64_t half = 0;
            while ((half + 1) * (half + 1) * a2 <= rem)
                half++;
            pen_dot(d, x, (int)((cy2 - half + 1) / 2));
            pen_dot(d, x, (int)((cy2 + half) / 2));
        }
    return 1;
}

#define PATCOPY   0x00F00021u
#define BLACKNESS 0x00000042u
#define WHITENESS 0x00FF0062u
#define SRCCOPY   0x00CC0020u

DLLEXPORT BOOL WINAPI PatBlt(HANDLE hdc, int x, int y, int w, int h, DWORD rop)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    uint32_t px = rop == BLACKNESS ? 0 : rop == WHITENESS ? 0xFFFFFF :
                  d->brush->null ? 0xFFFFFFFF : to_px(d->brush->color);
    if (px != 0xFFFFFFFF)
        fill(d, x, y, x + w, y + h, px);
    return 1;
}

/* SRCCOPY between DCs (other raster operations copy as well). */
DLLEXPORT BOOL WINAPI BitBlt(HANDLE dst, int x, int y, int w, int h, HANDLE src, int sx, int sy,
                             DWORD rop)
{
    struct dc *d = obj_of(dst, OBJ_DC_T), *s = obj_of(src, OBJ_DC_T);
    if (!d)
        return 0;
    if (rop == BLACKNESS || rop == WHITENESS || rop == PATCOPY)
        return PatBlt(dst, x, y, w, h, rop);
    if (!s)
        return 0;
    for (int j = 0; j < h; j++) {
        int yy = sy + j + s->oy;
        if (yy < 0 || yy >= s->hgt)
            continue;
        for (int i = 0; i < w; i++) {
            int xx = sx + i + s->ox;
            if (xx >= 0 && xx < s->w)
                put(d, x + i, y + j, s->px[(size_t)yy * s->stride + xx]);
        }
    }
    return 1;
}

/* ------------------------------------------------------------ text */

static int glyph_w(struct dc *d) { return font_terminus16.width * d->font->scale; }
static int glyph_h(struct dc *d) { return font_terminus16.height * d->font->scale; }

static void draw_char(struct dc *d, int x, int y, unsigned char c)
{
    const struct nova_font *f = &font_terminus16;
    int s = d->font->scale;
    if (d->bkmode == 2)
        fill(d, x, y, x + f->width * s, y + f->height * s, to_px(d->bk));
    if (c < f->first_char || c > f->last_char)
        c = '?';
    const uint8_t *g = f->glyphs + (c - f->first_char) * f->height;
    uint32_t px = to_px(d->text);
    for (int r = 0; r < f->height; r++)
        for (int b = 0; b < f->width; b++)
            if (g[r] & (0x80 >> b)) {
                if (s == 1)
                    put(d, x + b, y + r, px);
                else
                    fill(d, x + b * s, y + r * s, x + (b + 1) * s, y + (r + 1) * s, px);
            }
}

DLLEXPORT BOOL WINAPI TextOutA(HANDLE hdc, int x, int y, const char *s, int n)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d || !s)
        return 0;
    for (int i = 0; i < n; i++)
        draw_char(d, x + i * glyph_w(d), y, (unsigned char)s[i]);
    return 1;
}

DLLEXPORT BOOL WINAPI TextOutW(HANDLE hdc, int x, int y, const WCHAR *s, int n)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d || !s)
        return 0;
    for (int i = 0; i < n; i++)
        draw_char(d, x + i * glyph_w(d), y, s[i] < 0x80 ? (unsigned char)s[i] : '?');
    return 1;
}

DLLEXPORT BOOL WINAPI GetTextExtentPoint32A(HANDLE hdc, const char *s, int n, SIZE *sz)
{
    (void)s;
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    sz->cx = n * glyph_w(d);
    sz->cy = glyph_h(d);
    return 1;
}

DLLEXPORT BOOL WINAPI GetTextExtentPoint32W(HANDLE hdc, const WCHAR *s, int n, SIZE *sz)
{
    (void)s;
    return GetTextExtentPoint32A(hdc, NULL, n, sz);
}

/* TEXTMETRICA: the first fields are LONG height, ascent, descent,
 * internal leading, external leading, average and maximum char width. */
DLLEXPORT BOOL WINAPI GetTextMetricsA(HANDLE hdc, LONG *tm)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    if (!d)
        return 0;
    memset(tm, 0, 56);
    tm[0] = glyph_h(d);
    tm[1] = 12 * d->font->scale;
    tm[2] = tm[0] - tm[1];
    tm[5] = tm[6] = glyph_w(d);
    tm[7] = 400;                            /* weight */
    return 1;
}

DLLEXPORT BOOL WINAPI GetTextMetricsW(HANDLE hdc, LONG *tm) { return GetTextMetricsA(hdc, tm); }

/* ------------------------------------------------------------ misc */

DLLEXPORT int WINAPI GetDeviceCaps(HANDLE hdc, int index)
{
    struct dc *d = obj_of(hdc, OBJ_DC_T);
    switch (index) {
    case 8:  return d ? d->w : 0;           /* HORZRES */
    case 10: return d ? d->hgt : 0;         /* VERTRES */
    case 12: return 32;                     /* BITSPIXEL */
    case 14: return 1;                      /* PLANES */
    case 88: case 90: return 96;            /* LOGPIXELSX/Y */
    default: return 0;
    }
}

DLLEXPORT BOOL WINAPI GdiFlush(void) { return 1; }

/* ------------------------------------------------------------ DIBs (Phase 9.11) */

typedef struct {
    DWORD biSize;
    LONG biWidth, biHeight;
    uint16_t biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;

/* Pixel x of a DIB row (BI_RGB, 1/4/8/24/32 bits; palette of RGBQUADs). */
static uint32_t dib_pixel(const BITMAPINFOHEADER *bi, const uint8_t *row, int x)
{
    const uint8_t *pal = (const uint8_t *)bi + bi->biSize;
    unsigned idx;
    switch (bi->biBitCount) {
    case 32: return row[x * 4] | (row[x * 4 + 1] << 8) | ((uint32_t)row[x * 4 + 2] << 16);
    case 24: return row[x * 3] | (row[x * 3 + 1] << 8) | ((uint32_t)row[x * 3 + 2] << 16);
    case 8:  idx = row[x]; break;
    case 4:  idx = (row[x / 2] >> (x & 1 ? 0 : 4)) & 0xF; break;
    case 1:  idx = (row[x / 8] >> (7 - (x & 7))) & 1; break;
    default: return 0;
    }
    const uint8_t *q = pal + idx * 4;
    return q[0] | (q[1] << 8) | ((uint32_t)q[2] << 16);
}

/* SetDIBits: uncompressed (BI_RGB) DIBs with a colour table (usage
 * DIB_RGB_COLORS). Rows are bottom-up unless biHeight is negative. */
DLLEXPORT int WINAPI SetDIBits(HANDLE hdc, HANDLE hbm, unsigned start, unsigned lines,
                               const void *bits, const void *info, unsigned usage)
{
    (void)hdc;
    struct bitmap *b = obj_of(hbm, OBJ_BITMAP_T);
    const BITMAPINFOHEADER *bi = info;
    if (!b || !bi || !bits || usage != 0 || bi->biCompression != 0 ||
        (bi->biBitCount != 1 && bi->biBitCount != 4 && bi->biBitCount != 8 &&
         bi->biBitCount != 24 && bi->biBitCount != 32))
        return 0;
    int w = bi->biWidth, h = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight;
    bool top_down = bi->biHeight < 0;
    size_t stride = (((size_t)w * bi->biBitCount + 31) / 32) * 4;
    unsigned done = 0;
    for (unsigned i = 0; i < lines && start + i < (unsigned)h; i++) {
        unsigned dib_row = start + i;                    /* counted from the bottom */
        int y = top_down ? (int)dib_row : h - 1 - (int)dib_row;
        if (y >= b->h_)
            continue;
        const uint8_t *row = (const uint8_t *)bits + (size_t)i * stride;
        for (int x = 0; x < w && x < b->w; x++)
            b->px[(size_t)y * b->w + x] = dib_pixel(bi, row, x);
        done++;
    }
    return (int)done;
}

typedef struct {
    LONG bmType, bmWidth, bmHeight, bmWidthBytes;
    uint16_t bmPlanes, bmBitsPixel;
    void *bmBits;
} BITMAP;

/* GetObject: bitmaps (BITMAP) only. */
DLLEXPORT int WINAPI GetObjectA(HANDLE h, int size, void *out)
{
    struct bitmap *b = obj_of(h, OBJ_BITMAP_T);
    if (!b)
        return 0;
    if (!out)
        return sizeof(BITMAP);
    if (size < (int)sizeof(BITMAP))
        return 0;
    *(BITMAP *)out = (BITMAP){ 0, b->w, b->h_, b->w * 4, 1, 32, NULL };
    return sizeof(BITMAP);
}

DLLEXPORT int WINAPI GetObjectW(HANDLE h, int size, void *out) { return GetObjectA(h, size, out); }
