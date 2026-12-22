/* user32.dll for NovaOS (Phase 9.2) — a real PE32+ DLL.
 *
 * Top-level windows are NovaOS windows (a pixel buffer the compositor
 * shows); child windows are rectangles drawn into their top-level
 * window's buffer. The message loop turns NovaOS window events into
 * WM_KEYDOWN / WM_CHAR / WM_KEYUP, mouse messages and WM_CLOSE, and
 * generates WM_PAINT and WM_TIMER like Windows does. Controls: BUTTON
 * (push button) and STATIC. MessageBoxA/W is a window built from these.
 *
 * Simplifications (docs/phase9-win32.md): one GUI thread; the compositor
 * places windows (x, y of CreateWindow are ignored); no menus, no
 * dialogs from resources, no scroll bars, no clipboard; TranslateMessage
 * does nothing because NovaOS already delivers characters. */
#include "nt.h"
#include <nova/syscall.h>

DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
DLLIMPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, const void *,
                                     ULONG, LARGE_INTEGER *, PULONG);
DLLIMPORT void *memset(void *, int, size_t);
DLLIMPORT void *memcpy(void *, const void *, size_t);
DLLIMPORT size_t strlen(const char *);

typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { LONG cx, cy; } SIZE;
typedef uint16_t WCHAR;
typedef ULONG_PTR WPARAM;
typedef LONG_PTR LPARAM, LRESULT;
typedef struct wnd *HWND;
typedef LRESULT (WINAPI *WNDPROC)(HWND, unsigned, WPARAM, LPARAM);
typedef void (WINAPI *TIMERPROC)(HWND, unsigned, ULONG_PTR, DWORD);

/* gdi32 */
DLLIMPORT HANDLE WINAPI NovaGdiCreateSurfaceDC(uint32_t *, int, int, int, int, int, const RECT *);
DLLIMPORT BOOL WINAPI DeleteDC(HANDLE);
DLLIMPORT HANDLE WINAPI SelectObject(HANDLE, HANDLE);
DLLIMPORT HANDLE WINAPI CreateSolidBrush(uint32_t);
DLLIMPORT HANDLE WINAPI GetStockObject(int);
DLLIMPORT BOOL WINAPI PatBlt(HANDLE, int, int, int, int, DWORD);
DLLIMPORT BOOL WINAPI TextOutA(HANDLE, int, int, const char *, int);
DLLIMPORT uint32_t WINAPI SetTextColor(HANDLE, uint32_t);
DLLIMPORT int WINAPI SetBkMode(HANDLE, int);
DLLIMPORT BOOL WINAPI GetTextExtentPoint32A(HANDLE, const char *, int, SIZE *);
DLLIMPORT HANDLE WINAPI CreatePen(int, int, uint32_t);
DLLIMPORT BOOL WINAPI DeleteObject(HANDLE);
DLLIMPORT BOOL WINAPI MoveToEx(HANDLE, int, int, POINT *);
DLLIMPORT BOOL WINAPI LineTo(HANDLE, int, int);
/* kernel32 */
DLLIMPORT PVOID WINAPI FindResourceW(HANDLE, const WCHAR *, const WCHAR *);
DLLIMPORT PVOID WINAPI FindResourceA(HANDLE, const char *, const char *);
DLLIMPORT PVOID WINAPI LoadResource(HANDLE, PVOID);

#define PATCOPY 0x00F00021u

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }

static int64_t sc(int64_t nr, int64_t a1, int64_t a2, int64_t a3)
{
    int64_t ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(nr), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
    return ret;
}

static void log_line(const char *a, const char *b, const char *c)
{
    IO_STATUS_BLOCK io;
    const char *parts[3] = { a, b, c };
    for (int i = 0; i < 3; i++)
        if (parts[i])
            NtWriteFile(NOVA_HANDLE_STDOUT, NULL, NULL, NULL, &io, parts[i], (ULONG)strlen(parts[i]),
                        NULL, NULL);
}

static void copy_str(char *dst, const char *src, size_t size)
{
    size_t n = src ? strlen(src) : 0;
    if (n >= size)
        n = size - 1;
    if (n)
        memcpy(dst, src, n);
    dst[n] = 0;
}

static void w_to_a(const WCHAR *w, char *a, size_t size)
{
    size_t i = 0;
    for (; w && w[i] && i + 1 < size; i++)
        a[i] = w[i] < 0x80 ? (char)w[i] : '?';
    a[i] = 0;
}

/* ------------------------------------------------------------ messages, styles */

#define WM_CREATE      0x0001
#define WM_DESTROY     0x0002
#define WM_SIZE        0x0005
#define WM_SETFOCUS    0x0007
#define WM_KILLFOCUS   0x0008
#define WM_SETTEXT     0x000C
#define WM_GETTEXT     0x000D
#define WM_GETTEXTLENGTH 0x000E
#define WM_PAINT       0x000F
#define WM_CLOSE       0x0010
#define WM_QUIT        0x0012
#define WM_ERASEBKGND  0x0014
#define WM_SHOWWINDOW  0x0018
#define WM_NCCREATE    0x0081
#define WM_NCDESTROY   0x0082
#define WM_KEYDOWN     0x0100
#define WM_KEYUP       0x0101
#define WM_CHAR        0x0102
#define WM_COMMAND     0x0111
#define WM_TIMER       0x0113
#define WM_MOUSEMOVE   0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP   0x0202
#define BM_CLICK       0x00F5
#define BN_CLICKED     0

#define WS_CHILD     0x40000000u
#define WS_VISIBLE   0x10000000u
#define WS_DISABLED  0x08000000u
#define CW_USEDEFAULT ((int)0x80000000)

/* Windows 10 frame metrics: what CreateWindow's size includes besides the
 * client area. The NovaOS compositor draws its own frame of that size. */
#define FRAME_X 8
#define FRAME_TOP 31
#define FRAME_BOTTOM 8

/* ------------------------------------------------------------ classes */

typedef struct {
    unsigned style;
    WNDPROC proc;
    int cls_extra, wnd_extra;
    HANDLE instance, icon, cursor, background;
    const char *menu, *name;
} WNDCLASSA;

typedef struct {
    unsigned size, style;
    WNDPROC proc;
    int cls_extra, wnd_extra;
    HANDLE instance, icon, cursor, background;
    const char *menu, *name;
    HANDLE icon_small;
} WNDCLASSEXA;

struct wclass {
    char name[64];
    WNDPROC proc;
    HANDLE background;                      /* brush or (COLOR_x + 1) */
    struct wclass *next;
};

static struct wclass *classes;
static uint16_t next_atom = 0xC000;

static int name_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y)
            return 0;
    }
    return !*a && !*b;
}

static struct wclass *find_class(const char *name)
{
    for (struct wclass *c = classes; c; c = c->next)
        if (name_eq(c->name, name))
            return c;
    return NULL;
}

static uint16_t register_class(const char *name, WNDPROC proc, HANDLE background)
{
    if (!name || ((ULONG_PTR)name >> 16) == 0 || find_class(name)) {
        RtlSetLastWin32Error(1410);         /* ERROR_CLASS_ALREADY_EXISTS (or bad name) */
        return 0;
    }
    struct wclass *c = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*c));
    if (!c)
        return 0;
    copy_str(c->name, name, sizeof(c->name));
    c->proc = proc;
    c->background = background;
    c->next = classes;
    classes = c;
    return next_atom++;
}

DLLEXPORT uint16_t WINAPI RegisterClassA(const WNDCLASSA *wc)
{
    return register_class(wc->name, wc->proc, wc->background);
}

DLLEXPORT uint16_t WINAPI RegisterClassExA(const WNDCLASSEXA *wc)
{
    return register_class(wc->name, wc->proc, wc->background);
}

DLLEXPORT uint16_t WINAPI RegisterClassW(const WNDCLASSA *wc)
{
    char name[64];
    w_to_a((const WCHAR *)wc->name, name, sizeof(name));
    return register_class(name, wc->proc, wc->background);
}

DLLEXPORT uint16_t WINAPI RegisterClassExW(const WNDCLASSEXA *wc)
{
    char name[64];
    w_to_a((const WCHAR *)wc->name, name, sizeof(name));
    return register_class(name, wc->proc, wc->background);
}

/* ------------------------------------------------------------ windows */

#define WND_MAGIC 0x574E4430u               /* "WND0" */

struct wnd {
    uint32_t magic;
    struct wclass *cls;
    WNDPROC proc;
    char text[256];
    DWORD style, exstyle;
    struct wnd *parent, *children, *sibling;
    ULONG_PTR id;
    RECT rect;                              /* client area; child: in the parent's client */
    int nova;                               /* NovaOS window (top level) */
    uint32_t *px;                           /* top level: pixel buffer (menu bar + client) */
    int buf_w, buf_h, menu_h;               /* top level: buffer size, menu bar height */
    struct menu *menu;                      /* top level: menu bar */
    void *ctl;                              /* control state (EDIT) */
    RECT invalid;                           /* in client coordinates */
    bool has_invalid, erase, visible, destroyed, pressed;
    int check;                              /* BUTTON check boxes: BST_* */
    LONG_PTR userdata;
    struct wnd *next_all;
};

static struct wnd *all_windows, *focus_wnd;

static struct wnd *wnd_of(HWND h)
{
    return h && h->magic == WND_MAGIC && !h->destroyed ? h : NULL;
}

DLLEXPORT BOOL WINAPI IsWindow(HWND h) { return wnd_of(h) != NULL; }

static struct wnd *top_of(struct wnd *w)
{
    while (w->parent)
        w = w->parent;
    return w;
}

/* Client rectangle of w in its top-level window's buffer. */
static RECT surface_rect(struct wnd *w)
{
    RECT r = { 0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top };
    struct wnd *p = w;
    for (; p->parent; p = p->parent) {
        r.left += p->rect.left;
        r.right += p->rect.left;
        r.top += p->rect.top;
        r.bottom += p->rect.top;
    }
    r.top += p->menu_h;                     /* the client area starts below the menu bar */
    r.bottom += p->menu_h;
    return r;
}

static LRESULT send(struct wnd *w, unsigned msg, WPARAM wp, LPARAM lp)
{
    return w && w->proc ? w->proc(w, msg, wp, lp) : 0;
}

DLLEXPORT LRESULT WINAPI SendMessageA(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    return w ? send(w, msg, wp, lp) : 0;
}

DLLEXPORT LRESULT WINAPI SendMessageW(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    return SendMessageA(h, msg, wp, lp);
}

DLLEXPORT LRESULT WINAPI CallWindowProcA(WNDPROC proc, HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    return proc ? proc(h, msg, wp, lp) : 0;
}

static void invalidate(struct wnd *w, const RECT *r, bool erase)
{
    RECT full = { 0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top };
    RECT n = r ? *r : full;
    if (w->has_invalid) {
        if (n.left > w->invalid.left) n.left = w->invalid.left;
        if (n.top > w->invalid.top) n.top = w->invalid.top;
        if (n.right < w->invalid.right) n.right = w->invalid.right;
        if (n.bottom < w->invalid.bottom) n.bottom = w->invalid.bottom;
    }
    w->invalid = n;
    w->has_invalid = true;
    w->erase |= erase;
    for (struct wnd *c = w->children; c; c = c->sibling)
        if (c->visible)
            invalidate(c, NULL, true);      /* children are drawn over the parent */
}

DLLEXPORT BOOL WINAPI InvalidateRect(HWND h, const RECT *r, BOOL erase)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    invalidate(w, r, erase);
    return 1;
}

