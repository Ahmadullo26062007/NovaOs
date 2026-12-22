/* comctl32.dll for NovaOS (Phase 9.11) — a real PE32+ DLL.
 *
 * The common controls, written only against the public user32/gdi32 API
 * (as an application would): image lists, status bar, toolbar, progress
 * bar, list view (report view) and tree view. Text is ASCII: the "W"
 * messages convert UTF-16 to 8-bit characters. Notifications (WM_NOTIFY)
 * use the "W" codes once a control has received a "W" message.
 * Limitations: docs/phase9-win32.md (9.11). */
#include "nt.h"

typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { LONG cx, cy; } SIZE;
typedef uint16_t WCHAR;
typedef ULONG_PTR WPARAM;
typedef LONG_PTR LPARAM, LRESULT;
typedef HANDLE HWND, HDC;
typedef LRESULT (WINAPI *WNDPROC)(HWND, unsigned, WPARAM, LPARAM);
typedef uint32_t COLORREF;

typedef struct {
    unsigned style;
    WNDPROC proc;
    int cls_extra, wnd_extra;
    HANDLE inst, icon, cursor, background;
    const char *menu, *name;
} WNDCLASSA;

typedef struct {
    void *params;
    HANDLE inst, menu;
    HWND parent;
    int cy, cx, y, x;
    LONG style;
    const char *name, *cls;
    DWORD exstyle;
} CREATESTRUCTA;

typedef struct {
    HDC hdc;
    BOOL erase;
    RECT paint;
    BOOL restore, inc_update;
    BYTE reserved[32];
} PAINTSTRUCT;

DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT PVOID NTAPI RtlReAllocateHeap(HANDLE, ULONG, PVOID, SIZE_T);
DLLIMPORT void *memset(void *, int, size_t);
DLLIMPORT void *memcpy(void *, const void *, size_t);
DLLIMPORT void *memmove(void *, const void *, size_t);
DLLIMPORT size_t strlen(const char *);
/* user32 */
DLLIMPORT uint16_t WINAPI RegisterClassA(const WNDCLASSA *);
DLLIMPORT LRESULT WINAPI DefWindowProcA(HWND, unsigned, WPARAM, LPARAM);
DLLIMPORT HWND WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                      HWND, HANDLE, HANDLE, void *);
DLLIMPORT HWND WINAPI CreateWindowExW(DWORD, const WCHAR *, const WCHAR *, DWORD, int, int, int,
                                      int, HWND, HANDLE, HANDLE, void *);
DLLIMPORT HDC WINAPI BeginPaint(HWND, PAINTSTRUCT *);
DLLIMPORT BOOL WINAPI EndPaint(HWND, const PAINTSTRUCT *);
DLLIMPORT BOOL WINAPI GetClientRect(HWND, RECT *);
DLLIMPORT BOOL WINAPI InvalidateRect(HWND, const RECT *, BOOL);
DLLIMPORT LRESULT WINAPI SendMessageA(HWND, unsigned, WPARAM, LPARAM);
DLLIMPORT HWND WINAPI GetParent(HWND);
DLLIMPORT int WINAPI GetDlgCtrlID(HWND);
DLLIMPORT BOOL WINAPI MoveWindow(HWND, int, int, int, int, BOOL);
DLLIMPORT HWND WINAPI SetFocus(HWND);
DLLIMPORT HWND WINAPI GetFocus(void);
DLLIMPORT HWND WINAPI SetCapture(HWND);
DLLIMPORT BOOL WINAPI ReleaseCapture(void);
DLLIMPORT int WINAPI FillRect(HDC, const RECT *, HANDLE);
DLLIMPORT DWORD WINAPI GetSysColor(int);
DLLIMPORT LONG_PTR WINAPI GetWindowLongPtrA(HWND, int);
DLLIMPORT int WINAPI SetWindowTextA(HWND, const char *);
DLLIMPORT HANDLE WINAPI LoadBitmapA(HANDLE, const char *);
DLLIMPORT short WINAPI GetKeyState(int);
/* gdi32 */
DLLIMPORT HANDLE WINAPI CreateSolidBrush(COLORREF);
DLLIMPORT HANDLE WINAPI CreatePen(int, int, COLORREF);
DLLIMPORT BOOL WINAPI DeleteObject(HANDLE);
DLLIMPORT HANDLE WINAPI SelectObject(HDC, HANDLE);
DLLIMPORT HDC WINAPI CreateCompatibleDC(HDC);
DLLIMPORT BOOL WINAPI DeleteDC(HDC);
DLLIMPORT COLORREF WINAPI GetPixel(HDC, int, int);
DLLIMPORT COLORREF WINAPI SetPixel(HDC, int, int, COLORREF);
DLLIMPORT int WINAPI GetObjectA(HANDLE, int, void *);
DLLIMPORT BOOL WINAPI TextOutA(HDC, int, int, const char *, int);
DLLIMPORT int WINAPI SetBkMode(HDC, int);
DLLIMPORT COLORREF WINAPI SetTextColor(HDC, COLORREF);
DLLIMPORT BOOL WINAPI MoveToEx(HDC, int, int, POINT *);
DLLIMPORT BOOL WINAPI LineTo(HDC, int, int);

/* ------------------------------------------------------------ constants */

#define WM_CREATE        0x0001
#define WM_DESTROY       0x0002
#define WM_SIZE          0x0005
#define WM_SETFOCUS      0x0007
#define WM_KILLFOCUS     0x0008
#define WM_SETTEXT       0x000C
#define WM_PAINT         0x000F
#define WM_ERASEBKGND    0x0014
#define WM_NOTIFY        0x004E
#define WM_GETDLGCODE    0x0087
#define WM_KEYDOWN       0x0100
#define WM_COMMAND       0x0111
#define WM_MOUSEMOVE     0x0200
#define WM_LBUTTONDOWN   0x0201
#define WM_LBUTTONUP     0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define DLGC_WANTARROWS  0x0001
#define DLGC_WANTCHARS   0x0080

#define GWL_STYLE (-16)
#define CS_DBLCLKS 0x0008
#define WS_CHILD   0x40000000u
#define WS_VISIBLE 0x10000000u

#define COLOR_WINDOW        5
#define COLOR_WINDOWTEXT    8
#define COLOR_HIGHLIGHT     13
#define COLOR_HIGHLIGHTTEXT 14
#define COLOR_BTNFACE       15
#define COLOR_BTNSHADOW     16
#define COLOR_GRAYTEXT      17
#define COLOR_BTNHIGHLIGHT  20

#define VK_RETURN 0x0D
#define VK_PRIOR  0x21
#define VK_NEXT   0x22
#define VK_END    0x23
#define VK_HOME   0x24
#define VK_LEFT   0x25
#define VK_UP     0x26
#define VK_RIGHT  0x27
#define VK_DOWN   0x28
#define VK_CONTROL 0x11

#define CCS_NORESIZE        0x0004
#define CCS_NOPARENTALIGN   0x0008

#define NM_CLICK   (-2)
#define NM_DBLCLK  (-3)
#define NM_RETURN  (-4)

#define CHAR_W 8                                /* gdi32's Terminus font */
#define CHAR_H 16

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }
static void *zalloc(size_t n) { return RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static void mfree(void *p) { if (p) RtlFreeHeap(heap(), 0, p); }

static HANDLE self_module;

/* ------------------------------------------------------------ helpers */

static char *dup_a(const char *s)
{
    if (!s)
        s = "";
    size_t n = strlen(s);
    char *d = zalloc(n + 1);
    if (d)
        memcpy(d, s, n);
    return d;
}

/* UTF-16 -> 8-bit (non-ASCII characters become '?'). */
static char *dup_w(const WCHAR *s)
{
    size_t n = 0;
    if (s)
        while (s[n])
            n++;
    char *d = zalloc(n + 1);
    if (d)
        for (size_t i = 0; i < n; i++)
            d[i] = s[i] < 0x80 ? (char)s[i] : '?';
    return d;
}

/* Copies text out as char or WCHAR (at most max units including the 0). */
static int copy_out(const char *s, void *out, int max, bool wide)
{
    if (!out || max <= 0)
        return 0;
    if (!s)
        s = "";
    int n = 0;
    while (s[n] && n < max - 1) {
        if (wide)
            ((WCHAR *)out)[n] = (unsigned char)s[n];
        else
            ((char *)out)[n] = s[n];
        n++;
    }
    if (wide)
        ((WCHAR *)out)[n] = 0;
    else
        ((char *)out)[n] = 0;
    return n;
}

static int str_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y || !x)
            return x - y;
    }
}