DLLEXPORT BOOL WINAPI ValidateRect(HWND h, const RECT *r)
{
    (void)r;
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    w->has_invalid = false;
    return 1;
}

typedef struct {
    void *params;
    HANDLE instance, menu;
    HWND parent;
    int cy, cx, y, x;
    LONG style;
    const char *name, *cls;
    DWORD exstyle;
} CREATESTRUCTA;

static LRESULT WINAPI button_proc(HWND, unsigned, WPARAM, LPARAM);
static LRESULT WINAPI static_proc(HWND, unsigned, WPARAM, LPARAM);
static LRESULT WINAPI edit_proc(HWND, unsigned, WPARAM, LPARAM);
static LRESULT WINAPI dialog_proc(HWND, unsigned, WPARAM, LPARAM);
DLLEXPORT LRESULT WINAPI DefWindowProcA(HWND, unsigned, WPARAM, LPARAM);
DLLEXPORT BOOL WINAPI ShowWindow(HWND, int);

static void builtin_classes(void)
{
    static bool done;
    if (done)
        return;
    done = true;
    register_class("BUTTON", button_proc, (HANDLE)(ULONG_PTR)(15 + 1));   /* COLOR_BTNFACE */
    register_class("STATIC", static_proc, (HANDLE)(ULONG_PTR)(15 + 1));
    register_class("EDIT", edit_proc, (HANDLE)(ULONG_PTR)(5 + 1));
    register_class("#32770", dialog_proc, (HANDLE)(ULONG_PTR)(15 + 1));   /* dialogs */
}

static bool menu_attach(struct wnd *w, HANDLE hm);
#define MENU_BAR_H 20

DLLEXPORT HWND WINAPI CreateWindowExA(DWORD exstyle, const char *cls_name, const char *title,
                                      DWORD style, int x, int y, int width, int height,
                                      HWND parent_h, HANDLE menu, HANDLE inst, void *param)
{
    builtin_classes();
    struct wclass *cls = ((ULONG_PTR)cls_name >> 16) ? find_class(cls_name) : NULL;
    struct wnd *parent = parent_h ? wnd_of(parent_h) : NULL;
    if (!cls || (parent_h && !parent) || ((style & WS_CHILD) && !parent)) {
        RtlSetLastWin32Error(cls ? 1400 : 1407);   /* INVALID_WINDOW_HANDLE / CANNOT_FIND_WND_CLASS */
        return NULL;
    }
    struct wnd *w = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*w));
    if (!w)
        return NULL;
    w->magic = WND_MAGIC;
    w->cls = cls;
    w->proc = cls->proc;
    w->style = style;
    w->exstyle = exstyle;
    w->nova = -1;
    copy_str(w->text, title, sizeof(w->text));
    if (width == CW_USEDEFAULT)
        width = 640, height = 480;
    if (x == CW_USEDEFAULT)
        x = y = 0;

    if (parent && (style & WS_CHILD)) {
        w->parent = parent;
        w->id = (ULONG_PTR)menu;
        w->rect = (RECT){ x, y, x + width, y + height };
        w->sibling = parent->children;
        parent->children = w;
    } else {
        int cw = width - 2 * FRAME_X, ch = height - FRAME_TOP - FRAME_BOTTOM;
        if (cw < 16) cw = 16;
        if (ch < 16) ch = 16;
        w->rect = (RECT){ 0, 0, cw, ch };
        w->buf_w = cw;
        w->buf_h = ch;
        w->px = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, (SIZE_T)cw * ch * 4);
        int64_t nova = w->px ? sc(SYS_WIN_CREATE, cw, ch, (int64_t)w->text) : -1;
        if (nova < 0) {
            RtlFreeHeap(heap(), 0, w->px);
            RtlFreeHeap(heap(), 0, w);
            RtlSetLastWin32Error(8);
            return NULL;
        }
        w->nova = (int)nova;
        focus_wnd = w;                      /* the compositor focuses new windows */
        /* A top-level window's hMenu is its menu bar (taken from the
         * window's height, like the caption, so the client area shrinks). */
        if (menu && menu_attach(w, menu)) {
            w->menu_h = MENU_BAR_H;
            w->rect.bottom = ch > MENU_BAR_H + 16 ? ch - MENU_BAR_H : 16;
        }
    }
    w->next_all = all_windows;
    all_windows = w;

    CREATESTRUCTA cs = { param, inst, menu, parent_h, height, width, y, x, (LONG)style,
                         title, cls_name, exstyle };
    if (!send(w, WM_NCCREATE, 0, (LPARAM)&cs) || send(w, WM_CREATE, 0, (LPARAM)&cs) == -1) {
        w->destroyed = true;
        return NULL;
    }
    send(w, WM_SIZE, 0, (LPARAM)((w->rect.right - w->rect.left) |
                                 ((LPARAM)(w->rect.bottom - w->rect.top) << 16)));
    if (style & WS_VISIBLE)
        ShowWindow(w, 1);
    return w;
}

DLLEXPORT HWND WINAPI CreateWindowExW(DWORD exstyle, const WCHAR *cls, const WCHAR *title,
                                      DWORD style, int x, int y, int w, int h, HWND parent,
                                      HANDLE menu, HANDLE inst, void *param)
{
    char c[64], t[256];
    w_to_a(cls, c, sizeof(c));
    w_to_a(title, t, sizeof(t));
    return CreateWindowExA(exstyle, c, t, style, x, y, w, h, parent, menu, inst, param);
}

DLLEXPORT BOOL WINAPI ShowWindow(HWND h, int cmd)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    bool was = w->visible;
    w->visible = cmd != 0;
    if (w->visible && !was) {
        send(w, WM_SHOWWINDOW, 1, 0);
        invalidate(w, NULL, true);
    }
    return was;
}

static void menu_draw(struct wnd *top);

static void present(struct wnd *top)
{
    if (top->menu)
        menu_draw(top);                     /* bar (and an open menu) over the client */
    if (top->nova >= 0)
        sc(SYS_WIN_PRESENT, top->nova, (int64_t)top->px, (int64_t)top->buf_w * top->buf_h);
}

typedef struct {
    HANDLE hdc;
    BOOL erase;
    RECT paint;
    BOOL restore, inc_update;
    BYTE reserved[32];
} PAINTSTRUCT;

static HANDLE dc_for(struct wnd *w, const RECT *clip_client)
{
    struct wnd *top = top_of(w);
    RECT s = surface_rect(w), clip = s;
    if (clip_client) {
        clip.left = s.left + clip_client->left;
        clip.top = s.top + clip_client->top;
        clip.right = s.left + clip_client->right;
        clip.bottom = s.top + clip_client->bottom;
        if (clip.right > s.right) clip.right = s.right;
        if (clip.bottom > s.bottom) clip.bottom = s.bottom;
    }
    return NovaGdiCreateSurfaceDC(top->px, top->buf_w, top->buf_h, top->buf_w, s.left, s.top, &clip);
}

/* System colours (Windows 10 defaults) for brushes given as COLOR_x + 1. */
DLLEXPORT uint32_t WINAPI GetSysColor(int i)
{
    switch (i) {
    case 5:  return 0xFFFFFF;               /* COLOR_WINDOW */
    case 8:  return 0x000000;               /* COLOR_WINDOWTEXT */
    case 15: return 0xF0F0F0;               /* COLOR_BTNFACE */
    case 16: return 0xA0A0A0;               /* COLOR_BTNSHADOW */
    case 18: return 0x000000;               /* COLOR_BTNTEXT */
    case 13: return 0xD77800;               /* COLOR_HIGHLIGHT (BGR) */
    default: return 0xC0C0C0;
    }
}

static HANDLE sys_brushes[32];
DLLEXPORT HANDLE WINAPI GetSysColorBrush(int i)
{
    if (i < 0 || i >= 32)
        return NULL;
    if (!sys_brushes[i])
        sys_brushes[i] = CreateSolidBrush(GetSysColor(i));
    return sys_brushes[i];
}

static HANDLE brush_of(HANDLE b)
{
    ULONG_PTR v = (ULONG_PTR)b;
    return v && v <= 32 ? GetSysColorBrush((int)v - 1) : b;
}

DLLEXPORT int WINAPI FillRect(HANDLE hdc, const RECT *r, HANDLE brush)
{
    HANDLE old = SelectObject(hdc, brush_of(brush));
    PatBlt(hdc, r->left, r->top, r->right - r->left, r->bottom - r->top, PATCOPY);
    SelectObject(hdc, old);
    return 1;
}

DLLEXPORT int WINAPI FrameRect(HANDLE hdc, const RECT *r, HANDLE brush)
{
    HANDLE old = SelectObject(hdc, brush_of(brush));
    PatBlt(hdc, r->left, r->top, r->right - r->left, 1, PATCOPY);
    PatBlt(hdc, r->left, r->bottom - 1, r->right - r->left, 1, PATCOPY);
    PatBlt(hdc, r->left, r->top, 1, r->bottom - r->top, PATCOPY);
    PatBlt(hdc, r->right - 1, r->top, 1, r->bottom - r->top, PATCOPY);
    SelectObject(hdc, old);
    return 1;
}

DLLEXPORT HANDLE WINAPI BeginPaint(HWND h, PAINTSTRUCT *ps)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return NULL;
    memset(ps, 0, sizeof(*ps));
    RECT full = { 0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top };
    ps->paint = w->has_invalid ? w->invalid : full;
    ps->hdc = dc_for(w, &ps->paint);
    if (w->erase && ps->hdc)
        ps->erase = !send(w, WM_ERASEBKGND, (WPARAM)ps->hdc, 0);
    w->has_invalid = false;
    w->erase = false;
    return ps->hdc;
}

DLLEXPORT BOOL WINAPI EndPaint(HWND h, const PAINTSTRUCT *ps)
{
    struct wnd *w = wnd_of(h);
    if (ps->hdc)
        DeleteDC(ps->hdc);
    if (w) {
        bool children_pending = false;
        for (struct wnd *c = w->children; c; c = c->sibling)
            children_pending |= c->visible && c->has_invalid;
        if (!children_pending)
            present(top_of(w));             /* children present after their own paint */
    }
    return 1;
}

DLLEXPORT HANDLE WINAPI GetDC(HWND h)
{
    struct wnd *w = wnd_of(h);
    return w ? dc_for(w, NULL) : NULL;
}

DLLEXPORT int WINAPI ReleaseDC(HWND h, HANDLE hdc)
{
    struct wnd *w = wnd_of(h);
    DeleteDC(hdc);
    if (w)
        present(top_of(w));
    return 1;
}

DLLEXPORT BOOL WINAPI UpdateWindow(HWND h)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    if (w->has_invalid && w->visible)
        send(w, WM_PAINT, 0, 0);
    for (struct wnd *c = w->children; c; c = c->sibling)
        UpdateWindow(c);
    return 1;
}

DLLEXPORT BOOL WINAPI GetClientRect(HWND h, RECT *r)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    *r = (RECT){ 0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top };
    return 1;
}

DLLEXPORT BOOL WINAPI GetWindowRect(HWND h, RECT *r)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    RECT s = surface_rect(w);
    if (w->parent) {
        *r = s;
    } else {                                /* the compositor's position is not known */
        *r = (RECT){ 0, 0, s.right + 2 * FRAME_X, s.bottom + FRAME_TOP + FRAME_BOTTOM };
    }
    return 1;
}

DLLEXPORT BOOL WINAPI AdjustWindowRect(RECT *r, DWORD style, BOOL menu)
{
    (void)style; (void)menu;
    r->left -= FRAME_X;
    r->right += FRAME_X;
    r->top -= FRAME_TOP;
    r->bottom += FRAME_BOTTOM;
    return 1;
}

DLLEXPORT BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD ex)
{
    (void)ex;
    return AdjustWindowRect(r, style, menu);
}

/* Like Windows, these go through WM_SETTEXT / WM_GETTEXT, so controls
 * with their own text storage (EDIT) answer them. */
DLLEXPORT BOOL WINAPI SetWindowTextA(HWND h, const char *t)
{
    struct wnd *w = wnd_of(h);
    return w ? (BOOL)send(w, WM_SETTEXT, 0, (LPARAM)t) : 0;
}

DLLEXPORT int WINAPI GetWindowTextA(HWND h, char *buf, int size)
{
    struct wnd *w = wnd_of(h);
    if (!w || size <= 0)
        return 0;
    return (int)send(w, WM_GETTEXT, (WPARAM)size, (LPARAM)buf);
}

DLLEXPORT int WINAPI GetWindowTextLengthA(HWND h)
{
    struct wnd *w = wnd_of(h);
    return w ? (int)send(w, WM_GETTEXTLENGTH, 0, 0) : 0;
}

DLLEXPORT HWND WINAPI GetParent(HWND h)
{
    struct wnd *w = wnd_of(h);
    return w ? w->parent : NULL;
}

DLLEXPORT HWND WINAPI GetDlgItem(HWND h, int id)
{
    struct wnd *w = wnd_of(h);
    for (struct wnd *c = w ? w->children : NULL; c; c = c->sibling)
        if (c->id == (ULONG_PTR)id && !c->destroyed)
            return c;
    return NULL;
}

DLLEXPORT HWND WINAPI SetFocus(HWND h)
{
    struct wnd *w = wnd_of(h), *old = focus_wnd;
    if (h && !w)
        return NULL;
    if (old != w) {
        if (old && wnd_of(old))
            send(old, WM_KILLFOCUS, (WPARAM)w, 0);
        focus_wnd = w;
        if (w)
            send(w, WM_SETFOCUS, (WPARAM)old, 0);
    }
    return old;
}

DLLEXPORT HWND WINAPI GetFocus(void) { return focus_wnd; }

#define GWLP_WNDPROC   (-4)
#define GWLP_ID        (-12)
#define GWL_STYLE      (-16)
#define GWL_EXSTYLE    (-20)
#define GWLP_USERDATA  (-21)

DLLEXPORT LONG_PTR WINAPI GetWindowLongPtrA(HWND h, int i)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    switch (i) {
    case GWLP_WNDPROC:  return (LONG_PTR)w->proc;
    case GWLP_ID:       return (LONG_PTR)w->id;
    case GWL_STYLE:     return (LONG_PTR)w->style;
    case GWL_EXSTYLE:   return (LONG_PTR)w->exstyle;
    case GWLP_USERDATA: return w->userdata;
    default:            return 0;
    }
}

DLLEXPORT LONG_PTR WINAPI SetWindowLongPtrA(HWND h, int i, LONG_PTR v)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    LONG_PTR old = GetWindowLongPtrA(h, i);
    switch (i) {
    case GWLP_WNDPROC:  w->proc = (WNDPROC)v; break;
    case GWLP_ID:       w->id = (ULONG_PTR)v; break;
    case GWL_STYLE:     w->style = (DWORD)v; break;
    case GWL_EXSTYLE:   w->exstyle = (DWORD)v; break;
    case GWLP_USERDATA: w->userdata = v; break;
    default:            return 0;
    }
    return old;
}

DLLEXPORT LONG_PTR WINAPI GetWindowLongPtrW(HWND h, int i) { return GetWindowLongPtrA(h, i); }
DLLEXPORT LONG_PTR WINAPI SetWindowLongPtrW(HWND h, int i, LONG_PTR v) { return SetWindowLongPtrA(h, i, v); }

/* ------------------------------------------------------------ message queue */

typedef struct {
    HWND hwnd;
    unsigned message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD time;
    POINT pt;
    DWORD private_;
} MSG;

#define QUEUE 256
static MSG queue[QUEUE];
static unsigned q_head, q_tail;

static bool post(struct wnd *w, unsigned msg, WPARAM wp, LPARAM lp)
{
    if (q_tail - q_head >= QUEUE)
        return false;
    MSG *m = &queue[q_tail++ % QUEUE];
    memset(m, 0, sizeof(*m));
    m->hwnd = w;
    m->message = msg;
    m->wParam = wp;
    m->lParam = lp;
    m->time = (DWORD)sc(SYS_UPTIME, 0, 0, 0);
    return true;
}

DLLEXPORT BOOL WINAPI PostMessageA(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    if (h && !wnd_of(h))
        return 0;
    return post(h, msg, wp, lp);
}

DLLEXPORT BOOL WINAPI PostMessageW(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    return PostMessageA(h, msg, wp, lp);
}

DLLEXPORT void WINAPI PostQuitMessage(int code) { post(NULL, WM_QUIT, (WPARAM)code, 0); }

struct timer {
    struct wnd *w;
    ULONG_PTR id;
    unsigned interval;
    uint64_t due;
    TIMERPROC proc;
    bool used;
};
static struct timer timers[32];

DLLEXPORT ULONG_PTR WINAPI SetTimer(HWND h, ULONG_PTR id, unsigned ms, TIMERPROC proc)
{
    struct wnd *w = h ? wnd_of(h) : NULL;
    if (h && !w)
        return 0;
    if (ms < 10)
        ms = 10;                            /* USER_TIMER_MINIMUM */
    uint64_t now = (uint64_t)sc(SYS_UPTIME, 0, 0, 0);
    for (int i = 0; i < 32; i++)
        if (timers[i].used && timers[i].w == w && timers[i].id == id && w) {
            timers[i].interval = ms;
            timers[i].due = now + ms;
            return id;
        }
    for (int i = 0; i < 32; i++)
        if (!timers[i].used) {
            timers[i] = (struct timer){ w, w ? id : (ULONG_PTR)(i + 1), ms, now + ms, proc, true };
            return timers[i].id;
        }
    return 0;
}

DLLEXPORT BOOL WINAPI KillTimer(HWND h, ULONG_PTR id)
{
    for (int i = 0; i < 32; i++)
        if (timers[i].used && timers[i].w == (struct wnd *)h && timers[i].id == id) {
            timers[i].used = false;
            return 1;
        }
    return 0;
}

struct nova_event { uint32_t type; int32_t x, y; uint32_t data; };
#define EV_KEY        1
#define EV_MOUSE_MOVE 2
#define EV_MOUSE_DOWN 3
#define EV_MOUSE_UP   4
#define EV_CLOSE      5

#define VK_BACK   0x08
#define VK_TAB    0x09
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B
#define VK_SPACE  0x20

static struct wnd *hit_test(struct wnd *w, int x, int y)
{
    for (struct wnd *c = w->children; c; c = c->sibling)
        if (c->visible && !c->destroyed && x >= c->rect.left && x < c->rect.right &&
            y >= c->rect.top && y < c->rect.bottom)
            return hit_test(c, x - c->rect.left, y - c->rect.top);
    return w;
}

static struct wnd *capture;

static bool menu_key(struct wnd *top, unsigned key);
static struct wnd *menu_state_top(void);
static void menu_state_clear(void);
static bool menu_mouse(struct wnd *top, unsigned type, int x, int y);

/* NovaOS events of every top-level window -> posted messages. */
static void pump_events(void)
{
    for (struct wnd *w = all_windows; w; w = w->next_all) {
        if (w->destroyed || w->nova < 0)
            continue;
        struct nova_event ev;
        while (sc(SYS_WIN_EVENT, w->nova, (int64_t)&ev, 0) == 1) {
            if (ev.type == EV_KEY && menu_key(w, ev.data))
                continue;                   /* the open menu took the key */
            if (ev.type == EV_KEY && ev.data >= 0x80) {
                /* Keys without a character: WM_KEYDOWN/UP only. */
                static const uint8_t vk_of[] = {
                    0x26, 0x28, 0x25, 0x27, 0x24, 0x23, 0x2E, 0x21, 0x22, 0x2D,  /* up..insert */
                };
                unsigned code = ev.data, vk = 0;
                if (code < 0x80 + sizeof(vk_of))
                    vk = vk_of[code - 0x80];
                else if (code >= 0x90 && code < 0x9C)
                    vk = 0x70 + code - 0x90;                                    /* VK_F1.. */
                struct wnd *t = focus_wnd && wnd_of(focus_wnd) && top_of(focus_wnd) == w ? focus_wnd : w;
                if (vk) {
                    post(t, WM_KEYDOWN, vk, 1);
                    post(t, WM_KEYUP, vk, (LPARAM)0xC0000001u);
                }
            } else if (ev.type == EV_KEY) {
                struct wnd *t = focus_wnd && wnd_of(focus_wnd) && top_of(focus_wnd) == w ? focus_wnd : w;
                unsigned c = ev.data, vk;
                if (c == '\n' || c == '\r') c = '\r', vk = VK_RETURN;
                else if (c == '\b' || c == 127) c = '\b', vk = VK_BACK;
                else if (c == 27) vk = VK_ESCAPE;
                else if (c == '\t') vk = VK_TAB;
                else if (c >= 'a' && c <= 'z') vk = c - 32;
                else vk = c;
                post(t, WM_KEYDOWN, vk, 1);
                post(t, WM_CHAR, c, 1);
                post(t, WM_KEYUP, vk, (LPARAM)0xC0000001u);
            } else if (ev.type == EV_CLOSE) {
                post(w, WM_CLOSE, 0, 0);
            } else if (ev.type >= EV_MOUSE_MOVE && ev.type <= EV_MOUSE_UP) {
                if (menu_mouse(w, ev.type, ev.x, ev.y))
                    continue;               /* menu bar / open menu */
                if (ev.y < w->menu_h && !capture)
                    continue;
                struct wnd *t = capture ? capture : hit_test(w, ev.x, ev.y - w->menu_h);
                RECT s = surface_rect(t);
                LPARAM lp = (LPARAM)((uint16_t)(ev.x - s.left) | ((uint32_t)(uint16_t)(ev.y - s.top) << 16));
                unsigned msg = ev.type == EV_MOUSE_MOVE ? WM_MOUSEMOVE :
                               ev.type == EV_MOUSE_DOWN ? WM_LBUTTONDOWN : WM_LBUTTONUP;
                post(t, msg, (ev.data & 1) ? 1 : 0, lp);
            }
        }
    }
}

static struct wnd *find_invalid(struct wnd *w)
{
    if (!w->visible || w->destroyed)
        return NULL;
    if (w->has_invalid)
        return w;                           /* parents before their children */
    for (struct wnd *c = w->children; c; c = c->sibling) {
        struct wnd *r = find_invalid(c);
        if (r)
            return r;
    }
    return NULL;
}

/* One message for the caller, if any: posted, timer, paint (in the
 * order Windows uses). remove = false peeks. */