static void fill(HDC dc, int x, int y, int w, int h, COLORREF c)
{
    if (w <= 0 || h <= 0)
        return;
    RECT r = { x, y, x + w, y + h };
    HANDLE b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void line(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    HANDLE p = CreatePen(0, 1, c);
    HANDLE old = SelectObject(dc, p);
    MoveToEx(dc, x0, y0, NULL);
    LineTo(dc, x1, y1);
    SelectObject(dc, old);
    DeleteObject(p);
}

/* 3D frame: raised (sunken = false) or sunken. */
static void edge(HDC dc, int x, int y, int w, int h, bool sunken)
{
    COLORREF hi = GetSysColor(COLOR_BTNHIGHLIGHT), lo = GetSysColor(COLOR_BTNSHADOW);
    COLORREF tl = sunken ? lo : hi, br = sunken ? hi : lo;
    line(dc, x, y, x + w - 1, y, tl);
    line(dc, x, y, x, y + h - 1, tl);
    line(dc, x, y + h - 1, x + w, y + h - 1, br);
    line(dc, x + w - 1, y, x + w - 1, y + h - 1, br);
}

/* Text cut to max_w pixels ("..." when it does not fit). */
static void text(HDC dc, int x, int y, const char *s, int max_w, COLORREF c)
{
    if (!s || max_w < CHAR_W)
        return;
    int n = (int)strlen(s), fit = max_w / CHAR_W;
    char buf[256];
    if (n > fit) {
        int keep = fit > 3 ? fit - 3 : 0;
        if (keep > 250)
            keep = 250;
        memcpy(buf, s, (size_t)keep);
        for (int i = 0; i < 3 && keep + i < fit; i++)
            buf[keep + i] = '.';
        n = fit < 253 ? fit : 253;
        s = buf;
    }
    SetBkMode(dc, 1);                            /* TRANSPARENT */
    SetTextColor(dc, c);
    TextOutA(dc, x, y, s, n);
}

static short lo16(LPARAM v) { return (short)(v & 0xFFFF); }
static short hi16(LPARAM v) { return (short)((v >> 16) & 0xFFFF); }

typedef struct { HWND from; ULONG_PTR id; unsigned code; } NMHDR;

static LRESULT notify(HWND w, NMHDR *h, int code)
{
    h->from = w;
    h->id = (ULONG_PTR)GetDlgCtrlID(w);
    h->code = (unsigned)code;
    HWND parent = GetParent(w);
    return parent ? SendMessageA(parent, WM_NOTIFY, h->id, (LPARAM)h) : 0;
}

/* Control state, found by window handle. */
struct ctl {
    HWND hwnd;
    struct ctl *next;
    void *data;
};
static struct ctl *ctls;

static void *state_of(HWND w)
{
    for (struct ctl *c = ctls; c; c = c->next)
        if (c->hwnd == w)
            return c->data;
    return NULL;
}

static void *state_new(HWND w, size_t size)
{
    struct ctl *c = zalloc(sizeof(*c));
    void *d = zalloc(size);
    if (!c || !d) {
        mfree(c);
        mfree(d);
        return NULL;
    }
    c->hwnd = w;
    c->data = d;
    c->next = ctls;
    ctls = c;
    return d;
}

static void state_free(HWND w)
{
    for (struct ctl **pp = &ctls; *pp; pp = &(*pp)->next)
        if ((*pp)->hwnd == w) {
            struct ctl *c = *pp;
            *pp = c->next;
            mfree(c->data);
            mfree(c);
            return;
        }
}

/* ------------------------------------------------------------ image lists */

#define IMAGELIST_MAGIC 0x494D4C53u               /* "IMLS" */
#define CLR_NONE        0xFFFFFFFFu
#define CLR_DEFAULT     0xFF000000u

struct imagelist {
    uint32_t magic;
    int cx, cy, count, cap;
    COLORREF *px;                                /* count * cx * cy; CLR_NONE = transparent */
};

static struct imagelist *il_of(HANDLE h)
{
    struct imagelist *il = h;
    return il && il->magic == IMAGELIST_MAGIC ? il : NULL;
}

DLLEXPORT HANDLE WINAPI ImageList_Create(int cx, int cy, unsigned flags, int initial, int grow)
{
    (void)flags; (void)grow;
    if (cx <= 0 || cy <= 0 || cx > 256 || cy > 256)
        return NULL;
    struct imagelist *il = zalloc(sizeof(*il));
    if (!il)
        return NULL;
    il->magic = IMAGELIST_MAGIC;
    il->cx = cx;
    il->cy = cy;
    il->cap = initial > 0 ? initial : 4;
    il->px = zalloc((size_t)il->cap * cx * cy * sizeof(COLORREF));
    if (!il->px) {
        mfree(il);
        return NULL;
    }
    return il;
}

DLLEXPORT BOOL WINAPI ImageList_Destroy(HANDLE h)
{
    struct imagelist *il = il_of(h);
    if (!il)
        return 0;
    il->magic = 0;
    mfree(il->px);
    mfree(il);
    return 1;
}

DLLEXPORT int WINAPI ImageList_GetImageCount(HANDLE h)
{
    struct imagelist *il = il_of(h);
    return il ? il->count : 0;
}

DLLEXPORT BOOL WINAPI ImageList_GetIconSize(HANDLE h, int *cx, int *cy)
{
    struct imagelist *il = il_of(h);
    if (!il)
        return 0;
    if (cx)
        *cx = il->cx;
    if (cy)
        *cy = il->cy;
    return 1;
}

DLLEXPORT COLORREF WINAPI ImageList_SetBkColor(HANDLE h, COLORREF c)
{
    (void)h; (void)c;
    return CLR_NONE;                             /* always drawn transparently */
}

typedef struct {
    LONG bmType, bmWidth, bmHeight, bmWidthBytes;
    uint16_t bmPlanes, bmBitsPixel;
    void *bmBits;
} BITMAP;

/* Adds the images of a bitmap strip; mask: a mask bitmap (white =
 * transparent), or key: a colour that is transparent (CLR_NONE: none). */
static int il_add(struct imagelist *il, HANDLE bm, HANDLE mask, COLORREF key)
{
    BITMAP b;
    if (!GetObjectA(bm, sizeof(b), &b) || b.bmWidth < il->cx)
        return -1;
    int n = b.bmWidth / il->cx;
    if (il->count + n > il->cap) {
        int cap = il->count + n + 4;
        COLORREF *p = RtlReAllocateHeap(heap(), HEAP_ZERO_MEMORY, il->px,
                                        (size_t)cap * il->cx * il->cy * sizeof(COLORREF));
        if (!p)
            return -1;
        il->px = p;
        il->cap = cap;
    }
    HDC dc = CreateCompatibleDC(NULL), mdc = mask ? CreateCompatibleDC(NULL) : NULL;
    HANDLE old = SelectObject(dc, bm), mold = mask ? SelectObject(mdc, mask) : NULL;
    if (key == CLR_DEFAULT)
        key = GetPixel(dc, 0, 0);                /* the top-left pixel's colour */
    int first = il->count;
    for (int i = 0; i < n; i++) {
        COLORREF *dst = il->px + (size_t)(first + i) * il->cx * il->cy;
        for (int y = 0; y < il->cy; y++)
            for (int x = 0; x < il->cx; x++) {
                int sx = i * il->cx + x;
                COLORREF c = y < b.bmHeight ? GetPixel(dc, sx, y) & 0xFFFFFF : 0;
                bool clear = (key != CLR_NONE && c == (key & 0xFFFFFF)) ||
                             (mask && (GetPixel(mdc, sx, y) & 0xFFFFFF) == 0xFFFFFF);
                dst[y * il->cx + x] = clear ? CLR_NONE : c;
            }
    }
    il->count += n;
    SelectObject(dc, old);
    DeleteDC(dc);
    if (mdc) {
        SelectObject(mdc, mold);
        DeleteDC(mdc);
    }
    return first;
}

DLLEXPORT int WINAPI ImageList_Add(HANDLE h, HANDLE bm, HANDLE mask)
{
    struct imagelist *il = il_of(h);
    return il ? il_add(il, bm, mask, CLR_NONE) : -1;
}

DLLEXPORT int WINAPI ImageList_AddMasked(HANDLE h, HANDLE bm, COLORREF key)
{
    struct imagelist *il = il_of(h);
    return il ? il_add(il, bm, NULL, key) : -1;
}

/* Icons (HICON) are not supported by NovaOS's user32. */
DLLEXPORT int WINAPI ImageList_ReplaceIcon(HANDLE h, int i, HANDLE icon)
{
    (void)h; (void)i; (void)icon;
    return -1;
}

DLLEXPORT BOOL WINAPI ImageList_Remove(HANDLE h, int i)
{
    struct imagelist *il = il_of(h);
    if (!il || i >= il->count)
        return 0;
    if (i < 0) {
        il->count = 0;
        return 1;
    }
    size_t sz = (size_t)il->cx * il->cy;
    memmove(il->px + i * sz, il->px + (i + 1) * sz, (size_t)(il->count - i - 1) * sz * 4);
    il->count--;
    return 1;
}

/* fStyle: ILD_NORMAL / ILD_TRANSPARENT (the same here), ILD_SELECTED and
 * ILD_FOCUS blend nothing. */
DLLEXPORT BOOL WINAPI ImageList_Draw(HANDLE h, int i, HDC dc, int x, int y, unsigned style)
{
    (void)style;
    struct imagelist *il = il_of(h);
    if (!il || i < 0 || i >= il->count)
        return 0;
    const COLORREF *src = il->px + (size_t)i * il->cx * il->cy;
    for (int yy = 0; yy < il->cy; yy++)
        for (int xx = 0; xx < il->cx; xx++)
            if (src[yy * il->cx + xx] != CLR_NONE)
                SetPixel(dc, x + xx, y + yy, src[yy * il->cx + xx]);
    return 1;
}

/* ------------------------------------------------------------ status bar */

#define SB_SETTEXTA       0x0401
#define SB_GETTEXTA       0x0402
#define SB_GETTEXTLENGTHA 0x0403
#define SB_SETPARTS       0x0404
#define SB_GETPARTS       0x0406
#define SB_GETRECT        0x040A
#define SB_SIMPLE         0x0409
#define SB_SETTEXTW       0x040B
#define SB_GETTEXTLENGTHW 0x040C
#define SB_GETTEXTW       0x040D
#define SB_ISSIMPLE       0x040E
#define SB_SETMINHEIGHT   0x0408
#define SBT_NOBORDERS     0x0100
#define SB_MAX_PARTS      16
#define STATUS_H          22

struct status {
    int nparts, right[SB_MAX_PARTS];
    char *text[SB_MAX_PARTS + 1];                /* + the simple-mode text */
    unsigned flags[SB_MAX_PARTS + 1];
    bool simple;
};

static void status_place(HWND w)
{
    if (GetWindowLongPtrA(w, GWL_STYLE) & (CCS_NORESIZE | CCS_NOPARENTALIGN))
        return;
    RECT pr;
    HWND p = GetParent(w);
    if (p && GetClientRect(p, &pr))
        MoveWindow(w, 0, pr.bottom - STATUS_H, pr.right, STATUS_H, 1);
}

static RECT status_part(HWND w, struct status *s, int i)
{
    RECT c;
    GetClientRect(w, &c);
    if (s->simple || s->nparts <= 1)
        return c;
    int left = i ? s->right[i - 1] : 0, right = s->right[i];
    if (right < 0 || right > c.right || i == s->nparts - 1)
        right = right < 0 || right > c.right ? c.right : right;
    return (RECT){ left, 0, right, c.bottom };
}

static void status_paint(HWND w, struct status *s)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT c;
    GetClientRect(w, &c);
    fill(dc, 0, 0, c.right, c.bottom, GetSysColor(COLOR_BTNFACE));
    line(dc, 0, 0, c.right, 0, GetSysColor(COLOR_BTNHIGHLIGHT));
    int n = s->simple ? 1 : (s->nparts ? s->nparts : 1);
    for (int i = 0; i < n; i++) {
        RECT r = status_part(w, s, i);
        int t = s->simple ? SB_MAX_PARTS : i;
        if (!(s->flags[t] & SBT_NOBORDERS))
            edge(dc, r.left + 1, 2, r.right - r.left - 2, c.bottom - 3, true);
        text(dc, r.left + 5, (c.bottom - CHAR_H) / 2 + 1, s->text[t], r.right - r.left - 10,
             GetSysColor(COLOR_WINDOWTEXT));
    }
    EndPaint(w, &ps);
}

static LRESULT status_text(struct status *s, WPARAM wp, void *out, bool wide, bool length_only)
{
    int i = (int)(wp & 0xFF);
    if (i == 255)
        i = SB_MAX_PARTS;
    if (i > SB_MAX_PARTS)
        return 0;
    const char *t = s->text[i] ? s->text[i] : "";
    int len = (int)strlen(t);
    if (!length_only)
        copy_out(t, out, len + 1, wide);
    return (LRESULT)((unsigned)len | ((LRESULT)s->flags[i] << 16));
}