static bool next_message(MSG *m, HWND filter, bool remove)
{
    pump_events();
    for (unsigned i = q_head; i != q_tail; i++) {
        MSG *q = &queue[i % QUEUE];
        if (filter && q->hwnd != filter && q->message != WM_QUIT)
            continue;
        *m = *q;
        if (remove) {                       /* close the gap */
            for (unsigned j = i; j + 1 != q_tail; j++)
                queue[j % QUEUE] = queue[(j + 1) % QUEUE];
            q_tail--;
        }
        return true;
    }
    uint64_t now = (uint64_t)sc(SYS_UPTIME, 0, 0, 0);
    for (int i = 0; i < 32; i++) {
        struct timer *t = &timers[i];
        if (t->used && now >= t->due && (!filter || t->w == filter) && (!t->w || wnd_of(t->w))) {
            memset(m, 0, sizeof(*m));
            m->hwnd = t->w;
            m->message = WM_TIMER;
            m->wParam = t->id;
            m->lParam = (LPARAM)t->proc;
            m->time = (DWORD)now;
            if (remove)
                t->due = now + t->interval;
            return true;
        }
    }
    for (struct wnd *w = all_windows; w; w = w->next_all) {
        if (w->parent || (filter && top_of(filter) != w))
            continue;
        struct wnd *p = find_invalid(w);
        if (p) {
            memset(m, 0, sizeof(*m));
            m->hwnd = p;
            m->message = WM_PAINT;
            return true;                    /* stays until BeginPaint validates it */
        }
    }
    return false;
}

DLLEXPORT BOOL WINAPI GetMessageA(MSG *m, HWND filter, unsigned min, unsigned max)
{
    (void)min; (void)max;
    while (!next_message(m, filter, true))
        sc(SYS_SLEEP, 5, 0, 0);
    return m->message != WM_QUIT;
}

DLLEXPORT BOOL WINAPI GetMessageW(MSG *m, HWND f, unsigned a, unsigned b) { return GetMessageA(m, f, a, b); }

#define PM_REMOVE 1
DLLEXPORT BOOL WINAPI PeekMessageA(MSG *m, HWND filter, unsigned min, unsigned max, unsigned flags)
{
    (void)min; (void)max;
    return next_message(m, filter, flags & PM_REMOVE);
}

DLLEXPORT BOOL WINAPI PeekMessageW(MSG *m, HWND f, unsigned a, unsigned b, unsigned fl)
{
    return PeekMessageA(m, f, a, b, fl);
}

DLLEXPORT BOOL WINAPI TranslateMessage(const MSG *m) { (void)m; return 0; }   /* see header */

DLLEXPORT LRESULT WINAPI DispatchMessageA(const MSG *m)
{
    if (m->message == WM_TIMER && m->lParam) {
        ((TIMERPROC)m->lParam)(m->hwnd, WM_TIMER, m->wParam, (DWORD)sc(SYS_UPTIME, 0, 0, 0));
        return 0;
    }
    struct wnd *w = wnd_of(m->hwnd);
    if (!w)
        return 0;
    LRESULT r = send(w, m->message, m->wParam, m->lParam);
    if (m->message == WM_PAINT && w->has_invalid) {
        PAINTSTRUCT ps;                     /* the window did not paint: validate it */
        BeginPaint(w, &ps);
        EndPaint(w, &ps);
    }
    return r;
}

DLLEXPORT LRESULT WINAPI DispatchMessageW(const MSG *m) { return DispatchMessageA(m); }

/* ------------------------------------------------------------ destroy, default procedure */

static void destroy(struct wnd *w)
{
    for (struct wnd *c = w->children; c; c = c->sibling)
        if (!c->destroyed)
            destroy(c);
    send(w, WM_DESTROY, 0, 0);
    send(w, WM_NCDESTROY, 0, 0);
    for (int i = 0; i < 32; i++)
        if (timers[i].used && timers[i].w == w)
            timers[i].used = false;
    if (focus_wnd == w)
        focus_wnd = NULL;
    if (capture == w)
        capture = NULL;
    if (menu_state_top() == w)
        menu_state_clear();
    if (w->nova >= 0)
        sc(SYS_WIN_DESTROY, w->nova, 0, 0);
    w->nova = -1;
    w->destroyed = true;                    /* the structure stays (handles may linger) */
}

DLLEXPORT BOOL WINAPI DestroyWindow(HWND h)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    destroy(w);
    return 1;
}

DLLEXPORT LRESULT WINAPI DefWindowProcA(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    switch (msg) {
    case WM_NCCREATE:
        return 1;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        HANDLE b = w->cls->background ? w->cls->background : GetSysColorBrush(5);
        FillRect((HANDLE)wp, &r, b);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETTEXT:
        copy_str(w->text, (const char *)lp, sizeof(w->text));
        invalidate(w, NULL, true);
        return 1;
    case WM_GETTEXT:
        if (!wp)
            return 0;
        copy_str((char *)lp, w->text, (size_t)wp);
        return (LRESULT)strlen((char *)lp);
    case WM_GETTEXTLENGTH:
        return (LRESULT)strlen(w->text);
    default:
        return 0;
    }
}

DLLEXPORT LRESULT WINAPI DefWindowProcW(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(h, msg, wp, lp);
}

/* ------------------------------------------------------------ DrawText */

#define DT_CENTER     0x01
#define DT_RIGHT      0x02
#define DT_VCENTER    0x04
#define DT_BOTTOM     0x08
#define DT_SINGLELINE 0x20
#define DT_CALCRECT   0x400

DLLEXPORT int WINAPI DrawTextA(HANDLE hdc, const char *s, int n, RECT *r, unsigned fmt)
{
    if (n < 0)
        n = (int)strlen(s);
    SIZE line;
    GetTextExtentPoint32A(hdc, "M", 1, &line);
    int ch = line.cy, cw = line.cx;
    /* Split into lines (single line: ignore \n). */
    int lines = 1;
    if (!(fmt & DT_SINGLELINE))
        for (int i = 0; i < n; i++)
            lines += s[i] == '\n';
    int total = lines * ch;
    if (fmt & DT_CALCRECT) {
        int widest = 0, cur = 0;
        for (int i = 0; i <= n; i++) {
            if (i == n || (s[i] == '\n' && !(fmt & DT_SINGLELINE))) {
                widest = cur > widest ? cur : widest;
                cur = 0;
            } else {
                cur++;
            }
        }
        r->right = r->left + widest * cw;
        r->bottom = r->top + total;
        return total;
    }
    int y = r->top;
    if (fmt & DT_VCENTER)
        y = (r->top + r->bottom - total) / 2;
    else if (fmt & DT_BOTTOM)
        y = r->bottom - total;
    for (int start = 0; start <= n;) {
        int end = start;
        while (end < n && !(s[end] == '\n' && !(fmt & DT_SINGLELINE)))
            end++;
        int len = end - start;
        if (len && s[start + len - 1] == '\r')
            len--;
        int x = r->left;
        if (fmt & DT_CENTER)
            x = (r->left + r->right - len * cw) / 2;
        else if (fmt & DT_RIGHT)
            x = r->right - len * cw;
        TextOutA(hdc, x, y, s + start, len);
        y += ch;
        start = end + 1;
    }
    return total;
}

DLLEXPORT int WINAPI DrawTextW(HANDLE hdc, const WCHAR *s, int n, RECT *r, unsigned fmt)
{
    char a[512];
    WCHAR tmp[512];
    if (n < 0) {
        n = 0;
        while (s[n] && n < 511)
            n++;
    }
    if (n > 511)
        n = 511;
    memcpy(tmp, s, (size_t)n * 2);
    tmp[n] = 0;
    w_to_a(tmp, a, sizeof(a));
    return DrawTextA(hdc, a, n, r, fmt);
}

/* ------------------------------------------------------------ controls */

#define BS_TYPEMASK      0x0F
#define BS_DEFPUSHBUTTON 0x01
#define BS_CHECKBOX      0x02
#define BS_AUTOCHECKBOX  0x03
#define BM_GETCHECK      0x00F0
#define BM_SETCHECK      0x00F1

static bool is_checkbox(struct wnd *b)
{
    unsigned t = b->style & BS_TYPEMASK;
    return t == BS_CHECKBOX || t == BS_AUTOCHECKBOX;
}

static void notify_click(struct wnd *b)
{
    if ((b->style & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        b->check = !b->check;
        invalidate(b, NULL, true);
    }
    if (b->parent)
        send(b->parent, WM_COMMAND, (WPARAM)((b->id & 0xFFFF) | (BN_CLICKED << 16)), (LPARAM)b);
}

static void paint_checkbox(struct wnd *b, HANDLE dc, RECT r)
{
    FillRect(dc, &r, (HANDLE)(ULONG_PTR)(15 + 1));
    int top = (int)(r.bottom - 13) / 2;
    RECT box = { 0, top, 13, top + 13 };
    FillRect(dc, &box, (HANDLE)(ULONG_PTR)(5 + 1));
    HANDLE frame = CreateSolidBrush(0x333333);
    FrameRect(dc, &box, frame);
    DeleteObject(frame);
    if (b->check) {                         /* a check mark */
        HANDLE pen = CreatePen(0, 2, 0x000000), old = SelectObject(dc, pen);
        MoveToEx(dc, 3, top + 6, NULL);
        LineTo(dc, 5, top + 9);
        LineTo(dc, 10, top + 3);
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    SetBkMode(dc, 1);
    SetTextColor(dc, 0x000000);
    RECT text = { 18, 0, r.right, r.bottom };
    DrawTextA(dc, b->text, -1, &text, DT_VCENTER | DT_SINGLELINE);
    if (focus_wnd == b) {
        HANDLE f = CreateSolidBrush(0xD77800);
        RECT fr = { 16, 0, r.right, r.bottom };
        FrameRect(dc, &fr, f);
        DeleteObject(f);
    }
}

static LRESULT WINAPI button_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *b = wnd_of(h);
    if (!b)
        return 0;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        if (is_checkbox(b)) {
            paint_checkbox(b, dc, r);
            EndPaint(h, &ps);
            return 0;
        }
        FillRect(dc, &r, (HANDLE)(ULONG_PTR)(b->pressed ? 16 + 1 : 15 + 1));
        bool def = (b->style & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
        HANDLE border = CreateSolidBrush(focus_wnd == b || def ? 0xD77800 : 0xADADAD);
        FrameRect(dc, &r, border);
        if (def) {                          /* the default button: a double frame */
            RECT in = { r.left + 1, r.top + 1, r.right - 1, r.bottom - 1 };
            FrameRect(dc, &in, border);
        }
        DeleteObject(border);
        SetBkMode(dc, 1);
        SetTextColor(dc, 0x000000);
        DrawTextA(dc, b->text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        b->pressed = true;
        capture = b;
        SetFocus(h);
        invalidate(b, NULL, true);
        return 0;
    case WM_LBUTTONUP: {
        bool was = b->pressed;
        b->pressed = false;
        capture = NULL;
        invalidate(b, NULL, true);
        int x = (int16_t)(lp & 0xFFFF), y = (int16_t)((lp >> 16) & 0xFFFF);
        if (was && x >= 0 && y >= 0 && x < b->rect.right - b->rect.left &&
            y < b->rect.bottom - b->rect.top)
            notify_click(b);
        return 0;
    }
    case WM_CHAR:
        if (wp == ' ' || (wp == '\r' && !is_checkbox(b)))
            notify_click(b);                /* keyboard activation */
        return 0;
    case BM_CLICK:
        notify_click(b);
        return 0;
    case BM_GETCHECK:
        return b->check;
    case BM_SETCHECK:
        b->check = (int)wp;
        invalidate(b, NULL, true);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        invalidate(b, NULL, true);
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

static LRESULT WINAPI static_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *s = wnd_of(h);
    if (s && msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        SetBkMode(dc, 1);
        SetTextColor(dc, 0x000000);
        DrawTextA(dc, s->text, -1, &r, (s->style & 1) ? DT_CENTER : 0);   /* SS_CENTER */
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

/* ------------------------------------------------------------ EDIT
 *
 * Single-line or ES_MULTILINE (lines end in "\r\n"). A caret, no
 * selection: EM_SETSEL moves the caret to the end position, EM_GETSEL
 * reports the caret as an empty selection. */

#define ES_MULTILINE  0x0004
#define EN_CHANGE     0x0300
#define EM_GETSEL     0x00B0
#define EM_SETSEL     0x00B1
#define EM_REPLACESEL 0x00C2
#define EM_LIMITTEXT  0x00C5
#define EDIT_MAX      4096
#define VK_END_  0x23
#define VK_HOME_ 0x24
#define VK_LEFT_ 0x25
#define VK_UP_   0x26
#define VK_RIGHT_ 0x27
#define VK_DOWN_ 0x28
#define VK_DELETE_ 0x2E

struct edit {
    char buf[EDIT_MAX];
    int len, caret, limit, scroll_x, scroll_line;
};

static struct edit *edit_of(struct wnd *w) { return w ? (struct edit *)w->ctl : NULL; }
static bool multiline(struct wnd *w) { return (w->style & ES_MULTILINE) != 0; }

static void edit_changed(struct wnd *w)
{
    invalidate(w, NULL, true);
    if (w->parent)
        send(w->parent, WM_COMMAND, (WPARAM)((w->id & 0xFFFF) | (EN_CHANGE << 16)), (LPARAM)w);
}

static int line_start(struct edit *e, int pos)
{
    while (pos > 0 && e->buf[pos - 1] != '\n')
        pos--;
    return pos;
}

static int line_end(struct edit *e, int pos)
{
    while (pos < e->len && e->buf[pos] != '\r' && e->buf[pos] != '\n')
        pos++;
    return pos;
}

static int line_index(struct edit *e, int pos)
{
    int n = 0;
    for (int i = 0; i < pos; i++)
        n += e->buf[i] == '\n';
    return n;
}

static void edit_insert(struct wnd *w, const char *t, int n)
{
    struct edit *e = edit_of(w);
    if (e->len + n > e->limit)
        n = e->limit - e->len;
    if (n <= 0)
        return;
    for (int i = e->len - 1; i >= e->caret; i--)
        e->buf[i + n] = e->buf[i];
    memcpy(e->buf + e->caret, t, (size_t)n);
    e->len += n;
    e->caret += n;
    e->buf[e->len] = 0;
}

static void edit_delete(struct edit *e, int at, int n)
{
    if (at < 0 || n <= 0 || at + n > e->len)
        return;
    for (int i = at; i + n <= e->len; i++)
        e->buf[i] = e->buf[i + n];
    e->len -= n;
    if (e->caret > at)
        e->caret = e->caret - n < at ? at : e->caret - n;
}

static void edit_set(struct wnd *w, const char *t)
{
    struct edit *e = edit_of(w);
    int n = t ? (int)strlen(t) : 0;
    if (n > e->limit)
        n = e->limit;
    memcpy(e->buf, t ? t : "", (size_t)n);
    e->buf[n] = 0;
    e->len = n;
    e->caret = 0;
    e->scroll_x = e->scroll_line = 0;
}

static void edit_paint(struct wnd *w)
{
    struct edit *e = edit_of(w);
    PAINTSTRUCT ps;
    HANDLE dc = BeginPaint(w, &ps);
    RECT r;
    GetClientRect(w, &r);
    FillRect(dc, &r, (HANDLE)(ULONG_PTR)(5 + 1));
    HANDLE border = CreateSolidBrush(focus_wnd == w ? 0xD77800 : 0x7A7A7A);
    FrameRect(dc, &r, border);
    DeleteObject(border);
    SetBkMode(dc, 1);
    SetTextColor(dc, 0x000000);
    int cols = (int)(r.right - 6) / 8, rows = (int)(r.bottom - 4) / 16;
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    int cx, cy;
    if (!multiline(w)) {
        if (e->caret < e->scroll_x)
            e->scroll_x = e->caret;
        if (e->caret > e->scroll_x + cols)
            e->scroll_x = e->caret - cols;
        int y = (int)(r.bottom - 16) / 2;
        int n = e->len - e->scroll_x;
        TextOutA(dc, 3, y, e->buf + e->scroll_x, n < cols ? n : cols);
        cx = 3 + (e->caret - e->scroll_x) * 8;
        cy = y;
    } else {
        int cl = line_index(e, e->caret);
        if (cl < e->scroll_line)
            e->scroll_line = cl;
        if (cl >= e->scroll_line + rows)
            e->scroll_line = cl - rows + 1;
        int pos = 0;
        for (int l = 0; l < e->scroll_line; l++) {     /* skip the scrolled-off lines */
            int end = line_end(e, pos);
            if (end >= e->len) {
                pos = e->len;
                break;
            }
            pos = end + (e->buf[end] == '\r' ? 2 : 1);
        }
        for (int row = 0; row < rows && pos <= e->len; row++) {
            int end = line_end(e, pos);
            int n = end - pos;
            TextOutA(dc, 3, 2 + row * 16, e->buf + pos, n < cols ? n : cols);
            if (end >= e->len)
                break;
            pos = end + (e->buf[end] == '\r' ? 2 : 1);
        }
        cx = 3 + (e->caret - line_start(e, e->caret)) * 8;
        cy = 2 + (cl - e->scroll_line) * 16;
    }
    if (focus_wnd == w)
        PatBlt(dc, cx, cy, 1, 16, 0x00000042u);   /* the caret (BLACKNESS) */
    EndPaint(w, &ps);
}

static void edit_key(struct wnd *w, unsigned vk)
{
    struct edit *e = edit_of(w);
    int c = e->caret;
    switch (vk) {
    case VK_LEFT_:
        if (c > 0)
            c -= (c >= 2 && e->buf[c - 1] == '\n' && e->buf[c - 2] == '\r') ? 2 : 1;
        break;
    case VK_RIGHT_:
        if (c < e->len)
            c += (e->buf[c] == '\r' && c + 1 < e->len && e->buf[c + 1] == '\n') ? 2 : 1;
        break;
    case VK_HOME_:
        c = multiline(w) ? line_start(e, c) : 0;
        break;
    case VK_END_:
        c = multiline(w) ? line_end(e, c) : e->len;
        break;
    case VK_UP_:
    case VK_DOWN_: {
        if (!multiline(w))
            return;
        int col = c - line_start(e, c), start;
        if (vk == VK_UP_) {
            if (line_start(e, c) == 0)
                return;
            start = line_start(e, line_start(e, c) - 1);
        } else {
            int end = line_end(e, c);
            if (end >= e->len)
                return;
            start = end + (e->buf[end] == '\r' ? 2 : 1);
        }
        int lend = line_end(e, start);
        c = start + col < lend ? start + col : lend;
        break;
    }
    case VK_DELETE_:
        if (c < e->len) {
            edit_delete(e, c, (e->buf[c] == '\r' && c + 1 < e->len && e->buf[c + 1] == '\n') ? 2 : 1);
            edit_changed(w);
        }
        return;
    default:
        return;
    }
    e->caret = c;
    invalidate(w, NULL, true);
}

static LRESULT WINAPI edit_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct edit *e = edit_of(w);
    if (!w)
        return 0;
    switch (msg) {
    case WM_CREATE:
        w->ctl = e = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(struct edit));
        if (!e)
            return -1;
        e->limit = EDIT_MAX - 1;
        edit_set(w, w->text);
        return 0;
    case WM_DESTROY:
        RtlFreeHeap(heap(), 0, e);
        w->ctl = NULL;
        return 0;
    case WM_PAINT:
        edit_paint(w);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        invalidate(w, NULL, true);
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        int x = (int16_t)(lp & 0xFFFF), y = (int16_t)((lp >> 16) & 0xFFFF);
        int pos = 0;
        if (multiline(w)) {
            int line = e->scroll_line + (y - 2) / 16;
            for (int l = 0; l < line && pos < e->len; l++) {
                int end = line_end(e, pos);
                if (end >= e->len) { pos = end; break; }
                pos = end + (e->buf[end] == '\r' ? 2 : 1);
            }
            pos = line_start(e, pos);
        } else {
            pos = e->scroll_x;
        }
        int col = (x - 3 + 4) / 8, lend = line_end(e, pos);
        e->caret = pos + (col < 0 ? 0 : col) < lend ? pos + (col < 0 ? 0 : col) : lend;
        invalidate(w, NULL, true);
        return 0;
    }
    case WM_KEYDOWN:
        edit_key(w, (unsigned)wp);
        return 0;
    case WM_CHAR:
        if (wp == '\b') {
            if (e->caret > 0) {
                int n = (e->caret >= 2 && e->buf[e->caret - 1] == '\n' && e->buf[e->caret - 2] == '\r') ? 2 : 1;
                edit_delete(e, e->caret - n, n);
                edit_changed(w);
            }
        } else if (wp == '\r') {
            if (multiline(w)) {
                edit_insert(w, "\r\n", 2);
                edit_changed(w);
            }
        } else if (wp >= 0x20 && wp < 0x7F) {
            char ch = (char)wp;
            edit_insert(w, &ch, 1);
            edit_changed(w);
        }
        return 0;
    case WM_SETTEXT:
        edit_set(w, (const char *)lp);
        edit_changed(w);
        return 1;
    case WM_GETTEXT:
        if (!wp)
            return 0;
        copy_str((char *)lp, e->buf, (size_t)wp);
        return (LRESULT)strlen((char *)lp);
    case WM_GETTEXTLENGTH:
        return e->len;
    case EM_GETSEL:
        if (wp)
            *(DWORD *)wp = (DWORD)e->caret;
        if (lp)
            *(DWORD *)lp = (DWORD)e->caret;
        return (LRESULT)((e->caret & 0xFFFF) | ((e->caret & 0xFFFF) << 16));
    case EM_SETSEL: {
        int end = (int)(LONG)lp;
        e->caret = end < 0 || end > e->len ? e->len : end;
        invalidate(w, NULL, true);
        return 0;
    }
    case EM_REPLACESEL:
        if (lp) {
            edit_insert(w, (const char *)lp, (int)strlen((const char *)lp));
            edit_changed(w);
        }
        return 0;
    case EM_LIMITTEXT:
        e->limit = wp && wp < EDIT_MAX - 1 ? (int)wp : EDIT_MAX - 1;
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

/* ------------------------------------------------------------ menus
 *
 * The menu bar is a 20-pixel strip at the top of the window buffer; the
 * client area starts below it. F10 opens the first menu, arrows move,
 * Enter chooses, Esc closes; the mouse works on the bar and the open
 * menu. A choice is posted as WM_COMMAND(id). No Alt accelerators. */

#define MF_GRAYED    0x0001
#define MF_DISABLED  0x0002
#define MF_CHECKED   0x0008
#define MF_POPUP     0x0010
#define MF_SEPARATOR 0x0800
#define MF_BYPOSITION 0x0400
#define WM_INITMENU      0x0116
#define WM_INITMENUPOPUP 0x0117
#define MENU_MAGIC 0x4D454E55u              /* "MENU" */

struct mitem {
    unsigned flags;
    ULONG_PTR id;
    char text[64];
    struct menu *sub;
};

struct menu {
    uint32_t magic;
    int n;
    struct mitem items[32];
};

static struct menu *menu_of(HANDLE h)
{
    struct menu *m = h;
    return m && m->magic == MENU_MAGIC ? m : NULL;
}

static bool menu_attach(struct wnd *w, HANDLE hm)
{
    w->menu = menu_of(hm);
    return w->menu != NULL;
}

static HANDLE menu_new(void)
{
    struct menu *m = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*m));
    if (m)
        m->magic = MENU_MAGIC;
    return m;
}

DLLEXPORT HANDLE WINAPI CreateMenu(void) { return menu_new(); }
DLLEXPORT HANDLE WINAPI CreatePopupMenu(void) { return menu_new(); }

DLLEXPORT BOOL WINAPI AppendMenuA(HANDLE hm, unsigned flags, ULONG_PTR id, const char *text)
{
    struct menu *m = menu_of(hm);
    if (!m || m->n >= 32)
        return 0;
    struct mitem *it = &m->items[m->n];
    memset(it, 0, sizeof(*it));
    it->flags = flags;
    if (flags & MF_POPUP) {
        it->sub = menu_of((HANDLE)id);
        if (!it->sub)
            return 0;
    } else {
        it->id = id;
    }
    if (!(flags & MF_SEPARATOR))
        copy_str(it->text, text, sizeof(it->text));
    m->n++;
    return 1;
}

DLLEXPORT BOOL WINAPI AppendMenuW(HANDLE hm, unsigned flags, ULONG_PTR id, const WCHAR *text)
{
    char a[64];
    w_to_a(text, a, sizeof(a));
    return AppendMenuA(hm, flags, id, (flags & MF_SEPARATOR) ? NULL : a);
}

DLLEXPORT HANDLE WINAPI GetSubMenu(HANDLE hm, int pos)
{
    struct menu *m = menu_of(hm);
    return m && pos >= 0 && pos < m->n ? m->items[pos].sub : NULL;
}

static struct mitem *find_item(struct menu *m, unsigned what, unsigned flags)
{
    if (!m)
        return NULL;
    if (flags & MF_BYPOSITION)
        return what < (unsigned)m->n ? &m->items[what] : NULL;
    for (int i = 0; i < m->n; i++) {
        if (!m->items[i].sub && m->items[i].id == what && !(m->items[i].flags & MF_SEPARATOR))
            return &m->items[i];
        struct mitem *r = find_item(m->items[i].sub, what, flags);
        if (r)
            return r;
    }
    return NULL;
}

DLLEXPORT BOOL WINAPI EnableMenuItem(HANDLE hm, unsigned what, unsigned flags)
{
    struct mitem *it = find_item(menu_of(hm), what, flags);
    if (!it)
        return -1;
    BOOL old = it->flags & (MF_GRAYED | MF_DISABLED);
    it->flags = (it->flags & ~(MF_GRAYED | MF_DISABLED)) | (flags & (MF_GRAYED | MF_DISABLED));
    return old;
}

DLLEXPORT DWORD WINAPI CheckMenuItem(HANDLE hm, unsigned what, unsigned flags)
{
    struct mitem *it = find_item(menu_of(hm), what, flags);
    if (!it)
        return (DWORD)-1;
    DWORD old = it->flags & MF_CHECKED;
    it->flags = (it->flags & ~MF_CHECKED) | (flags & MF_CHECKED);
    return old;
}

DLLEXPORT BOOL WINAPI DestroyMenu(HANDLE hm)
{
    struct menu *m = menu_of(hm);
    if (!m)
        return 0;
    for (int i = 0; i < m->n; i++)
        if (m->items[i].sub)
            DestroyMenu(m->items[i].sub);
    m->magic = 0;
    RtlFreeHeap(heap(), 0, m);
    return 1;
}

static struct {
    struct wnd *top;
    int bar, item;
    bool open;
} ms;

static struct wnd *menu_state_top(void) { return ms.open ? ms.top : NULL; }
static void menu_state_clear(void) { ms.open = false; ms.top = NULL; }

static int label_len(const char *t)
{
    int n = 0;
    for (; *t; t++)
        n += *t != '&';
    return n;
}

static void label_out(HANDLE dc, int x, int y, const char *t)
{
    char buf[64];
    int n = 0;
    for (; *t && n < 63; t++)
        if (*t != '&')
            buf[n++] = *t;
    TextOutA(dc, x, y, buf, n);
}

static int bar_x(struct menu *m, int index)
{
    int x = 4;
    for (int i = 0; i < index && i < m->n; i++)
        x += label_len(m->items[i].text) * 8 + 16;
    return x;
}

static int popup_width(struct menu *m)
{
    int w = 0;
    for (int i = 0; i < m->n; i++)
        w = label_len(m->items[i].text) > w ? label_len(m->items[i].text) : w;
    return w * 8 + 48;
}

static int item_y(struct menu *m, int index)
{
    int y = 2;
    for (int i = 0; i < index; i++)
        y += (m->items[i].flags & MF_SEPARATOR) ? 8 : 20;
    return y;
}

static void menu_draw(struct wnd *top)
{
    struct menu *m = top->menu;
    HANDLE dc = NovaGdiCreateSurfaceDC(top->px, top->buf_w, top->buf_h, top->buf_w, 0, 0, NULL);
    if (!dc)
        return;
    RECT bar = { 0, 0, top->buf_w, MENU_BAR_H };
    FillRect(dc, &bar, (HANDLE)(ULONG_PTR)(15 + 1));
    SetBkMode(dc, 1);
    bool open = ms.open && ms.top == top;
    for (int i = 0; i < m->n; i++) {
        int x = bar_x(m, i), wdt = label_len(m->items[i].text) * 8 + 16;
        if (open && i == ms.bar) {
            HANDLE hl = CreateSolidBrush(0xFFE8CC);          /* light blue (BGR) */
            RECT r = { x, 0, x + wdt, MENU_BAR_H };
            FillRect(dc, &r, hl);
            DeleteObject(hl);
        }
        SetTextColor(dc, (m->items[i].flags & MF_GRAYED) ? 0x6D6D6D : 0x000000);
        label_out(dc, x + 8, 2, m->items[i].text);
    }
    struct menu *sub = open && ms.bar < m->n ? m->items[ms.bar].sub : NULL;
    if (sub) {
        int x = bar_x(m, ms.bar), y = MENU_BAR_H, wdt = popup_width(sub), hgt = item_y(sub, sub->n) + 2;
        RECT r = { x, y, x + wdt, y + hgt };
        FillRect(dc, &r, (HANDLE)(ULONG_PTR)(15 + 1));
        HANDLE border = CreateSolidBrush(0xA0A0A0);
        FrameRect(dc, &r, border);
        DeleteObject(border);
        for (int i = 0; i < sub->n; i++) {
            struct mitem *it = &sub->items[i];
            int iy = y + item_y(sub, i);
            if (it->flags & MF_SEPARATOR) {
                RECT line = { x + 4, iy + 3, x + wdt - 4, iy + 4 };
                FillRect(dc, &line, border = CreateSolidBrush(0xC0C0C0));
                DeleteObject(border);
                continue;
            }
            if (i == ms.item) {
                HANDLE hl = CreateSolidBrush(0xF7C991);
                RECT hr = { x + 2, iy, x + wdt - 2, iy + 20 };
                FillRect(dc, &hr, hl);
                DeleteObject(hl);
            }
            SetTextColor(dc, (it->flags & MF_GRAYED) ? 0x6D6D6D : 0x000000);
            if (it->flags & MF_CHECKED)
                TextOutA(dc, x + 8, iy + 2, "*", 1);
            label_out(dc, x + 24, iy + 2, it->text);
        }
    }
    DeleteDC(dc);
}

static bool selectable(struct mitem *it) { return !(it->flags & (MF_SEPARATOR | MF_GRAYED | MF_DISABLED)); }

static int first_item(struct menu *sub)
{
    for (int i = 0; sub && i < sub->n; i++)
        if (selectable(&sub->items[i]))
            return i;
    return -1;
}

static void menu_open(struct wnd *top, int bar)
{
    struct menu *m = top->menu;
    if (!ms.open)
        send(top, WM_INITMENU, (WPARAM)m, 0);
    ms.top = top;
    ms.bar = bar;
    ms.open = true;
    struct menu *sub = m->items[bar].sub;
    ms.item = first_item(sub);
    if (sub)
        send(top, WM_INITMENUPOPUP, (WPARAM)sub, (LPARAM)bar);
    present(top);
}

static void menu_close(void)
{
    struct wnd *top = ms.top;
    ms.open = false;
    if (top && wnd_of(top)) {
        invalidate(top, NULL, true);        /* repaint what the menu covered */
        present(top);
    }
}

static void menu_choose(struct wnd *top, struct mitem *it)
{
    if (!it || !selectable(it) || it->sub)
        return;
    menu_close();
    post(top, WM_COMMAND, (WPARAM)(it->id & 0xFFFF), 0);
}

#define K_UP 0x80
#define K_DOWN 0x81
#define K_LEFT 0x82
#define K_RIGHT 0x83
#define K_F10 0x99

static bool menu_key(struct wnd *top, unsigned key)
{
    struct menu *m = top->menu;
    if (!ms.open || ms.top != top) {
        if (key == K_F10 && m && m->n) {
            menu_open(top, 0);
            return true;
        }
        return false;
    }
    struct menu *sub = m->items[ms.bar].sub;
    switch (key) {
    case 27:
    case K_F10:
        menu_close();
        break;
    case K_LEFT:
    case K_RIGHT:
        menu_open(top, (ms.bar + (key == K_RIGHT ? 1 : m->n - 1)) % m->n);
        break;
    case K_UP:
    case K_DOWN:
        if (sub && ms.item >= 0) {
            int i = ms.item;
            for (int k = 0; k < sub->n; k++) {
                i = (i + (key == K_DOWN ? 1 : sub->n - 1)) % sub->n;
                if (selectable(&sub->items[i]))
                    break;
            }
            ms.item = i;
            present(top);
        }
        break;
    case '\n':
    case '\r':
        if (sub)
            menu_choose(top, ms.item >= 0 ? &sub->items[ms.item] : NULL);
        else
            menu_choose(top, &m->items[ms.bar]);   /* a command directly on the bar */
        break;
    default:
        break;                              /* swallowed while the menu is open */
    }
    return true;
}

static bool menu_mouse(struct wnd *top, unsigned type, int x, int y)
{
    struct menu *m = top->menu;
    if (!m)
        return false;
    int bar = -1;
    if (y >= 0 && y < MENU_BAR_H)
        for (int i = 0; i < m->n; i++)
            if (x >= bar_x(m, i) && x < bar_x(m, i) + label_len(m->items[i].text) * 8 + 16)
                bar = i;
    if (!ms.open || ms.top != top) {
        if (type == EV_MOUSE_DOWN && bar >= 0) {
            if (m->items[bar].sub)
                menu_open(top, bar);
            else
                menu_choose(top, &m->items[bar]);
            return true;
        }
        return y < MENU_BAR_H;
    }
    struct menu *sub = m->items[ms.bar].sub;
    int px = bar_x(m, ms.bar), item = -1;
    if (sub && x >= px && x < px + popup_width(sub) && y >= MENU_BAR_H)
        for (int i = 0; i < sub->n; i++) {
            int iy = MENU_BAR_H + item_y(sub, i);
            if (y >= iy && y < iy + ((sub->items[i].flags & MF_SEPARATOR) ? 8 : 20))
                item = i;
        }
    if (type == EV_MOUSE_MOVE) {
        if (item >= 0 && selectable(&sub->items[item]) && item != ms.item) {
            ms.item = item;
            present(top);
        }
        return true;
    }
    if (type != EV_MOUSE_DOWN)
        return true;
    if (item >= 0)
        menu_choose(top, &sub->items[item]);
    else if (bar >= 0 && bar != ms.bar)
        menu_open(top, bar);
    else
        menu_close();
    return true;
}

DLLEXPORT BOOL WINAPI SetMenu(HWND h, HANDLE hm)
{
    struct wnd *w = wnd_of(h);
    if (!w || w->parent || (hm && !menu_of(hm)))
        return 0;
    if (ms.open && ms.top == w)
        menu_close();
    w->menu = menu_of(hm);
    int mh = w->menu ? MENU_BAR_H : 0;
    if (mh != w->menu_h) {                  /* the client area shrinks or grows */
        w->menu_h = mh;
        w->rect.bottom = w->buf_h - mh;
        send(w, WM_SIZE, 0, (LPARAM)(w->rect.right | ((LPARAM)w->rect.bottom << 16)));
        invalidate(w, NULL, true);
    }
    present(w);
    return 1;
}

DLLEXPORT HANDLE WINAPI GetMenu(HWND h)
{
    struct wnd *w = wnd_of(h);
    return w ? w->menu : NULL;
}

DLLEXPORT BOOL WINAPI DrawMenuBar(HWND h)
{
    struct wnd *w = wnd_of(h);
    if (!w || !w->menu)
        return 0;
    present(w);
    return 1;
}

/* ------------------------------------------------------------ LoadString */

#define RT_STRING 6
#define RT_DIALOG 5

/* String tables hold 16 counted UTF-16 strings per resource; resource
 * number id / 16 + 1. buf_len == 0: *buf receives a pointer into the
 * resource (read-only, not terminated), as on Windows. */
DLLEXPORT int WINAPI LoadStringW(HANDLE inst, unsigned id, WCHAR *buf, int buf_len)
{
    PVOID r = FindResourceW(inst, (const WCHAR *)(ULONG_PTR)(id / 16 + 1),
                            (const WCHAR *)(ULONG_PTR)RT_STRING);
    const WORD *p = r ? LoadResource(inst, r) : NULL;
    if (!p)
        return 0;
    for (unsigned i = 0; i < id % 16; i++)
        p += 1 + p[0];
    int len = p[0];
    if (!buf_len) {
        *(const WORD **)buf = p + 1;
        return len;
    }
    int n = len < buf_len - 1 ? len : buf_len - 1;
    for (int i = 0; i < n; i++)
        buf[i] = p[1 + i];
    buf[n] = 0;
    return n;
}

DLLEXPORT int WINAPI LoadStringA(HANDLE inst, unsigned id, char *buf, int buf_len)
{
    WCHAR w[512];
    if (buf_len <= 0)
        return 0;
    int n = LoadStringW(inst, id, w, buf_len < 512 ? buf_len : 512);
    for (int i = 0; i < n; i++)
        buf[i] = w[i] < 0x80 ? (char)w[i] : '?';
    buf[n] = 0;
    return n;
}

/* ------------------------------------------------------------ dialogs
 *
 * Templates (DIALOG and DIALOGEX) become a "#32770" window with child
 * controls. Dialog units: the system font is 8x16, so one horizontal unit
 * (1/4 char width) and one vertical unit (1/8 char height) are 2 pixels. */

typedef intptr_t (WINAPI *DLGPROC)(HWND, unsigned, WPARAM, LPARAM);
#define WM_INITDIALOG 0x0110
#define WS_TABSTOP    0x00010000u
#define ES_WANTRETURN 0x1000
#define IDOK_     1
#define IDCANCEL_ 2

struct dialog {
    DLGPROC proc;
    bool ended;
    intptr_t result;
    int def_id;
};

static struct dialog *dialog_of(struct wnd *w)
{
    return w && w->cls && name_eq(w->cls->name, "#32770") ? (struct dialog *)w->ctl : NULL;
}

static LRESULT WINAPI dialog_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct dialog *d = dialog_of(w);
    if (d && d->proc) {
        intptr_t r = d->proc(h, msg, wp, lp);
        if (r)
            return msg == WM_INITDIALOG ? r : (msg == WM_ERASEBKGND ? r : 0);
    }
    switch (msg) {
    case WM_CLOSE:                          /* the close box means Cancel */
        send(w, WM_COMMAND, IDCANCEL_, 0);
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

DLLEXPORT BOOL WINAPI EndDialog(HWND h, intptr_t result)
{
    struct dialog *d = dialog_of(wnd_of(h));
    if (!d)
        return 0;
    d->ended = true;
    d->result = result;
    return 1;
}

/* sz_Or_Ord: 0 = none, 0xFFFF + ordinal, or a UTF-16 string. */
static const WORD *sz_or_ord(const WORD *p, char *text, size_t size, WORD *ord)
{
    if (ord)
        *ord = 0;
    if (text)
        text[0] = 0;
    if (p[0] == 0xFFFF) {
        if (ord)
            *ord = p[1];
        return p + 2;
    }
    size_t n = 0;
    for (; *p; p++)
        if (text && n + 1 < size)
            text[n++] = *p < 0x80 ? (char)*p : '?';
    if (text)
        text[n] = 0;
    return p + 1;
}

/* Children in creation order (the list is newest first). */
static int children_of(struct wnd *w, struct wnd **out, int max)
{
    int n = 0;
    for (struct wnd *c = w->children; c && n < max; c = c->sibling)
        if (!c->destroyed)
            out[n++] = c;
    for (int i = 0; i < n / 2; i++) {
        struct wnd *t = out[i];
        out[i] = out[n - 1 - i];
        out[n - 1 - i] = t;
    }
    return n;
}

static struct wnd *next_tabstop(struct wnd *dlg, struct wnd *from)
{
    struct wnd *list[64];
    int n = children_of(dlg, list, 64), at = -1;
    for (int i = 0; i < n; i++)
        if (list[i] == from)
            at = i;
    for (int k = 1; k <= n; k++) {
        struct wnd *c = list[(at + k + n) % n];
        if ((c->style & WS_TABSTOP) && c->visible && !(c->style & WS_DISABLED))
            return c;
    }
    return NULL;
}

static HWND create_dialog(const BYTE *t, HWND parent, DLGPROC proc, LPARAM param)
{
    const WORD *p = (const WORD *)t;
    bool ex = p[0] == 1 && p[1] == 0xFFFF;
    DWORD style, exstyle;
    int count, x, y, cx, cy;
    if (ex) {
        exstyle = *(const DWORD *)(p + 4);
        style = *(const DWORD *)(p + 6);
        count = p[8];
        x = (int16_t)p[9]; y = (int16_t)p[10]; cx = (int16_t)p[11]; cy = (int16_t)p[12];
        p += 13;
    } else {
        style = *(const DWORD *)p;
        exstyle = *(const DWORD *)(p + 2);
        count = p[4];
        x = (int16_t)p[5]; y = (int16_t)p[6]; cx = (int16_t)p[7]; cy = (int16_t)p[8];
        p += 9;
    }
    (void)x; (void)y;
    char title[128];
    p = sz_or_ord(p, NULL, 0, NULL);                 /* menu (not supported in dialogs) */
    p = sz_or_ord(p, NULL, 0, NULL);                 /* class */
    p = sz_or_ord(p, title, sizeof(title), NULL);
    if (style & 0x40) {                              /* DS_SETFONT: the font is ignored */
        p += ex ? 3 : 1;                             /* point size (+ weight, italic/charset) */
        p = sz_or_ord(p, NULL, 0, NULL);
    }
    builtin_classes();
    HWND dlg = CreateWindowExA(exstyle, "#32770", title, style & ~(WS_VISIBLE | WS_CHILD), 0, 0,
                               cx * 2 + 2 * FRAME_X, cy * 2 + FRAME_TOP + FRAME_BOTTOM, parent,
                               NULL, NULL, NULL);
    if (!dlg)
        return NULL;
    struct dialog *d = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*d));
    if (!d) {
        DestroyWindow(dlg);
        return NULL;
    }
    d->proc = proc;
    d->def_id = IDOK_;
    dlg->ctl = d;

    for (int i = 0; i < count; i++) {
        p = (const WORD *)(((ULONG_PTR)p + 3) & ~(ULONG_PTR)3);   /* DWORD aligned */
        DWORD is, iex;
        int ix, iy, icx, icy;
        unsigned id;
        if (ex) {
            iex = *(const DWORD *)(p + 2);
            is = *(const DWORD *)(p + 4);
            ix = (int16_t)p[6]; iy = (int16_t)p[7]; icx = (int16_t)p[8]; icy = (int16_t)p[9];
            id = *(const DWORD *)(p + 10);
            p += 12;
        } else {
            is = *(const DWORD *)p;
            iex = *(const DWORD *)(p + 2);
            ix = (int16_t)p[4]; iy = (int16_t)p[5]; icx = (int16_t)p[6]; icy = (int16_t)p[7];
            id = p[8];
            p += 9;
        }
        char cls[64], text[256];
        WORD atom, ord;
        p = sz_or_ord(p, cls, sizeof(cls), &atom);
        p = sz_or_ord(p, text, sizeof(text), &ord);
        WORD extra = *p++;
        p = (const WORD *)((const BYTE *)p + extra);
        const char *cname = cls;
        if (atom == 0x80)
            cname = "BUTTON";
        else if (atom == 0x81)
            cname = "EDIT";
        else if (atom == 0x82)
            cname = "STATIC";
        else if (atom) {
            log_line("user32: dialog control class not supported, shown as STATIC\n", NULL, NULL);
            cname = "STATIC";
        }
        if (name_eq(cname, "BUTTON") && (is & BS_TYPEMASK) == BS_DEFPUSHBUTTON)
            d->def_id = (int)id;
        CreateWindowExA(iex, cname, text, is | WS_CHILD, ix * 2, iy * 2, icx * 2, icy * 2, dlg,
                        (HANDLE)(ULONG_PTR)id, NULL, NULL);
    }
    struct wnd *first = next_tabstop(dlg, NULL);
    if (send(dlg, WM_INITDIALOG, (WPARAM)first, param) && first)
        SetFocus(first);
    else if (!focus_wnd || top_of(focus_wnd) != dlg)
        SetFocus(dlg);
    ShowWindow(dlg, 1);
    return dlg;
}

DLLEXPORT HWND WINAPI CreateDialogIndirectParamA(HANDLE inst, const void *tmpl, HWND parent,
                                                 DLGPROC proc, LPARAM param)
{
    (void)inst;
    return tmpl ? create_dialog(tmpl, parent, proc, param) : NULL;
}

DLLEXPORT HWND WINAPI CreateDialogParamA(HANDLE inst, const char *name, HWND parent, DLGPROC proc,
                                         LPARAM param)
{
    PVOID r = FindResourceA(inst, name, (const char *)(ULONG_PTR)RT_DIALOG);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? create_dialog(t, parent, proc, param) : NULL;
}

DLLEXPORT HWND WINAPI CreateDialogParamW(HANDLE inst, const WCHAR *name, HWND parent, DLGPROC proc,
                                         LPARAM param)
{
    PVOID r = FindResourceW(inst, name, (const WCHAR *)(ULONG_PTR)RT_DIALOG);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? create_dialog(t, parent, proc, param) : NULL;
}

#define VK_TAB_ 0x09
#define VK_RETURN_ 0x0D
#define VK_ESCAPE_ 0x1B

/* Dialog keyboard: Tab = next control, Enter = the focused push button or
 * the default button, Esc = IDCANCEL. Dispatches everything else. */
DLLEXPORT BOOL WINAPI IsDialogMessageA(HWND h, MSG *m)
{
    struct wnd *dlg = wnd_of(h), *target = wnd_of(m->hwnd);
    if (!dlg || !target || top_of(target) != dlg)
        return 0;
    struct dialog *d = dialog_of(dlg);
    struct wnd *f = focus_wnd && wnd_of(focus_wnd) && top_of(focus_wnd) == dlg ? focus_wnd : NULL;
    bool want_return = f && f->cls && name_eq(f->cls->name, "EDIT") && (f->style & ES_WANTRETURN);
    if ((m->message == WM_KEYDOWN || m->message == WM_KEYUP) &&
        (m->wParam == VK_TAB_ || m->wParam == VK_ESCAPE_ || (m->wParam == VK_RETURN_ && !want_return)))
        return 1;                           /* the WM_CHAR does the work */
    if (m->message == WM_CHAR) {
        if (m->wParam == '\t') {
            struct wnd *n = next_tabstop(dlg, f);
            if (n)
                SetFocus(n);
            return 1;
        }
        if (m->wParam == 27) {
            send(dlg, WM_COMMAND, IDCANCEL_, (LPARAM)GetDlgItem(dlg, IDCANCEL_));
            return 1;
        }
        if (m->wParam == '\r' && !want_return) {
            if (f && f->cls && name_eq(f->cls->name, "BUTTON") && !is_checkbox(f)) {
                send(f, BM_CLICK, 0, 0);
            } else {
                int id = d ? d->def_id : IDOK_;
                send(dlg, WM_COMMAND, (WPARAM)id, (LPARAM)GetDlgItem(dlg, id));
            }
            return 1;
        }
    }
    DispatchMessageA(m);
    return 1;
}

DLLEXPORT BOOL WINAPI IsDialogMessageW(HWND h, MSG *m) { return IsDialogMessageA(h, m); }

static intptr_t run_modal(HWND dlg)
{
    struct dialog *d = dialog_of(dlg);
    if (!d)
        return -1;
    MSG m;
    while (!d->ended) {
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam); /* keep WM_QUIT for the caller */
            break;
        }
        struct wnd *t = wnd_of(m.hwnd);
        if (IsDialogMessageA(dlg, &m))
            continue;
        if (t && m.message != WM_PAINT && m.message != WM_TIMER)
            continue;                       /* modal: input to other windows is dropped */
        DispatchMessageA(&m);
    }
    intptr_t r = d->result;
    DestroyWindow(dlg);
    RtlFreeHeap(heap(), 0, d);
    return r;
}