static LRESULT WINAPI status_proc(HWND w, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct status *s = state_of(w);
    if (!s && msg != WM_CREATE)
        return DefWindowProcA(w, msg, wp, lp);
    switch (msg) {
    case WM_CREATE: {
        s = state_new(w, sizeof(struct status));
        if (!s)
            return -1;
        s->text[0] = dup_a(((const CREATESTRUCTA *)lp)->name);
        status_place(w);
        return 0;
    }
    case WM_DESTROY:
        for (int i = 0; i <= SB_MAX_PARTS; i++)
            mfree(s->text[i]);
        state_free(w);
        return 0;
    case WM_SIZE:
        status_place(w);                         /* programs forward the parent's WM_SIZE */
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        status_paint(w, s);
        return 0;
    case WM_SETTEXT:
        mfree(s->text[0]);
        s->text[0] = dup_a((const char *)lp);
        InvalidateRect(w, NULL, 0);
        return 1;
    case SB_SETPARTS: {
        int n = (int)wp;
        if (n < 1 || n > SB_MAX_PARTS || !lp)
            return 0;
        s->nparts = n;
        memcpy(s->right, (const int *)lp, (size_t)n * sizeof(int));
        InvalidateRect(w, NULL, 0);
        return 1;
    }
    case SB_GETPARTS: {
        int n = s->nparts ? s->nparts : 1;
        if (lp)
            for (int i = 0; i < n && i < (int)wp; i++)
                ((int *)lp)[i] = s->nparts ? s->right[i] : -1;
        return n;
    }
    case SB_GETRECT: {
        if ((int)wp < 0 || (int)wp >= (s->nparts ? s->nparts : 1) || !lp)
            return 0;
        *(RECT *)lp = status_part(w, s, (int)wp);
        return 1;
    }
    case SB_SETTEXTA:
    case SB_SETTEXTW: {
        int i = (int)(wp & 0xFF);
        if (i == 255)
            i = SB_MAX_PARTS;
        if (i > SB_MAX_PARTS)
            return 0;
        mfree(s->text[i]);
        s->text[i] = msg == SB_SETTEXTW ? dup_w((const WCHAR *)lp) : dup_a((const char *)lp);
        s->flags[i] = (unsigned)(wp & 0xFF00);
        InvalidateRect(w, NULL, 0);
        return 1;
    }
    case SB_GETTEXTA:
        return status_text(s, wp, (void *)lp, false, false);
    case SB_GETTEXTW:
        return status_text(s, wp, (void *)lp, true, false);
    case SB_GETTEXTLENGTHA:
    case SB_GETTEXTLENGTHW:
        return status_text(s, wp, NULL, false, true);
    case SB_SIMPLE:
        s->simple = wp != 0;
        InvalidateRect(w, NULL, 0);
        return 0;
    case SB_ISSIMPLE:
        return s->simple;
    case SB_SETMINHEIGHT:
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

DLLEXPORT HWND WINAPI CreateStatusWindowA(LONG style, const char *text, HWND parent, unsigned id)
{
    return CreateWindowExA(0, "msctls_statusbar32", text, (DWORD)style, 0, 0, 0, 0, parent,
                           (HANDLE)(ULONG_PTR)id, NULL, NULL);
}

DLLEXPORT HWND WINAPI CreateStatusWindowW(LONG style, const WCHAR *text, HWND parent, unsigned id)
{
    static const WCHAR cls[] = { 'm','s','c','t','l','s','_','s','t','a','t','u','s','b','a','r','3','2',0 };
    return CreateWindowExW(0, cls, text, (DWORD)style, 0, 0, 0, 0, parent, (HANDLE)(ULONG_PTR)id,
                           NULL, NULL);
}

/* ------------------------------------------------------------ progress bar */

#define PBM_SETRANGE    0x0401
#define PBM_SETPOS      0x0402
#define PBM_DELTAPOS    0x0403
#define PBM_SETSTEP     0x0404
#define PBM_STEPIT      0x0405
#define PBM_SETRANGE32  0x0406
#define PBM_GETRANGE    0x0407
#define PBM_GETPOS      0x0408
#define PBM_SETBARCOLOR 0x0409

struct progress { int lo, hi, pos, step; COLORREF bar; };

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static LRESULT WINAPI progress_proc(HWND w, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct progress *p = state_of(w);
    if (!p && msg != WM_CREATE)
        return DefWindowProcA(w, msg, wp, lp);
    int old;
    switch (msg) {
    case WM_CREATE:
        p = state_new(w, sizeof(struct progress));
        if (!p)
            return -1;
        p->hi = 100;
        p->step = 10;
        p->bar = CLR_DEFAULT;
        return 0;
    case WM_DESTROY:
        state_free(w);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT c;
        GetClientRect(w, &c);
        fill(dc, 0, 0, c.right, c.bottom, GetSysColor(COLOR_BTNFACE));
        edge(dc, 0, 0, c.right, c.bottom, true);
        int span = p->hi - p->lo;
        int fw = span > 0 ? (int)((int64_t)(p->pos - p->lo) * (c.right - 4) / span) : 0;
        fill(dc, 2, 2, fw, c.bottom - 4,
             p->bar == CLR_DEFAULT ? GetSysColor(COLOR_HIGHLIGHT) : p->bar);
        EndPaint(w, &ps);
        return 0;
    }
    case PBM_SETRANGE:
    case PBM_SETRANGE32:
        old = (p->lo & 0xFFFF) | (p->hi << 16);
        p->lo = msg == PBM_SETRANGE ? (int)(lp & 0xFFFF) : (int)wp;
        p->hi = msg == PBM_SETRANGE ? (int)((lp >> 16) & 0xFFFF) : (int)lp;
        if (p->hi < p->lo)
            p->hi = p->lo;
        p->pos = clamp(p->pos, p->lo, p->hi);
        InvalidateRect(w, NULL, 0);
        return old;
    case PBM_GETRANGE:
        if (lp) {
            ((int *)lp)[0] = p->lo;
            ((int *)lp)[1] = p->hi;
        }
        return wp ? p->lo : p->hi;
    case PBM_SETPOS:
    case PBM_DELTAPOS:
    case PBM_STEPIT:
        old = p->pos;
        if (msg == PBM_SETPOS)
            p->pos = clamp((int)wp, p->lo, p->hi);
        else if (msg == PBM_DELTAPOS)
            p->pos = clamp(p->pos + (int)wp, p->lo, p->hi);
        else
            p->pos = p->pos + p->step > p->hi ? p->lo + (p->pos + p->step - p->hi) % (p->hi - p->lo + 1)
                                              : p->pos + p->step;
        InvalidateRect(w, NULL, 0);
        return old;
    case PBM_SETSTEP:
        old = p->step;
        p->step = (int)wp;
        return old;
    case PBM_GETPOS:
        return p->pos;
    case PBM_SETBARCOLOR: {
        COLORREF o = p->bar;
        p->bar = (COLORREF)lp;
        InvalidateRect(w, NULL, 0);
        return (LRESULT)o;
    }
    }
    return DefWindowProcA(w, msg, wp, lp);
}

/* ------------------------------------------------------------ toolbar */

#define TB_ENABLEBUTTON     0x0401
#define TB_CHECKBUTTON      0x0402
#define TB_PRESSBUTTON      0x0403
#define TB_HIDEBUTTON       0x0404
#define TB_ISBUTTONENABLED  0x0409
#define TB_ISBUTTONCHECKED  0x040A
#define TB_ISBUTTONPRESSED  0x040B
#define TB_SETSTATE         0x0411
#define TB_GETSTATE         0x0412
#define TB_ADDBITMAP        0x0413
#define TB_ADDBUTTONSA      0x0414
#define TB_INSERTBUTTONA    0x0415
#define TB_DELETEBUTTON     0x0416
#define TB_GETBUTTON        0x0417
#define TB_BUTTONCOUNT      0x0418
#define TB_COMMANDTOINDEX   0x0419
#define TB_ADDSTRINGA       0x041C
#define TB_GETITEMRECT      0x041D
#define TB_BUTTONSTRUCTSIZE 0x041E
#define TB_SETBUTTONSIZE    0x041F
#define TB_SETBITMAPSIZE    0x0420
#define TB_AUTOSIZE         0x0421
#define TB_SETIMAGELIST     0x0430
#define TB_GETIMAGELIST     0x0431
#define TB_INSERTBUTTONW    0x0443
#define TB_ADDBUTTONSW      0x0444
#define TB_ADDSTRINGW       0x044D
#define TB_SETEXTENDEDSTYLE 0x0454
#define TB_GETEXTENDEDSTYLE 0x0455
#define TB_SETMAXTEXTROWS   0x043C

#define TBSTATE_CHECKED 0x01
#define TBSTATE_PRESSED 0x02
#define TBSTATE_ENABLED 0x04
#define TBSTATE_HIDDEN  0x08
#define BTNS_SEP        0x01
#define BTNS_CHECK      0x02
#define BTNS_GROUP      0x04
#define TBSTYLE_LIST    0x1000
#define BN_CLICKED      0

typedef struct {
    int iBitmap, idCommand;
    BYTE fsState, fsStyle, bReserved[6];
    ULONG_PTR dwData;
    LONG_PTR iString;
} TBBUTTON;

typedef struct { HANDLE hInst; ULONG_PTR nID; } TBADDBITMAP;

struct tbbtn { int image, id; BYTE state, style; ULONG_PTR data; char *text; };

struct toolbar {
    struct tbbtn *b;
    int n, cap;
    char **strings;
    int nstrings;
    HANDLE images;                               /* image list (own or the program's) */
    bool own_images;
    int bmp_cx, bmp_cy;
    int hot;                                     /* button being pressed with the mouse */
    DWORD ex_style;
};

static int tb_has_text(struct toolbar *t)
{
    for (int i = 0; i < t->n; i++)
        if (t->b[i].text && *t->b[i].text)
            return 1;
    return 0;
}

static int tb_btn_w(HWND w, struct toolbar *t, int i)
{
    struct tbbtn *b = &t->b[i];
    if (b->style & BTNS_SEP)
        return 8;
    bool list = GetWindowLongPtrA(w, GWL_STYLE) & TBSTYLE_LIST;
    int tw = b->text ? (int)strlen(b->text) * CHAR_W : 0;
    if (list)
        return t->bmp_cx + (tw ? tw + 6 : 0) + 10;
    int bw = t->bmp_cx + 8;
    return tw + 12 > bw ? tw + 12 : bw;
}

static int tb_height(HWND w, struct toolbar *t)
{
    bool list = GetWindowLongPtrA(w, GWL_STYLE) & TBSTYLE_LIST;
    return t->bmp_cy + 10 + (!list && tb_has_text(t) ? CHAR_H + 2 : 0);
}

static RECT tb_rect(HWND w, struct toolbar *t, int i)
{
    int x = 2;
    for (int k = 0; k < i; k++)
        if (!(t->b[k].state & TBSTATE_HIDDEN))
            x += tb_btn_w(w, t, k);
    return (RECT){ x, 2, x + tb_btn_w(w, t, i), 2 + tb_height(w, t) - 4 };
}

static int tb_hit(HWND w, struct toolbar *t, int x, int y)
{
    for (int i = 0; i < t->n; i++) {
        if (t->b[i].state & TBSTATE_HIDDEN)
            continue;
        RECT r = tb_rect(w, t, i);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return i;
    }
    return -1;
}

static int tb_index(struct toolbar *t, int id)
{
    for (int i = 0; i < t->n; i++)
        if (t->b[i].id == id && !(t->b[i].style & BTNS_SEP))
            return i;
    return -1;
}

static void tb_autosize(HWND w, struct toolbar *t)
{
    if (GetWindowLongPtrA(w, GWL_STYLE) & (CCS_NORESIZE | CCS_NOPARENTALIGN))
        return;
    RECT pr;
    HWND p = GetParent(w);
    if (p && GetClientRect(p, &pr))
        MoveWindow(w, 0, 0, pr.right, tb_height(w, t), 1);
}

static bool tb_add(struct toolbar *t, const TBBUTTON *src, int count, int at, bool wide)
{
    if (t->n + count > t->cap) {
        int cap = t->n + count + 8;
        struct tbbtn *nb = zalloc((size_t)cap * sizeof(*nb));
        if (!nb)
            return false;
        if (t->b)
            memcpy(nb, t->b, (size_t)t->n * sizeof(*nb));
        mfree(t->b);
        t->b = nb;
        t->cap = cap;
    }
    if (at < 0 || at > t->n)
        at = t->n;
    memmove(&t->b[at + count], &t->b[at], (size_t)(t->n - at) * sizeof(*t->b));
    for (int i = 0; i < count; i++) {
        struct tbbtn *b = &t->b[at + i];
        b->image = src[i].iBitmap;
        b->id = src[i].idCommand;
        b->state = src[i].fsState;
        b->style = src[i].fsStyle;
        b->data = src[i].dwData;
        LONG_PTR s = src[i].iString;
        if (s >= 0 && s < t->nstrings)
            b->text = dup_a(t->strings[s]);
        else if (s >= 0x10000)
            b->text = wide ? dup_w((const WCHAR *)s) : dup_a((const char *)s);
        else
            b->text = NULL;
    }
    t->n += count;
    return true;
}

/* TB_ADDSTRING: from a pointer (strings separated by 0, ending with 00). */
static int tb_add_strings(struct toolbar *t, LPARAM lp, bool wide)
{
    int first = t->nstrings;
    for (;;) {
        char *s = wide ? dup_w((const WCHAR *)lp) : dup_a((const char *)lp);
        if (!s || !*s) {
            mfree(s);
            break;
        }
        char **ns = zalloc((size_t)(t->nstrings + 1) * sizeof(char *));
        if (!ns) {
            mfree(s);
            break;
        }
        if (t->strings)
            memcpy(ns, t->strings, (size_t)t->nstrings * sizeof(char *));
        mfree(t->strings);
        t->strings = ns;
        t->strings[t->nstrings++] = s;
        size_t len = strlen(s) + 1;
        lp += (LPARAM)(wide ? len * 2 : len);
    }
    return first;
}

static void tb_paint(HWND w, struct toolbar *t)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT c;
    GetClientRect(w, &c);
    fill(dc, 0, 0, c.right, c.bottom, GetSysColor(COLOR_BTNFACE));
    line(dc, 0, c.bottom - 1, c.right, c.bottom - 1, GetSysColor(COLOR_BTNSHADOW));
    bool list = GetWindowLongPtrA(w, GWL_STYLE) & TBSTYLE_LIST;
    for (int i = 0; i < t->n; i++) {
        struct tbbtn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN)
            continue;
        RECT r = tb_rect(w, t, i);
        int bw = r.right - r.left, bh = r.bottom - r.top;
        if (b->style & BTNS_SEP) {
            line(dc, r.left + 3, r.top + 2, r.left + 3, r.bottom - 2, GetSysColor(COLOR_BTNSHADOW));
            line(dc, r.left + 4, r.top + 2, r.left + 4, r.bottom - 2, GetSysColor(COLOR_BTNHIGHLIGHT));
            continue;
        }
        bool down = (b->state & (TBSTATE_CHECKED | TBSTATE_PRESSED)) || t->hot == i;
        if (b->state & TBSTATE_CHECKED)
            fill(dc, r.left + 1, r.top + 1, bw - 2, bh - 2, GetSysColor(COLOR_BTNHIGHLIGHT));
        edge(dc, r.left, r.top, bw, bh, down);
        int off = down ? 1 : 0;
        bool enabled = b->state & TBSTATE_ENABLED;
        COLORREF tc = GetSysColor(enabled ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT);
        int ix = list ? r.left + 5 : r.left + (bw - t->bmp_cx) / 2, iy = r.top + 4;
        if (t->images && b->image >= 0)
            ImageList_Draw(t->images, b->image, dc, ix + off, iy + off, 0);
        if (b->text) {
            int tw = (int)strlen(b->text) * CHAR_W;
            int tx = list ? ix + t->bmp_cx + 6 : r.left + (bw - tw) / 2;
            int ty = list ? r.top + (bh - CHAR_H) / 2 : iy + t->bmp_cy + 2;
            text(dc, tx + off, ty + off, b->text, r.right - tx - 2, tc);
        }
    }
    EndPaint(w, &ps);
}