DLLEXPORT intptr_t WINAPI DialogBoxIndirectParamA(HANDLE inst, const void *tmpl, HWND parent,
                                                  DLGPROC proc, LPARAM param)
{
    HWND dlg = CreateDialogIndirectParamA(inst, tmpl, parent, proc, param);
    return dlg ? run_modal(dlg) : -1;
}

DLLEXPORT intptr_t WINAPI DialogBoxParamA(HANDLE inst, const char *name, HWND parent, DLGPROC proc,
                                          LPARAM param)
{
    HWND dlg = CreateDialogParamA(inst, name, parent, proc, param);
    return dlg ? run_modal(dlg) : -1;
}

DLLEXPORT intptr_t WINAPI DialogBoxParamW(HANDLE inst, const WCHAR *name, HWND parent, DLGPROC proc,
                                          LPARAM param)
{
    HWND dlg = CreateDialogParamW(inst, name, parent, proc, param);
    return dlg ? run_modal(dlg) : -1;
}

DLLEXPORT unsigned WINAPI GetDlgItemTextA(HWND h, int id, char *buf, int max)
{
    HWND c = GetDlgItem(h, id);
    if (!c) {
        if (max > 0)
            buf[0] = 0;
        return 0;
    }
    return (unsigned)GetWindowTextA(c, buf, max);
}

DLLEXPORT BOOL WINAPI SetDlgItemTextA(HWND h, int id, const char *t)
{
    HWND c = GetDlgItem(h, id);
    return c ? SetWindowTextA(c, t) : 0;
}

DLLEXPORT unsigned WINAPI GetDlgItemInt(HWND h, int id, BOOL *ok, BOOL is_signed)
{
    char buf[32];
    if (ok)
        *ok = 0;
    if (!GetDlgItemTextA(h, id, buf, sizeof(buf)))
        return 0;
    const char *p = buf;
    while (*p == ' ')
        p++;
    bool neg = is_signed && *p == '-';
    if (neg)
        p++;
    if (*p < '0' || *p > '9')
        return 0;
    long long v = 0;
    for (; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (*p - '0');
    while (*p == ' ')
        p++;
    if (*p || v > 0xFFFFFFFFll)
        return 0;
    if (ok)
        *ok = 1;
    return (unsigned)(neg ? -v : v);
}

DLLEXPORT BOOL WINAPI SetDlgItemInt(HWND h, int id, unsigned v, BOOL is_signed)
{
    char buf[16];
    int n = 15;
    buf[15] = 0;
    bool neg = is_signed && (int)v < 0;
    unsigned u = neg ? (unsigned)-(int)v : v;
    do {
        buf[--n] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (neg)
        buf[--n] = '-';
    return SetDlgItemTextA(h, id, buf + n);
}

DLLEXPORT LRESULT WINAPI SendDlgItemMessageA(HWND h, int id, unsigned msg, WPARAM wp, LPARAM lp)
{
    HWND c = GetDlgItem(h, id);
    return c ? send(c, msg, wp, lp) : 0;
}

DLLEXPORT BOOL WINAPI CheckDlgButton(HWND h, int id, unsigned state)
{
    return SendDlgItemMessageA(h, id, BM_SETCHECK, state, 0) == 0 && GetDlgItem(h, id);
}

DLLEXPORT unsigned WINAPI IsDlgButtonChecked(HWND h, int id)
{
    return (unsigned)SendDlgItemMessageA(h, id, BM_GETCHECK, 0, 0);
}

DLLEXPORT BOOL WINAPI MapDialogRect(HWND h, RECT *r)
{
    (void)h;
    r->left *= 2;
    r->right *= 2;
    r->top *= 2;
    r->bottom *= 2;
    return 1;
}

DLLEXPORT LONG WINAPI GetDialogBaseUnits(void) { return (16 << 16) | 8; }

/* ------------------------------------------------------------ MessageBox */

#define IDOK 1
#define MB_TEXT_ID 100

struct msgbox { bool done; };

static LRESULT WINAPI msgbox_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct msgbox *st = w ? (struct msgbox *)w->userdata : NULL;
    switch (msg) {
    case WM_COMMAND:
        if ((wp & 0xFFFF) == IDOK && st)
            st->done = true;
        return 0;
    case WM_CHAR:
        if ((wp == '\r' || wp == ' ' || wp == 27) && st)
            st->done = true;
        return 0;
    case WM_CLOSE:
        if (st)
            st->done = true;
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

DLLEXPORT int WINAPI MessageBoxA(HWND owner, const char *text, const char *caption, unsigned type)
{
    (void)owner; (void)type;
    if (!caption)
        caption = "Error";
    if (!text)
        text = "";
    log_line("user32: MessageBoxA(\"", caption, "\")\n");
    builtin_classes();
    if (!find_class("NovaMessageBox"))
        register_class("NovaMessageBox", msgbox_proc, (HANDLE)(ULONG_PTR)(5 + 1));
    struct msgbox st = { false };
    /* Client area 420x150: text above, OK button bottom right. */
    HWND w = CreateWindowExA(0, "NovaMessageBox", caption, 0, 0, 0, 420 + 2 * FRAME_X,
                             150 + FRAME_TOP + FRAME_BOTTOM, NULL, NULL, NULL, NULL);
    if (!w) {
        log_line("user32: MessageBoxA -> IDOK (no window: text mode)\n", NULL, NULL);
        return IDOK;
    }
    w->userdata = (LONG_PTR)&st;
    CreateWindowExA(0, "STATIC", text, WS_CHILD | WS_VISIBLE, 20, 20, 380, 80, w,
                    (HANDLE)(ULONG_PTR)MB_TEXT_ID, NULL, NULL);
    HWND ok = CreateWindowExA(0, "BUTTON", "OK", WS_CHILD | WS_VISIBLE, 310, 108, 90, 28, w,
                              (HANDLE)(ULONG_PTR)IDOK, NULL, NULL);
    ShowWindow(w, 1);
    SetFocus(ok);
    MSG m;
    while (!st.done && GetMessageA(&m, NULL, 0, 0)) {
        if (wnd_of(m.hwnd) && top_of(m.hwnd) != w && m.message != WM_PAINT && m.message != WM_TIMER)
            continue;                       /* modal: input to other windows is dropped */
        DispatchMessageA(&m);
    }
    if (m.message == WM_QUIT && !st.done)
        PostQuitMessage((int)m.wParam);     /* keep the quit for the caller's loop */
    DestroyWindow(w);
    log_line("user32: MessageBoxA -> IDOK\n", NULL, NULL);
    return IDOK;
}

DLLEXPORT int WINAPI MessageBoxW(HWND owner, const WCHAR *text, const WCHAR *caption, unsigned type)
{
    char t[512], c[128];
    w_to_a(text, t, sizeof(t));
    w_to_a(caption, c, sizeof(c));
    return MessageBoxA(owner, t, caption ? c : NULL, type);
}

/* ------------------------------------------------------------ misc */

DLLEXPORT int WINAPI GetSystemMetrics(int i)
{
    switch (i) {
    case 0:  return 1280;                   /* SM_CXSCREEN: the NovaOS desktop (no query yet) */
    case 1:  return 800;                    /* SM_CYSCREEN */
    case 4:  return FRAME_TOP - 8;          /* SM_CYCAPTION */
    case 32: return FRAME_X;                /* SM_CXFRAME */
    case 33: return FRAME_BOTTOM;           /* SM_CYFRAME */
    default: return 0;
    }
}

DLLEXPORT HANDLE WINAPI LoadCursorA(HANDLE inst, const char *name) { (void)inst; (void)name; return (HANDLE)(ULONG_PTR)0x10001; }
DLLEXPORT HANDLE WINAPI LoadCursorW(HANDLE inst, const WCHAR *name) { (void)inst; (void)name; return (HANDLE)(ULONG_PTR)0x10001; }
DLLEXPORT HANDLE WINAPI LoadIconA(HANDLE inst, const char *name) { (void)inst; (void)name; return (HANDLE)(ULONG_PTR)0x10002; }
DLLEXPORT HANDLE WINAPI LoadIconW(HANDLE inst, const WCHAR *name) { (void)inst; (void)name; return (HANDLE)(ULONG_PTR)0x10002; }
DLLEXPORT HANDLE WINAPI SetCursor(HANDLE c) { return c; }
DLLEXPORT HWND WINAPI SetCapture(HWND h) { HWND old = capture; capture = wnd_of(h); return old; }
DLLEXPORT BOOL WINAPI ReleaseCapture(void) { capture = NULL; return 1; }
DLLEXPORT BOOL WINAPI MessageBeep(unsigned t) { (void)t; return 1; }
DLLEXPORT HWND WINAPI GetDesktopWindow(void) { return NULL; }
DLLEXPORT BOOL WINAPI IsWindowVisible(HWND h) { struct wnd *w = wnd_of(h); return w && w->visible; }
DLLEXPORT BOOL WINAPI EnableWindow(HWND h, BOOL e)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    BOOL was_disabled = (w->style & WS_DISABLED) != 0;
    w->style = e ? w->style & ~WS_DISABLED : w->style | WS_DISABLED;
    return was_disabled;
}

BOOL WINAPI DllMain(HANDLE self, DWORD reason, PVOID reserved)
{
    (void)self; (void)reason; (void)reserved;
    return 1;
}