static LRESULT WINAPI toolbar_proc(HWND w, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct toolbar *t = state_of(w);
    if (!t && msg != WM_CREATE)
        return DefWindowProcA(w, msg, wp, lp);
    int i;
    switch (msg) {
    case WM_CREATE:
        t = state_new(w, sizeof(struct toolbar));
        if (!t)
            return -1;
        t->bmp_cx = t->bmp_cy = 16;
        t->hot = -1;
        tb_autosize(w, t);
        return 0;
    case WM_DESTROY:
        for (i = 0; i < t->n; i++)
            mfree(t->b[i].text);
        for (i = 0; i < t->nstrings; i++)
            mfree(t->strings[i]);
        mfree(t->strings);
        mfree(t->b);
        if (t->own_images)
            ImageList_Destroy(t->images);
        state_free(w);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        tb_paint(w, t);
        return 0;
    case WM_SIZE:
        tb_autosize(w, t);                       /* programs forward the parent's WM_SIZE */
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        i = tb_hit(w, t, lo16(lp), hi16(lp));
        if (i >= 0 && !(t->b[i].style & BTNS_SEP) && (t->b[i].state & TBSTATE_ENABLED)) {
            t->hot = i;
            SetCapture(w);
            InvalidateRect(w, NULL, 0);
        }
        return 0;
    case WM_LBUTTONUP:
        if (t->hot >= 0) {
            int was = t->hot;
            t->hot = -1;
            ReleaseCapture();
            InvalidateRect(w, NULL, 0);
            if (tb_hit(w, t, lo16(lp), hi16(lp)) == was) {
                struct tbbtn *b = &t->b[was];
                if (b->style & BTNS_CHECK) {
                    if ((b->style & BTNS_GROUP) == BTNS_GROUP) {
                        for (int k = 0; k < t->n; k++)
                            if ((t->b[k].style & (BTNS_CHECK | BTNS_GROUP)) ==
                                (BTNS_CHECK | BTNS_GROUP))
                                t->b[k].state &= (BYTE)~TBSTATE_CHECKED;
                        b->state |= TBSTATE_CHECKED;
                    } else {
                        b->state ^= TBSTATE_CHECKED;
                    }
                }
                HWND p = GetParent(w);
                if (p)
                    SendMessageA(p, WM_COMMAND, (WPARAM)(unsigned)b->id | (BN_CLICKED << 16),
                                 (LPARAM)w);
            }
        }
        return 0;
    case TB_BUTTONSTRUCTSIZE:
    case TB_SETMAXTEXTROWS:
        return 1;
    case TB_SETEXTENDEDSTYLE: {
        DWORD o = t->ex_style;
        t->ex_style = (DWORD)lp;
        return o;
    }
    case TB_GETEXTENDEDSTYLE:
        return t->ex_style;
    case TB_SETBITMAPSIZE:
        t->bmp_cx = (int)(lp & 0xFFFF);
        t->bmp_cy = (int)((lp >> 16) & 0xFFFF);
        return 1;
    case TB_SETBUTTONSIZE:
        return 1;                                /* sizes follow the bitmaps and texts */
    case TB_SETIMAGELIST: {
        HANDLE o = t->images;
        if (t->own_images)
            ImageList_Destroy(t->images), o = NULL;
        t->images = (HANDLE)lp;
        t->own_images = false;
        ImageList_GetIconSize(t->images, &t->bmp_cx, &t->bmp_cy);
        InvalidateRect(w, NULL, 0);
        return (LRESULT)o;
    }
    case TB_GETIMAGELIST:
        return (LRESULT)t->images;
    case TB_ADDBITMAP: {
        /* Standard images (HINST_COMMCTRL) are not available. Bitmaps use
         * light grey (192,192,192) as the transparent colour. */
        const TBADDBITMAP *ab = (const TBADDBITMAP *)lp;
        if (!ab || ab->hInst == (HANDLE)(LONG_PTR)-1)
            return -1;
        HANDLE bm = ab->hInst ? LoadBitmapA(ab->hInst, (const char *)ab->nID) : (HANDLE)ab->nID;
        if (!bm)
            return -1;
        if (!t->images) {
            t->images = ImageList_Create(t->bmp_cx, t->bmp_cy, 0, 8, 8);
            t->own_images = true;
        }
        int r = ImageList_AddMasked(t->images, bm, 0xC0C0C0);
        if (ab->hInst)
            DeleteObject(bm);
        return r;
    }
    case TB_ADDSTRINGA:
    case TB_ADDSTRINGW:
        if (wp)
            return -1;                           /* string resources: not supported */
        return tb_add_strings(t, lp, msg == TB_ADDSTRINGW);
    case TB_ADDBUTTONSA:
    case TB_ADDBUTTONSW:
        if (!tb_add(t, (const TBBUTTON *)lp, (int)wp, -1, msg == TB_ADDBUTTONSW))
            return 0;
        tb_autosize(w, t);
        InvalidateRect(w, NULL, 0);
        return 1;
    case TB_INSERTBUTTONA:
    case TB_INSERTBUTTONW:
        if (!tb_add(t, (const TBBUTTON *)lp, 1, (int)wp, msg == TB_INSERTBUTTONW))
            return 0;
        tb_autosize(w, t);
        InvalidateRect(w, NULL, 0);
        return 1;
    case TB_DELETEBUTTON:
        if ((int)wp < 0 || (int)wp >= t->n)
            return 0;
        mfree(t->b[wp].text);
        memmove(&t->b[wp], &t->b[wp + 1], (size_t)(t->n - (int)wp - 1) * sizeof(*t->b));
        t->n--;
        InvalidateRect(w, NULL, 0);
        return 1;
    case TB_BUTTONCOUNT:
        return t->n;
    case TB_COMMANDTOINDEX:
        return tb_index(t, (int)wp);
    case TB_GETBUTTON: {
        TBBUTTON *o = (TBBUTTON *)lp;
        if ((int)wp < 0 || (int)wp >= t->n || !o)
            return 0;
        memset(o, 0, sizeof(*o));
        o->iBitmap = t->b[wp].image;
        o->idCommand = t->b[wp].id;
        o->fsState = t->b[wp].state;
        o->fsStyle = t->b[wp].style;
        o->dwData = t->b[wp].data;
        o->iString = -1;
        return 1;
    }
    case TB_GETITEMRECT:
        if ((int)wp < 0 || (int)wp >= t->n || !lp)
            return 0;
        *(RECT *)lp = tb_rect(w, t, (int)wp);
        return 1;
    case TB_AUTOSIZE:
        tb_autosize(w, t);
        return 0;
    case TB_ENABLEBUTTON:
    case TB_CHECKBUTTON:
    case TB_PRESSBUTTON:
    case TB_HIDEBUTTON: {
        i = tb_index(t, (int)wp);
        if (i < 0)
            return 0;
        BYTE bit = msg == TB_ENABLEBUTTON ? TBSTATE_ENABLED : msg == TB_CHECKBUTTON ? TBSTATE_CHECKED
                 : msg == TB_PRESSBUTTON ? TBSTATE_PRESSED : TBSTATE_HIDDEN;
        if (lp & 0xFFFF)
            t->b[i].state |= bit;
        else
            t->b[i].state &= (BYTE)~bit;
        InvalidateRect(w, NULL, 0);
        return 1;
    }
    case TB_ISBUTTONENABLED:
    case TB_ISBUTTONCHECKED:
    case TB_ISBUTTONPRESSED:
        i = tb_index(t, (int)wp);
        if (i < 0)
            return -1;
        return (t->b[i].state & (msg == TB_ISBUTTONENABLED ? TBSTATE_ENABLED
                               : msg == TB_ISBUTTONCHECKED ? TBSTATE_CHECKED : TBSTATE_PRESSED)) != 0;
    case TB_GETSTATE:
        i = tb_index(t, (int)wp);
        return i < 0 ? -1 : t->b[i].state;
    case TB_SETSTATE:
        i = tb_index(t, (int)wp);
        if (i < 0)
            return 0;
        t->b[i].state = (BYTE)lp;
        InvalidateRect(w, NULL, 0);
        return 1;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

/* ------------------------------------------------------------ list view (report view) */

#define LVM_SETIMAGELIST   0x1003
#define LVM_GETITEMCOUNT   0x1004
#define LVM_GETITEMA       0x1005
#define LVM_SETITEMA       0x1006
#define LVM_INSERTITEMA    0x1007
#define LVM_DELETEITEM     0x1008
#define LVM_DELETEALLITEMS 0x1009
#define LVM_GETNEXTITEM    0x100C
#define LVM_ENSUREVISIBLE  0x1013
#define LVM_INSERTCOLUMNA  0x101B
#define LVM_DELETECOLUMN   0x101C
#define LVM_GETCOLUMNWIDTH 0x101D
#define LVM_SETCOLUMNWIDTH 0x101E
#define LVM_GETHEADER      0x101F
#define LVM_GETTOPINDEX    0x1027
#define LVM_GETCOUNTPERPAGE 0x1028
#define LVM_SETITEMSTATE   0x102B
#define LVM_GETITEMSTATE   0x102C
#define LVM_GETITEMTEXTA   0x102D
#define LVM_SETITEMTEXTA   0x102E
#define LVM_SORTITEMS      0x1030
#define LVM_GETSELECTEDCOUNT 0x1032
#define LVM_SETEXTENDEDLISTVIEWSTYLE 0x1036
#define LVM_GETEXTENDEDLISTVIEWSTYLE 0x1037
#define LVM_GETITEMW       0x104B
#define LVM_SETITEMW       0x104C
#define LVM_INSERTITEMW    0x104D
#define LVM_INSERTCOLUMNW  0x1061
#define LVM_GETITEMTEXTW   0x1073
#define LVM_SETITEMTEXTW   0x1074

#define LVIF_TEXT  0x01
#define LVIF_IMAGE 0x02
#define LVIF_PARAM 0x04
#define LVIF_STATE 0x08
#define LVIS_FOCUSED  0x01
#define LVIS_SELECTED 0x02
#define LVNI_FOCUSED  0x01
#define LVNI_SELECTED 0x02
#define LVS_SINGLESEL       0x0004
#define LVS_SHOWSELALWAYS   0x0008
#define LVS_SORTASCENDING   0x0010
#define LVS_NOCOLUMNHEADER  0x4000
#define LVSIL_SMALL 1
#define LVCF_FMT   0x01
#define LVCF_WIDTH 0x02
#define LVCF_TEXT  0x04
#define LVCFMT_RIGHT 0x0001

#define LVN_ITEMCHANGED  (-101)
#define LVN_COLUMNCLICK  (-108)
#define LVN_KEYDOWN      (-155)

#define LV_HEADER_H 20
#define LV_ROW_H    18

typedef struct {
    unsigned mask;
    int iItem, iSubItem;
    unsigned state, stateMask;
    void *pszText;
    int cchTextMax, iImage;
    LPARAM lParam;
    int iIndent;
} LVITEM_K;

typedef struct {
    unsigned mask;
    int fmt, cx;
    void *pszText;
    int cchTextMax, iSubItem;
} LVCOLUMN_K;

typedef struct {
    NMHDR hdr;
    int iItem, iSubItem;
    unsigned uNewState, uOldState, uChanged;
    POINT ptAction;
    LPARAM lParam;
    unsigned uKeyFlags;
} NMLISTVIEW_K;                                  /* NMLISTVIEW / NMITEMACTIVATE */

typedef struct { NMHDR hdr; uint16_t wVKey; unsigned flags; } NMLVKEYDOWN_K;

typedef int (WINAPI *PFNLVCOMPARE)(LPARAM, LPARAM, LPARAM);

struct lvitem { char **sub; int image; LPARAM param; unsigned state; };
struct lvcol { char *text; int cx, fmt; };

struct listview {
    struct lvitem *items;
    int n, cap;
    struct lvcol cols[16];
    int ncols;
    int top, focus, anchor;
    HANDLE small;
    DWORD ex_style;
    bool wide, has_focus;
};

static int lv_header_h(HWND w)
{
    return GetWindowLongPtrA(w, GWL_STYLE) & LVS_NOCOLUMNHEADER ? 0 : LV_HEADER_H;
}

static int lv_per_page(HWND w)
{
    RECT c;
    GetClientRect(w, &c);
    int n = (c.bottom - lv_header_h(w)) / LV_ROW_H;
    return n > 0 ? n : 1;
}

static void lv_free_item(struct listview *l, struct lvitem *it)
{
    if (!it->sub)
        return;
    for (int c = 0; c < l->ncols || c < 1; c++)
        mfree(it->sub[c]);
    mfree(it->sub);
}

static char **lv_new_subs(void)
{
    return zalloc(16 * sizeof(char *));
}

/* Sends LVN_ITEMCHANGED for a state change. */
static void lv_changed(HWND w, struct listview *l, int i, unsigned old)
{
    if (old == l->items[i].state)
        return;
    NMLISTVIEW_K nm;
    memset(&nm, 0, sizeof(nm));
    nm.iItem = i;
    nm.uNewState = l->items[i].state;
    nm.uOldState = old;
    nm.uChanged = LVIF_STATE;
    nm.lParam = l->items[i].param;
    nm.ptAction = (POINT){ -1, -1 };
    notify(w, &nm.hdr, LVN_ITEMCHANGED);
}

static void lv_set_state(HWND w, struct listview *l, int i, unsigned state, unsigned mask)
{
    if (i < 0 || i >= l->n)
        return;
    unsigned old = l->items[i].state;
    l->items[i].state = (old & ~mask) | (state & mask);
    if ((mask & LVIS_SELECTED) && (state & LVIS_SELECTED) &&
        (GetWindowLongPtrA(w, GWL_STYLE) & LVS_SINGLESEL))
        for (int k = 0; k < l->n; k++)
            if (k != i && (l->items[k].state & LVIS_SELECTED)) {
                unsigned o = l->items[k].state;
                l->items[k].state &= ~(unsigned)LVIS_SELECTED;
                lv_changed(w, l, k, o);
            }
    if ((mask & LVIS_FOCUSED) && (state & LVIS_FOCUSED)) {
        for (int k = 0; k < l->n; k++)
            if (k != i)
                l->items[k].state &= ~(unsigned)LVIS_FOCUSED;
        l->focus = i;
    }
    lv_changed(w, l, i, old);
    InvalidateRect(w, NULL, 0);
}

static void lv_ensure_visible(HWND w, struct listview *l, int i)
{
    int page = lv_per_page(w);
    if (i < l->top)
        l->top = i;
    else if (i >= l->top + page)
        l->top = i - page + 1;
    if (l->top < 0)
        l->top = 0;
    InvalidateRect(w, NULL, 0);
}

/* Click / keyboard selection: only item i selected and focused. */
static void lv_select_only(HWND w, struct listview *l, int i)
{
    for (int k = 0; k < l->n; k++)
        if (k != i && (l->items[k].state & LVIS_SELECTED)) {
            unsigned o = l->items[k].state;
            l->items[k].state &= ~(unsigned)LVIS_SELECTED;
            lv_changed(w, l, k, o);
        }
    lv_set_state(w, l, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    l->anchor = i;
    lv_ensure_visible(w, l, i);
}

static int lv_insert(HWND w, struct listview *l, const LVITEM_K *it, bool wide)
{
    if (!it || it->iSubItem != 0)
        return -1;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 32;
        struct lvitem *ni = zalloc((size_t)cap * sizeof(*ni));
        if (!ni)
            return -1;
        if (l->items)
            memcpy(ni, l->items, (size_t)l->n * sizeof(*ni));
        mfree(l->items);
        l->items = ni;
        l->cap = cap;
    }
    struct lvitem nw = { lv_new_subs(), -1, 0, 0 };
    if (!nw.sub)
        return -1;
    if (it->mask & LVIF_TEXT)
        nw.sub[0] = wide ? dup_w(it->pszText) : dup_a(it->pszText);
    if (it->mask & LVIF_IMAGE)
        nw.image = it->iImage;
    if (it->mask & LVIF_PARAM)
        nw.param = it->lParam;
    int at = it->iItem < 0 || it->iItem > l->n ? l->n : it->iItem;
    if (GetWindowLongPtrA(w, GWL_STYLE) & LVS_SORTASCENDING)
        for (at = 0; at < l->n && str_cmp(l->items[at].sub[0] ? l->items[at].sub[0] : "",
                                         nw.sub[0] ? nw.sub[0] : "") <= 0; at++)
            ;
    memmove(&l->items[at + 1], &l->items[at], (size_t)(l->n - at) * sizeof(*l->items));
    l->items[at] = nw;
    l->n++;
    if (l->focus >= at && l->n > 1)
        l->focus++;
    if (it->mask & LVIF_STATE)
        lv_set_state(w, l, at, it->state, it->stateMask);
    InvalidateRect(w, NULL, 0);
    return at;
}

static bool lv_set_item(HWND w, struct listview *l, const LVITEM_K *it, bool wide)
{
    if (!it || it->iItem < 0 || it->iItem >= l->n || it->iSubItem < 0 || it->iSubItem >= 16)
        return false;
    struct lvitem *x = &l->items[it->iItem];
    if (it->mask & LVIF_TEXT) {
        mfree(x->sub[it->iSubItem]);
        x->sub[it->iSubItem] = wide ? dup_w(it->pszText) : dup_a(it->pszText);
    }
    if (it->iSubItem == 0) {
        if (it->mask & LVIF_IMAGE)
            x->image = it->iImage;
        if (it->mask & LVIF_PARAM)
            x->param = it->lParam;
        if (it->mask & LVIF_STATE)
            lv_set_state(w, l, it->iItem, it->state, it->stateMask);
    }
    InvalidateRect(w, NULL, 0);
    return true;
}

static bool lv_get_item(struct listview *l, LVITEM_K *it, bool wide)
{
    if (!it || it->iItem < 0 || it->iItem >= l->n || it->iSubItem < 0 || it->iSubItem >= 16)
        return false;
    struct lvitem *x = &l->items[it->iItem];
    if (it->mask & LVIF_TEXT)
        copy_out(x->sub[it->iSubItem], it->pszText, it->cchTextMax, wide);
    if (it->mask & LVIF_IMAGE)
        it->iImage = x->image;
    if (it->mask & LVIF_PARAM)
        it->lParam = x->param;
    if (it->mask & LVIF_STATE)
        it->state = x->state & it->stateMask;
    return true;
}

static void lv_paint(HWND w, struct listview *l)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT c;
    GetClientRect(w, &c);
    fill(dc, 0, 0, c.right, c.bottom, GetSysColor(COLOR_WINDOW));
    int hh = lv_header_h(w);
    bool show_sel = l->has_focus || (GetWindowLongPtrA(w, GWL_STYLE) & LVS_SHOWSELALWAYS);
    int x = 0;
    for (int k = 0; k < l->ncols; k++) {
        int cw = l->cols[k].cx;
        if (hh) {
            fill(dc, x, 0, cw, hh, GetSysColor(COLOR_BTNFACE));
            edge(dc, x, 0, cw, hh, false);
            text(dc, x + 5, 2, l->cols[k].text, cw - 10, GetSysColor(COLOR_WINDOWTEXT));
        }
        x += cw;
    }
    if (hh && x < c.right)
        fill(dc, x, 0, c.right - x, hh, GetSysColor(COLOR_BTNFACE));
    int page = lv_per_page(w);
    for (int r = 0; r < page && l->top + r < l->n; r++) {
        int i = l->top + r, y = hh + r * LV_ROW_H;
        struct lvitem *it = &l->items[i];
        bool sel = it->state & LVIS_SELECTED;
        COLORREF tc = GetSysColor(COLOR_WINDOWTEXT);
        int row_w = x < c.right ? x : c.right;
        if (sel) {
            fill(dc, 0, y, row_w, LV_ROW_H,
                 show_sel ? GetSysColor(COLOR_HIGHLIGHT) : GetSysColor(COLOR_BTNFACE));
            if (show_sel)
                tc = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
        if (l->has_focus && i == l->focus) {
            COLORREF fc = GetSysColor(COLOR_GRAYTEXT);
            line(dc, 0, y, row_w - 1, y, fc);
            line(dc, 0, y + LV_ROW_H - 1, row_w - 1, y + LV_ROW_H - 1, fc);
        }
        int cx = 0;
        for (int k = 0; k < l->ncols || (k == 0 && !l->ncols); k++) {
            int cw = l->ncols ? l->cols[k].cx : c.right, tx = cx + 4;
            if (k == 0 && l->small && it->image >= 0) {
                ImageList_Draw(l->small, it->image, dc, cx + 2, y + 1, 0);
                tx += 18;
            }
            const char *s = it->sub[k];
            if (s && l->ncols && (l->cols[k].fmt & LVCFMT_RIGHT)) {
                int tw = (int)strlen(s) * CHAR_W;
                if (tw < cw - 8)
                    tx = cx + cw - 4 - tw;
            }
            text(dc, tx, y + 1, s, cx + cw - tx - 4, tc);
            cx += cw;
        }
    }
    /* A scroll indicator when not everything fits. */
    if (l->n > page) {
        int th = c.bottom - hh, bar = th * page / l->n, pos = th * l->top / l->n;
        if (bar < 8)
            bar = 8;
        fill(dc, c.right - 6, hh, 6, th, GetSysColor(COLOR_BTNFACE));
        fill(dc, c.right - 5, hh + pos, 4, bar, GetSysColor(COLOR_BTNSHADOW));
    }
    EndPaint(w, &ps);
}

static int lv_hit(HWND w, struct listview *l, int x, int y, int *col)
{
    int hh = lv_header_h(w);
    if (y < hh) {
        int cx = 0;
        for (int k = 0; k < l->ncols; k++) {
            if (x >= cx && x < cx + l->cols[k].cx) {
                *col = k;
                return -2;                       /* the header */
            }
            cx += l->cols[k].cx;
        }
        return -1;
    }
    int i = l->top + (y - hh) / LV_ROW_H;
    return i < l->n ? i : -1;
}

static void lv_activate(HWND w, struct listview *l, int i, int code, int x, int y)
{
    NMLISTVIEW_K nm;
    memset(&nm, 0, sizeof(nm));
    nm.iItem = i;
    nm.ptAction = (POINT){ x, y };
    if (i >= 0)
        nm.lParam = l->items[i].param;
    notify(w, &nm.hdr, code);
}

/* Sort with the program's comparison of item lParams (LVM_SORTITEMS). */
static void lv_sort(struct listview *l, PFNLVCOMPARE cmp, LPARAM data)
{
    for (int i = 1; i < l->n; i++) {             /* stable insertion sort */
        struct lvitem x = l->items[i];
        int j = i - 1;
        while (j >= 0 && cmp(l->items[j].param, x.param, data) > 0) {
            l->items[j + 1] = l->items[j];
            j--;
        }
        l->items[j + 1] = x;
    }
    l->focus = -1;
    for (int i = 0; i < l->n; i++)
        if (l->items[i].state & LVIS_FOCUSED)
            l->focus = i;
}

static LRESULT WINAPI listview_proc(HWND w, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct listview *l = state_of(w);
    if (!l && msg != WM_CREATE)
        return DefWindowProcA(w, msg, wp, lp);
    int i, col = 0;
    bool wide = false;
    switch (msg) {
    case WM_CREATE:
        l = state_new(w, sizeof(struct listview));
        if (!l)
            return -1;
        l->focus = -1;
        return 0;
    case WM_DESTROY:
        for (i = 0; i < l->n; i++)
            lv_free_item(l, &l->items[i]);
        for (i = 0; i < l->ncols; i++)
            mfree(l->cols[i].text);
        mfree(l->items);
        state_free(w);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        lv_paint(w, l);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        l->has_focus = msg == WM_SETFOCUS;
        InvalidateRect(w, NULL, 0);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(w);
        l->has_focus = true;
        i = lv_hit(w, l, lo16(lp), hi16(lp), &col);
        if (i == -2) {
            if (msg == WM_LBUTTONDOWN) {
                NMLISTVIEW_K nm;
                memset(&nm, 0, sizeof(nm));
                nm.iItem = -1;
                nm.iSubItem = col;
                notify(w, &nm.hdr, LVN_COLUMNCLICK);
            }
            return 0;
        }
        if (i >= 0) {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (ctrl && !(GetWindowLongPtrA(w, GWL_STYLE) & LVS_SINGLESEL))
                lv_set_state(w, l, i, (l->items[i].state ^ LVIS_SELECTED) | LVIS_FOCUSED,
                             LVIS_SELECTED | LVIS_FOCUSED);
            else
                lv_select_only(w, l, i);
        }
        lv_activate(w, l, i, msg == WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_CLICK, lo16(lp), hi16(lp));
        return 0;
    case WM_KEYDOWN: {
        NMLVKEYDOWN_K kd;
        memset(&kd, 0, sizeof(kd));
        kd.wVKey = (uint16_t)wp;
        notify(w, &kd.hdr, LVN_KEYDOWN);
        if (!l->n)
            return 0;
        int f = l->focus < 0 ? 0 : l->focus, page = lv_per_page(w), to = f;
        switch (wp) {
        case VK_UP:    to = f - 1; break;
        case VK_DOWN:  to = l->focus < 0 ? 0 : f + 1; break;
        case VK_HOME:  to = 0; break;
        case VK_END:   to = l->n - 1; break;
        case VK_PRIOR: to = f - page; break;
        case VK_NEXT:  to = f + page; break;
        case VK_RETURN:
            lv_activate(w, l, l->focus, NM_RETURN, 0, 0);
            return 0;
        default:
            return 0;
        }
        lv_select_only(w, l, clamp(to, 0, l->n - 1));
        return 0;
    }
    case LVM_SETIMAGELIST: {
        HANDLE o = l->small;
        if (wp == LVSIL_SMALL) {
            l->small = (HANDLE)lp;
            InvalidateRect(w, NULL, 0);
            return (LRESULT)o;
        }
        return 0;
    }
    case LVM_GETITEMCOUNT:
        return l->n;
    case LVM_INSERTCOLUMNW:
        wide = true;
        /* fall through */
    case LVM_INSERTCOLUMNA: {
        const LVCOLUMN_K *c = (const LVCOLUMN_K *)lp;
        if (!c || l->ncols == 16)
            return -1;
        int at = (int)wp > l->ncols ? l->ncols : (int)wp;
        memmove(&l->cols[at + 1], &l->cols[at], (size_t)(l->ncols - at) * sizeof(l->cols[0]));
        l->cols[at].text = (c->mask & LVCF_TEXT) ? (wide ? dup_w(c->pszText) : dup_a(c->pszText))
                                                 : dup_a("");
        l->cols[at].cx = (c->mask & LVCF_WIDTH) ? c->cx : 100;
        l->cols[at].fmt = (c->mask & LVCF_FMT) ? c->fmt : 0;
        for (i = 0; i < l->n; i++) {             /* subitems move with their column */
            mfree(l->items[i].sub[15]);
            memmove(&l->items[i].sub[at + 1], &l->items[i].sub[at],
                    (size_t)(15 - at) * sizeof(char *));
            l->items[i].sub[at] = NULL;
        }
        l->ncols++;
        InvalidateRect(w, NULL, 0);
        return at;
    }
    case LVM_DELETECOLUMN:
        if ((int)wp < 0 || (int)wp >= l->ncols)
            return 0;
        mfree(l->cols[wp].text);
        memmove(&l->cols[wp], &l->cols[wp + 1], (size_t)(l->ncols - (int)wp - 1) * sizeof(l->cols[0]));
        l->ncols--;
        InvalidateRect(w, NULL, 0);
        return 1;
    case LVM_GETCOLUMNWIDTH:
        return (int)wp >= 0 && (int)wp < l->ncols ? l->cols[wp].cx : 0;
    case LVM_SETCOLUMNWIDTH:
        if ((int)wp < 0 || (int)wp >= l->ncols)
            return 0;
        l->cols[wp].cx = (int)(short)(lp & 0xFFFF) > 0 ? (int)(short)(lp & 0xFFFF) : 100;
        InvalidateRect(w, NULL, 0);
        return 1;
    case LVM_GETHEADER:
        return 0;                                /* no separate header control */
    case LVM_INSERTITEMW:
        l->wide = true;
        return lv_insert(w, l, (const LVITEM_K *)lp, true);
    case LVM_INSERTITEMA:
        return lv_insert(w, l, (const LVITEM_K *)lp, false);
    case LVM_SETITEMW:
        return lv_set_item(w, l, (const LVITEM_K *)lp, true);
    case LVM_SETITEMA:
        return lv_set_item(w, l, (const LVITEM_K *)lp, false);
    case LVM_GETITEMW:
        return lv_get_item(l, (LVITEM_K *)lp, true);
    case LVM_GETITEMA:
        return lv_get_item(l, (LVITEM_K *)lp, false);
    case LVM_SETITEMTEXTW:
    case LVM_SETITEMTEXTA: {
        LVITEM_K it = *(const LVITEM_K *)lp;
        it.iItem = (int)wp;
        it.mask = LVIF_TEXT;
        return lv_set_item(w, l, &it, msg == LVM_SETITEMTEXTW);
    }
    case LVM_GETITEMTEXTW:
    case LVM_GETITEMTEXTA: {
        LVITEM_K *it = (LVITEM_K *)lp;
        if (!it || (int)wp < 0 || (int)wp >= l->n || it->iSubItem < 0 || it->iSubItem >= 16)
            return 0;
        return copy_out(l->items[wp].sub[it->iSubItem], it->pszText, it->cchTextMax,
                        msg == LVM_GETITEMTEXTW);
    }
    case LVM_DELETEITEM:
        if ((int)wp < 0 || (int)wp >= l->n)
            return 0;
        lv_free_item(l, &l->items[wp]);
        memmove(&l->items[wp], &l->items[wp + 1], (size_t)(l->n - (int)wp - 1) * sizeof(*l->items));
        l->n--;
        if (l->focus >= (int)wp)
            l->focus = l->focus == (int)wp ? -1 : l->focus - 1;
        if (l->top > 0 && l->top >= l->n)
            l->top = l->n - 1;
        InvalidateRect(w, NULL, 0);
        return 1;
    case LVM_DELETEALLITEMS:
        for (i = 0; i < l->n; i++)
            lv_free_item(l, &l->items[i]);
        l->n = 0;
        l->top = 0;
        l->focus = -1;
        InvalidateRect(w, NULL, 0);
        return 1;
    case LVM_GETNEXTITEM:
        for (i = (int)wp + 1; i < l->n; i++) {
            unsigned want = (unsigned)lp & (LVNI_SELECTED | LVNI_FOCUSED);
            if ((l->items[i].state & want) == want)
                return i;
        }
        return -1;
    case LVM_GETSELECTEDCOUNT: {
        int n = 0;
        for (i = 0; i < l->n; i++)
            n += (l->items[i].state & LVIS_SELECTED) != 0;
        return n;
    }
    case LVM_SETITEMSTATE: {
        const LVITEM_K *it = (const LVITEM_K *)lp;
        if (!it)
            return 0;
        if ((int)wp == -1) {
            for (i = 0; i < l->n; i++)
                lv_set_state(w, l, i, it->state, it->stateMask);
            return 1;
        }
        if ((int)wp < 0 || (int)wp >= l->n)
            return 0;
        lv_set_state(w, l, (int)wp, it->state, it->stateMask);
        return 1;
    }
    case LVM_GETITEMSTATE:
        return (int)wp >= 0 && (int)wp < l->n ? (LRESULT)(l->items[wp].state & (unsigned)lp) : 0;
    case LVM_ENSUREVISIBLE:
        if ((int)wp >= 0 && (int)wp < l->n)
            lv_ensure_visible(w, l, (int)wp);
        return 1;
    case LVM_GETTOPINDEX:
        return l->top;
    case LVM_GETCOUNTPERPAGE:
        return lv_per_page(w);
    case LVM_SORTITEMS:
        if (!lp)
            return 0;
        lv_sort(l, (PFNLVCOMPARE)lp, (LPARAM)wp);
        InvalidateRect(w, NULL, 0);
        return 1;
    case LVM_SETEXTENDEDLISTVIEWSTYLE: {
        DWORD o = l->ex_style;
        l->ex_style = wp ? (l->ex_style & ~(DWORD)wp) | ((DWORD)lp & (DWORD)wp) : (DWORD)lp;
        return o;
    }
    case LVM_GETEXTENDEDLISTVIEWSTYLE:
        return l->ex_style;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

/* ------------------------------------------------------------ tree view */

#define TVM_INSERTITEMA   0x1100
#define TVM_DELETEITEM    0x1101
#define TVM_EXPAND        0x1102
#define TVM_GETCOUNT      0x1105
#define TVM_GETINDENT     0x1106
#define TVM_SETIMAGELIST  0x1109
#define TVM_GETNEXTITEM   0x110A
#define TVM_SELECTITEM    0x110B
#define TVM_GETITEMA      0x110C
#define TVM_SETITEMA      0x110D
#define TVM_GETVISIBLECOUNT 0x1110
#define TVM_SORTCHILDREN  0x1113
#define TVM_ENSUREVISIBLE 0x1114
#define TVM_INSERTITEMW   0x1132
#define TVM_GETITEMW      0x113E
#define TVM_SETITEMW      0x113F

#define TVIF_TEXT          0x01
#define TVIF_IMAGE         0x02
#define TVIF_PARAM         0x04
#define TVIF_STATE         0x08
#define TVIF_HANDLE        0x10
#define TVIF_SELECTEDIMAGE 0x20
#define TVIF_CHILDREN      0x40
#define TVIS_SELECTED      0x02
#define TVIS_EXPANDED      0x20
#define TVE_COLLAPSE 1
#define TVE_EXPAND   2
#define TVE_TOGGLE   3
#define TVGN_ROOT     0
#define TVGN_NEXT     1
#define TVGN_PREVIOUS 2
#define TVGN_PARENT   3
#define TVGN_CHILD    4
#define TVGN_FIRSTVISIBLE 5
#define TVGN_NEXTVISIBLE  6
#define TVGN_PREVIOUSVISIBLE 7
#define TVGN_CARET    9
#define TVC_UNKNOWN    0
#define TVC_BYMOUSE    1
#define TVC_BYKEYBOARD 2
#define TVS_HASBUTTONS   0x0001
#define TVS_HASLINES     0x0002
#define TVS_LINESATROOT  0x0004
#define TVSIL_NORMAL 0

#define TVN_SELCHANGINGA    (-401)
#define TVN_SELCHANGEDA     (-402)
#define TVN_ITEMEXPANDINGA  (-405)
#define TVN_ITEMEXPANDEDA   (-406)
#define TVN_SELCHANGINGW    (-450)
#define TVN_SELCHANGEDW     (-451)
#define TVN_ITEMEXPANDINGW  (-454)
#define TVN_ITEMEXPANDEDW   (-455)

#define TV_ROW_H  18
#define TV_INDENT 19

#define TVI_ROOT  ((struct tnode *)(LONG_PTR)-0x10000)
#define TVI_FIRST ((struct tnode *)(LONG_PTR)-0xFFFF)
#define TVI_LAST  ((struct tnode *)(LONG_PTR)-0xFFFE)
#define TVI_SORT  ((struct tnode *)(LONG_PTR)-0xFFFD)

typedef struct {
    unsigned mask;
    void *hItem;
    unsigned state, stateMask;
    void *pszText;
    int cchTextMax, iImage, iSelectedImage, cChildren;
    LPARAM lParam;
} TVITEM_K;

typedef struct { void *hParent, *hInsertAfter; TVITEM_K item; } TVINSERTSTRUCT_K;

typedef struct {
    NMHDR hdr;
    unsigned action;
    TVITEM_K itemOld, itemNew;
    POINT ptDrag;
} NMTREEVIEW_K;

#define TNODE_MAGIC 0x544E4F44u                    /* "TNOD" */

struct tnode {
    uint32_t magic;
    char *text;
    int image, selimage, children;               /* children: cChildren (-1 = callback) */
    LPARAM param;
    unsigned state;
    struct tnode *parent, *first, *last, *next, *prev;
};

struct treeview {
    struct tnode root;                           /* invisible; its children are the roots */
    struct tnode *caret;
    int count, top;
    HANDLE images;
    bool wide, has_focus;
};

static struct tnode *tn_of(struct treeview *t, void *h)
{
    struct tnode *n = h;
    if (h == TVI_ROOT)
        return &t->root;
    return n && n->magic == TNODE_MAGIC ? n : NULL;
}

static bool tn_expanded(struct tnode *n) { return n->state & TVIS_EXPANDED; }
static bool tn_has_kids(struct tnode *n) { return n->first || n->children != 0; }

/* Visible nodes in order (depth-first through expanded nodes). */
static struct tnode *tn_next_visible(struct tnode *n)
{
    if (n->first && tn_expanded(n))
        return n->first;
    while (n && !n->next)
        n = n->parent && n->parent->parent ? n->parent : NULL;
    return n ? n->next : NULL;
}

static struct tnode *tn_first_root(struct treeview *t) { return t->root.first; }

static int tn_depth(struct tnode *n)
{
    int d = 0;
    while (n->parent && n->parent->parent) {
        d++;
        n = n->parent;
    }
    return d;
}

static int tn_visible_index(struct treeview *t, struct tnode *target)
{
    int i = 0;
    for (struct tnode *n = tn_first_root(t); n; n = tn_next_visible(n), i++)
        if (n == target)
            return i;
    return -1;
}

static struct tnode *tn_visible_at(struct treeview *t, int idx)
{
    struct tnode *n = tn_first_root(t);
    while (n && idx-- > 0)
        n = tn_next_visible(n);
    return n;
}

static int tn_visible_count(struct treeview *t)
{
    int i = 0;
    for (struct tnode *n = tn_first_root(t); n; n = tn_next_visible(n))
        i++;
    return i;
}

static void tn_unlink(struct tnode *n)
{
    struct tnode *p = n->parent;
    if (n->prev)
        n->prev->next = n->next;
    else
        p->first = n->next;
    if (n->next)
        n->next->prev = n->prev;
    else
        p->last = n->prev;
    n->next = n->prev = NULL;
}

static void tn_free(struct treeview *t, struct tnode *n)
{
    while (n->first) {
        struct tnode *c = n->first;
        tn_unlink(c);
        tn_free(t, c);
    }
    if (n == &t->root)
        return;
    if (t->caret == n)
        t->caret = NULL;
    n->magic = 0;
    mfree(n->text);
    mfree(n);
    t->count--;
}

static void tn_fill_item(struct tnode *n, TVITEM_K *it)
{
    memset(it, 0, sizeof(*it));
    if (!n)
        return;
    it->mask = TVIF_HANDLE | TVIF_STATE | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
    it->hItem = n;
    it->state = n->state;
    it->stateMask = 0xFFFF;
    it->lParam = n->param;
    it->iImage = n->image;
    it->iSelectedImage = n->selimage;
}

static LRESULT tv_notify(HWND w, struct treeview *t, int code_a, int code_w, unsigned action,
                         struct tnode *old, struct tnode *nw)
{
    NMTREEVIEW_K nm;
    memset(&nm, 0, sizeof(nm));
    nm.action = action;
    tn_fill_item(old, &nm.itemOld);
    tn_fill_item(nw, &nm.itemNew);
    return notify(w, &nm.hdr, t->wide ? code_w : code_a);
}

static void tv_ensure_visible(HWND w, struct treeview *t, struct tnode *n)
{
    for (struct tnode *p = n->parent; p && p != &t->root; p = p->parent)
        p->state |= TVIS_EXPANDED;
    RECT c;
    GetClientRect(w, &c);
    int page = c.bottom / TV_ROW_H, i = tn_visible_index(t, n);
    if (page < 1)
        page = 1;
    if (i < t->top)
        t->top = i;
    else if (i >= t->top + page)
        t->top = i - page + 1;
    if (t->top < 0)
        t->top = 0;
    InvalidateRect(w, NULL, 0);
}

static bool tv_select(HWND w, struct treeview *t, struct tnode *n, unsigned action)
{
    if (n == t->caret)
        return true;
    if (tv_notify(w, t, TVN_SELCHANGINGA, TVN_SELCHANGINGW, action, t->caret, n))
        return false;                            /* the program refused */
    struct tnode *old = t->caret;
    if (old)
        old->state &= ~(unsigned)TVIS_SELECTED;
    t->caret = n;
    if (n) {
        n->state |= TVIS_SELECTED;
        tv_ensure_visible(w, t, n);
    }
    tv_notify(w, t, TVN_SELCHANGEDA, TVN_SELCHANGEDW, action, old, n);
    InvalidateRect(w, NULL, 0);
    return true;
}

static bool tv_expand(HWND w, struct treeview *t, struct tnode *n, unsigned how)
{
    if (!n || n == &t->root)
        return false;
    how &= 3;
    bool open = tn_expanded(n);
    bool want = how == TVE_TOGGLE ? !open : how == TVE_EXPAND;
    if (want == open)
        return true;
    unsigned action = want ? TVE_EXPAND : TVE_COLLAPSE;
    /* Programs fill in children on TVN_ITEMEXPANDING (non-zero: refuse). */
    if (tv_notify(w, t, TVN_ITEMEXPANDINGA, TVN_ITEMEXPANDINGW, action, NULL, n))
        return false;
    if (want)
        n->state |= TVIS_EXPANDED;
    else
        n->state &= ~(unsigned)TVIS_EXPANDED;
    if (!want && t->caret) {                     /* the caret may not hide in a collapsed branch */
        for (struct tnode *p = t->caret->parent; p; p = p->parent)
            if (p == n) {
                tv_select(w, t, n, TVC_UNKNOWN);
                break;
            }
    }
    int vis = tn_visible_count(t);
    if (t->top >= vis)
        t->top = vis > 0 ? vis - 1 : 0;
    tv_notify(w, t, TVN_ITEMEXPANDEDA, TVN_ITEMEXPANDEDW, action, NULL, n);
    InvalidateRect(w, NULL, 0);
    return true;
}

static struct tnode *tv_insert(HWND w, struct treeview *t, const TVINSERTSTRUCT_K *is, bool wide)
{
    if (!is)
        return NULL;
    struct tnode *parent = is->hParent ? tn_of(t, is->hParent) : &t->root;
    if (!parent)
        return NULL;
    struct tnode *n = zalloc(sizeof(*n));
    if (!n)
        return NULL;
    const TVITEM_K *it = &is->item;
    n->magic = TNODE_MAGIC;
    n->text = (it->mask & TVIF_TEXT) ? (wide ? dup_w(it->pszText) : dup_a(it->pszText)) : dup_a("");
    n->image = (it->mask & TVIF_IMAGE) ? it->iImage : 0;
    n->selimage = (it->mask & TVIF_SELECTEDIMAGE) ? it->iSelectedImage : n->image;
    n->children = (it->mask & TVIF_CHILDREN) ? it->cChildren : 0;
    n->param = (it->mask & TVIF_PARAM) ? it->lParam : 0;
    n->state = (it->mask & TVIF_STATE) ? (it->state & it->stateMask & ~(unsigned)TVIS_SELECTED) : 0;
    n->parent = parent;
    struct tnode *after = is->hInsertAfter;
    if (after == TVI_SORT) {
        after = NULL;                            /* insert before the first larger one */
        for (struct tnode *c = parent->first; c && str_cmp(c->text, n->text) <= 0; c = c->next)
            after = c;
        if (!after)
            after = TVI_FIRST;
    }
    if (after == TVI_FIRST || (!parent->first && after != TVI_LAST)) {
        n->next = parent->first;
        if (parent->first)
            parent->first->prev = n;
        else
            parent->last = n;
        parent->first = n;
    } else {
        struct tnode *a = after == TVI_LAST || !tn_of(t, after) || tn_of(t, after)->parent != parent
                              ? parent->last : tn_of(t, after);
        n->prev = a;
        n->next = a ? a->next : NULL;
        if (a)
            a->next = n;
        else
            parent->first = n;
        if (n->next)
            n->next->prev = n;
        else
            parent->last = n;
    }
    t->count++;
    InvalidateRect(w, NULL, 0);
    return n;
}

static void tv_paint(HWND w, struct treeview *t)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT c;
    GetClientRect(w, &c);
    fill(dc, 0, 0, c.right, c.bottom, GetSysColor(COLOR_WINDOW));
    DWORD style = (DWORD)GetWindowLongPtrA(w, GWL_STYLE);
    int root_off = (style & TVS_LINESATROOT) ? TV_INDENT : 0;
    COLORREF lc = GetSysColor(COLOR_BTNSHADOW);
    int row = 0;
    struct tnode *n = tn_visible_at(t, t->top);
    for (; n && row * TV_ROW_H < c.bottom; n = tn_next_visible(n), row++) {
        int y = row * TV_ROW_H, x = 2 + root_off + tn_depth(n) * TV_INDENT;
        int bx = x - TV_INDENT + 5, by = y + (TV_ROW_H - 9) / 2;
        if ((style & TVS_HASLINES) && (n->parent != &t->root || root_off)) {
            line(dc, bx + 4, y + TV_ROW_H / 2, x - 1, y + TV_ROW_H / 2, lc);
            line(dc, bx + 4, y, bx + 4, n->next ? y + TV_ROW_H : y + TV_ROW_H / 2, lc);
        }
        if ((style & TVS_HASBUTTONS) && tn_has_kids(n) && (n->parent != &t->root || root_off)) {
            fill(dc, bx, by, 9, 9, GetSysColor(COLOR_WINDOW));
            edge(dc, bx, by, 9, 9, false);
            line(dc, bx + 2, by + 4, bx + 7, by + 4, GetSysColor(COLOR_WINDOWTEXT));
            if (!tn_expanded(n))
                line(dc, bx + 4, by + 2, bx + 4, by + 7, GetSysColor(COLOR_WINDOWTEXT));
        }
        int tx = x;
        if (t->images) {
            ImageList_Draw(t->images, n == t->caret ? n->selimage : n->image, dc, x, y + 1, 0);
            tx += 18;
        }
        int tw = (int)strlen(n->text) * CHAR_W;
        COLORREF tc = GetSysColor(COLOR_WINDOWTEXT);
        if (n == t->caret) {
            fill(dc, tx - 2, y + 1, tw + 4, TV_ROW_H - 2,
                 t->has_focus ? GetSysColor(COLOR_HIGHLIGHT) : GetSysColor(COLOR_BTNFACE));
            if (t->has_focus)
                tc = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
        text(dc, tx, y + 1, n->text, c.right - tx, tc);
    }
    EndPaint(w, &ps);
}

static LRESULT tv_get_item(struct treeview *t, TVITEM_K *it, bool wide)
{
    struct tnode *n = it ? tn_of(t, it->hItem) : NULL;
    if (!n || n == &t->root)
        return 0;
    if (it->mask & TVIF_TEXT)
        copy_out(n->text, it->pszText, it->cchTextMax, wide);
    if (it->mask & TVIF_IMAGE)
        it->iImage = n->image;
    if (it->mask & TVIF_SELECTEDIMAGE)
        it->iSelectedImage = n->selimage;
    if (it->mask & TVIF_PARAM)
        it->lParam = n->param;
    if (it->mask & TVIF_STATE)
        it->state = n->state & it->stateMask;
    if (it->mask & TVIF_CHILDREN)
        it->cChildren = n->first ? 1 : n->children;
    return 1;
}

static LRESULT tv_set_item(HWND w, struct treeview *t, const TVITEM_K *it, bool wide)
{
    struct tnode *n = it ? tn_of(t, it->hItem) : NULL;
    if (!n || n == &t->root)
        return 0;
    if (it->mask & TVIF_TEXT) {
        mfree(n->text);
        n->text = wide ? dup_w(it->pszText) : dup_a(it->pszText);
    }
    if (it->mask & TVIF_IMAGE)
        n->image = it->iImage;
    if (it->mask & TVIF_SELECTEDIMAGE)
        n->selimage = it->iSelectedImage;
    if (it->mask & TVIF_PARAM)
        n->param = it->lParam;
    if (it->mask & TVIF_CHILDREN)
        n->children = it->cChildren;
    if (it->mask & TVIF_STATE)
        n->state = (n->state & ~(it->stateMask & ~(unsigned)TVIS_SELECTED)) |
                   (it->state & it->stateMask & ~(unsigned)TVIS_SELECTED);
    InvalidateRect(w, NULL, 0);
    return 1;
}

static void tv_sort_children(struct tnode *p)
{
    for (bool swapped = true; swapped;) {
        swapped = false;
        for (struct tnode *a = p->first; a && a->next; a = a->next) {
            struct tnode *b = a->next;
            if (str_cmp(a->text, b->text) > 0) {
                tn_unlink(b);                    /* move b before a */
                b->prev = a->prev;
                b->next = a;
                if (a->prev)
                    a->prev->next = b;
                else
                    p->first = b;
                a->prev = b;
                swapped = true;
                break;
            }
        }
    }
}

static LRESULT WINAPI treeview_proc(HWND w, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct treeview *t = state_of(w);
    if (!t && msg != WM_CREATE)
        return DefWindowProcA(w, msg, wp, lp);
    struct tnode *n;
    switch (msg) {
    case WM_CREATE:
        t = state_new(w, sizeof(struct treeview));
        if (!t)
            return -1;
        t->root.magic = TNODE_MAGIC;
        t->root.state = TVIS_EXPANDED;
        return 0;
    case WM_DESTROY:
        tn_free(t, &t->root);
        state_free(w);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        tv_paint(w, t);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        t->has_focus = msg == WM_SETFOCUS;
        InvalidateRect(w, NULL, 0);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        SetFocus(w);
        t->has_focus = true;
        n = tn_visible_at(t, t->top + hi16(lp) / TV_ROW_H);
        NMHDR h;
        if (!n) {
            notify(w, &h, msg == WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_CLICK);
            return 0;
        }
        DWORD style = (DWORD)GetWindowLongPtrA(w, GWL_STYLE);
        int root_off = (style & TVS_LINESATROOT) ? TV_INDENT : 0;
        int x = 2 + root_off + tn_depth(n) * TV_INDENT, bx = x - TV_INDENT + 5;
        if (lo16(lp) >= bx - 2 && lo16(lp) < bx + 11 && tn_has_kids(n) && msg == WM_LBUTTONDOWN) {
            tv_expand(w, t, n, TVE_TOGGLE);      /* the [+] / [-] button */
            return 0;
        }
        if (notify(w, &h, msg == WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_CLICK))
            return 0;                            /* handled by the program */
        tv_select(w, t, n, TVC_BYMOUSE);
        if (msg == WM_LBUTTONDBLCLK)
            tv_expand(w, t, n, TVE_TOGGLE);
        return 0;
    }
    case WM_KEYDOWN: {
        struct tnode *c = t->caret;
        if (!c) {
            if (tn_first_root(t))
                tv_select(w, t, tn_first_root(t), TVC_BYKEYBOARD);
            return 0;
        }
        int idx = tn_visible_index(t, c);
        switch (wp) {
        case VK_UP:
            if (idx > 0)
                tv_select(w, t, tn_visible_at(t, idx - 1), TVC_BYKEYBOARD);
            break;
        case VK_DOWN:
            if (tn_next_visible(c))
                tv_select(w, t, tn_next_visible(c), TVC_BYKEYBOARD);
            break;
        case VK_HOME:
            tv_select(w, t, tn_first_root(t), TVC_BYKEYBOARD);
            break;
        case VK_END:
            tv_select(w, t, tn_visible_at(t, tn_visible_count(t) - 1), TVC_BYKEYBOARD);
            break;
        case VK_LEFT:
            if (tn_expanded(c) && tn_has_kids(c))
                tv_expand(w, t, c, TVE_COLLAPSE);
            else if (c->parent != &t->root)
                tv_select(w, t, c->parent, TVC_BYKEYBOARD);
            break;
        case VK_RIGHT:
            if (!tn_expanded(c) && tn_has_kids(c))
                tv_expand(w, t, c, TVE_EXPAND);
            else if (c->first)
                tv_select(w, t, c->first, TVC_BYKEYBOARD);
            break;
        case VK_RETURN: {
            NMHDR h;
            notify(w, &h, NM_RETURN);
            break;
        }
        }
        return 0;
    }
    case TVM_INSERTITEMW:
        t->wide = true;
        return (LRESULT)tv_insert(w, t, (const TVINSERTSTRUCT_K *)lp, true);
    case TVM_INSERTITEMA:
        return (LRESULT)tv_insert(w, t, (const TVINSERTSTRUCT_K *)lp, false);
    case TVM_DELETEITEM:
        n = lp ? tn_of(t, (void *)lp) : &t->root;
        if (!n)
            return 0;
        if (n != &t->root)
            tn_unlink(n);
        tn_free(t, n);
        if (t->top > 0 && t->top >= tn_visible_count(t))
            t->top = 0;
        InvalidateRect(w, NULL, 0);
        return 1;
    case TVM_EXPAND:
        return tv_expand(w, t, tn_of(t, (void *)lp), (unsigned)wp);
    case TVM_GETCOUNT:
        return t->count;
    case TVM_GETINDENT:
        return TV_INDENT;
    case TVM_GETVISIBLECOUNT: {
        RECT c;
        GetClientRect(w, &c);
        return c.bottom / TV_ROW_H;
    }
    case TVM_SETIMAGELIST: {
        HANDLE o = t->images;
        if (wp != TVSIL_NORMAL)
            return 0;
        t->images = (HANDLE)lp;
        InvalidateRect(w, NULL, 0);
        return (LRESULT)o;
    }
    case TVM_GETNEXTITEM:
        n = lp ? tn_of(t, (void *)lp) : NULL;
        switch (wp) {
        case TVGN_ROOT:     return (LRESULT)tn_first_root(t);
        case TVGN_CARET:    return (LRESULT)t->caret;
        case TVGN_FIRSTVISIBLE: return (LRESULT)tn_visible_at(t, t->top);
        case TVGN_NEXT:     return n ? (LRESULT)n->next : 0;
        case TVGN_PREVIOUS: return n ? (LRESULT)n->prev : 0;
        case TVGN_PARENT:   return n && n->parent != &t->root ? (LRESULT)n->parent : 0;
        case TVGN_CHILD:    return n ? (LRESULT)n->first : (LRESULT)tn_first_root(t);
        case TVGN_NEXTVISIBLE: return n ? (LRESULT)tn_next_visible(n) : 0;
        case TVGN_PREVIOUSVISIBLE: {
            int i = n ? tn_visible_index(t, n) : -1;
            return i > 0 ? (LRESULT)tn_visible_at(t, i - 1) : 0;
        }
        }
        return 0;
    case TVM_SELECTITEM:
        if (wp != TVGN_CARET)
            return 0;
        n = lp ? tn_of(t, (void *)lp) : NULL;
        if (lp && !n)
            return 0;
        return tv_select(w, t, n, TVC_UNKNOWN);
    case TVM_ENSUREVISIBLE:
        n = tn_of(t, (void *)lp);
        if (!n || n == &t->root)
            return 0;
        tv_ensure_visible(w, t, n);
        return 1;
    case TVM_GETITEMW:
        return tv_get_item(t, (TVITEM_K *)lp, true);
    case TVM_GETITEMA:
        return tv_get_item(t, (TVITEM_K *)lp, false);
    case TVM_SETITEMW:
        return tv_set_item(w, t, (const TVITEM_K *)lp, true);
    case TVM_SETITEMA:
        return tv_set_item(w, t, (const TVITEM_K *)lp, false);
    case TVM_SORTCHILDREN:
        n = lp ? tn_of(t, (void *)lp) : &t->root;
        if (!n)
            return 0;
        tv_sort_children(n);
        InvalidateRect(w, NULL, 0);
        return 1;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

/* ------------------------------------------------------------ registration */

static void register_classes(void)
{
    static bool done;
    if (done)
        return;
    done = true;
    static const struct { const char *name; WNDPROC proc; unsigned style; } cls[] = {
        { "msctls_statusbar32", status_proc, 0 },
        { "msctls_progress32", progress_proc, 0 },
        { "ToolbarWindow32", toolbar_proc, 0 },
        { "SysListView32", listview_proc, CS_DBLCLKS },
        { "SysTreeView32", treeview_proc, CS_DBLCLKS },
    };
    for (unsigned i = 0; i < sizeof(cls) / sizeof(cls[0]); i++) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.style = cls[i].style;
        wc.proc = cls[i].proc;
        wc.inst = self_module;
        wc.name = cls[i].name;
        RegisterClassA(&wc);
    }
}

DLLEXPORT void WINAPI InitCommonControls(void) { register_classes(); }

typedef struct { DWORD size, icc; } INITCOMMONCONTROLSEX;

DLLEXPORT BOOL WINAPI InitCommonControlsEx(const INITCOMMONCONTROLSEX *icc)
{
    if (!icc || icc->size != sizeof(*icc))
        return 0;
    register_classes();
    return 1;
}

BOOL WINAPI DllMain(HANDLE self, DWORD reason, PVOID reserved)
{
    (void)reserved;
    if (reason == 1) {                           /* DLL_PROCESS_ATTACH */
        self_module = self;
        register_classes();
    }
    return 1;
}
