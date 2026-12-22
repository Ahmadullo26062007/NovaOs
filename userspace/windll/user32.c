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
 * dialogs from resources, no scroll bars, no clipboard. Keyboard: see
 * the "keyboard" section (TranslateMessage makes WM_CHAR, Phase 9.6). */
#include "nt.h"
#include <nova/syscall.h>

DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT PVOID NTAPI RtlReAllocateHeap(HANDLE, ULONG, PVOID, SIZE_T);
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
typedef int16_t SHORT;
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
DLLIMPORT uint32_t WINAPI GetTextColor(HANDLE);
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
DLLIMPORT DWORD WINAPI SizeofResource(HANDLE, PVOID);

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
#define WM_SYSKEYDOWN  0x0104
#define WM_SYSKEYUP    0x0105
#define WM_SYSCHAR     0x0106
#define WM_SYSCOMMAND  0x0112
#define SC_CLOSE       0xF060
#define SC_KEYMENU     0xF100
#define WM_COMMAND     0x0111
#define WM_TIMER       0x0113
#define WM_MOUSEMOVE   0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP   0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define BM_CLICK       0x00F5
#define BN_CLICKED     0

#define WS_CHILD     0x40000000u
#define WS_VISIBLE   0x10000000u
#define WS_DISABLED  0x08000000u
#define WS_VSCROLL   0x00200000u
#define WS_HSCROLL   0x00100000u
#define WS_TABSTOP   0x00010000u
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
    HANDLE inst;                            /* lpszMenuName: loaded from here */
    ULONG_PTR menu_id;                      /* integer resource, or ... */
    char menu_name[64];                     /* ... a name ("" = no menu) */
    unsigned style;                         /* CS_* */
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

/* The class menu (lpszMenuName): an integer id or a name, A or W. */
static uint16_t class_menu(uint16_t atom, const char *name, HANDLE inst, const void *menu, bool wide)
{
    struct wclass *c = atom ? find_class(name) : NULL;
    if (!c || !menu)
        return atom;
    c->inst = inst;
    if (((ULONG_PTR)menu >> 16) == 0)
        c->menu_id = (ULONG_PTR)menu;
    else if (wide)
        w_to_a(menu, c->menu_name, sizeof(c->menu_name));
    else
        copy_str(c->menu_name, menu, sizeof(c->menu_name));
    return atom;
}

static uint16_t class_style(uint16_t atom, const char *name, unsigned style)
{
    struct wclass *c = atom ? find_class(name) : NULL;
    if (c)
        c->style = style;
    return atom;
}

DLLEXPORT uint16_t WINAPI RegisterClassA(const WNDCLASSA *wc)
{
    uint16_t a = register_class(wc->name, wc->proc, wc->background);
    return class_menu(class_style(a, wc->name, wc->style), wc->name, wc->instance, wc->menu, false);
}

DLLEXPORT uint16_t WINAPI RegisterClassExA(const WNDCLASSEXA *wc)
{
    uint16_t a = register_class(wc->name, wc->proc, wc->background);
    return class_menu(class_style(a, wc->name, wc->style), wc->name, wc->instance, wc->menu, false);
}

DLLEXPORT uint16_t WINAPI RegisterClassW(const WNDCLASSA *wc)
{
    char name[64];
    w_to_a((const WCHAR *)wc->name, name, sizeof(name));
    uint16_t a = register_class(name, wc->proc, wc->background);
    return class_menu(class_style(a, name, wc->style), name, wc->instance, wc->menu, true);
}

DLLEXPORT uint16_t WINAPI RegisterClassExW(const WNDCLASSEXA *wc)
{
    char name[64];
    w_to_a((const WCHAR *)wc->name, name, sizeof(name));
    uint16_t a = register_class(name, wc->proc, wc->background);
    return class_menu(class_style(a, name, wc->style), name, wc->instance, wc->menu, true);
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
    void *ctl;                              /* control state (EDIT, LISTBOX, ...) */
    struct sbar *sb[2];                     /* SB_HORZ / SB_VERT scroll info */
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
static LRESULT WINAPI listbox_proc(HWND, unsigned, WPARAM, LPARAM);
static LRESULT WINAPI combo_proc(HWND, unsigned, WPARAM, LPARAM);
static LRESULT WINAPI scrollbar_proc(HWND, unsigned, WPARAM, LPARAM);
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
    register_class("LISTBOX", listbox_proc, (HANDLE)(ULONG_PTR)(5 + 1));
    find_class("LISTBOX")->style = 0x0008;                               /* CS_DBLCLKS */
    register_class("COMBOBOX", combo_proc, (HANDLE)(ULONG_PTR)(5 + 1));
    register_class("SCROLLBAR", scrollbar_proc, (HANDLE)(ULONG_PTR)(15 + 1));
}

static bool menu_attach(struct wnd *w, HANDLE hm);
DLLEXPORT HANDLE WINAPI LoadMenuA(HANDLE inst, const char *name);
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
        if (!menu && (cls->menu_id || cls->menu_name[0]))
            menu = LoadMenuA(cls->inst, cls->menu_id ? (const char *)cls->menu_id : cls->menu_name);
        if (menu && menu_attach(w, menu)) {
            w->menu_h = MENU_BAR_H;
            w->rect.bottom = ch > MENU_BAR_H + 16 ? ch - MENU_BAR_H : 16;
        }
        /* WS_VSCROLL / WS_HSCROLL bars sit outside the client area. */
        if ((style & WS_VSCROLL) && w->rect.right > 32)
            w->rect.right -= 16;
        if ((style & WS_HSCROLL) && w->rect.bottom > 32)
            w->rect.bottom -= 16;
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

static void sb_window_draw(struct wnd *top);
static void combo_draw_drop(struct wnd *top);

static void present(struct wnd *top)
{
    sb_window_draw(top);                    /* WS_VSCROLL / WS_HSCROLL bars */
    combo_draw_drop(top);                   /* an open combo box list */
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

/* ------------------------------------------------------------ keyboard
 *
 * NovaOS delivers a key as its character or KEY_* code plus modifier bits
 * (Shift 0x100, Ctrl 0x200, Alt 0x400). It becomes the Windows sequence:
 * modifier key downs, WM_KEYDOWN (WM_SYSKEYDOWN with Alt), WM_KEYUP and
 * modifier key ups. The character is not posted here: TranslateMessage
 * makes WM_CHAR / WM_SYSCHAR from the key-down message, as on Windows.
 * The character rides in lParam bits 16-23, where Windows has the scan
 * code (NovaOS does not pass scan codes). Key state (GetKeyState) follows
 * the messages the program has retrieved. */

#define K_SHIFT 0x100
#define K_CTRL  0x200
#define K_ALT   0x400
#define VK_SHIFT_   0x10
#define VK_CONTROL_ 0x11
#define VK_MENU_    0x12
#define VK_F4_      0x73
#define KF_ALTDOWN_LP (1u << 29)

static BYTE key_state[256];

/* Unshifted key for a shifted US-layout character. */
static unsigned unshift(unsigned c)
{
    static const char from[] = "!@#$%^&*()_+{}|:\"~<>?", to[] = "1234567890-=[]\\;'`,./";
    for (int i = 0; from[i]; i++)
        if ((unsigned)(unsigned char)from[i] == c)
            return (unsigned char)to[i];
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* Virtual-key code of a character key (unshifted), 0 if none. */
static unsigned vk_of_char(unsigned c)
{
    c = unshift(c);
    if (c >= 'a' && c <= 'z')
        return c - 32;
    if ((c >= '0' && c <= '9') || c == ' ')
        return c;
    switch (c) {
    case '\n': case '\r': return VK_RETURN;
    case '\b': return VK_BACK;
    case '\t': return VK_TAB;
    case 27:   return VK_ESCAPE;
    case ';':  return 0xBA;            /* VK_OEM_1 */
    case '=':  return 0xBB;            /* VK_OEM_PLUS */
    case ',':  return 0xBC;
    case '-':  return 0xBD;
    case '.':  return 0xBE;
    case '/':  return 0xBF;            /* VK_OEM_2 */
    case '`':  return 0xC0;
    case '[':  return 0xDB;
    case '\\': return 0xDC;
    case ']':  return 0xDD;
    case '\'': return 0xDE;
    default:   return 0;
    }
}

static void post_key(struct wnd *t, unsigned key)
{
    unsigned c = key & 0xFF, vk = 0, ch = 0;
    bool shift = key & K_SHIFT, ctrl = key & K_CTRL, alt = key & K_ALT;
    if (c >= 0x80) {
        static const uint8_t vk_of[] = {
            0x26, 0x28, 0x25, 0x27, 0x24, 0x23, 0x2E, 0x21, 0x22, 0x2D,      /* up..insert */
        };
        if (c < 0x80 + sizeof(vk_of))
            vk = vk_of[c - 0x80];
        else if (c >= 0x90 && c < 0x9C)
            vk = 0x70 + c - 0x90;                                        /* VK_F1.. */
    } else {
        vk = vk_of_char(c);
        ch = c == '\n' ? '\r' : c;
        if (ctrl && !alt) {                 /* control characters, like Windows */
            unsigned u = unshift(c);
            if (u >= 'a' && u <= 'z')
                ch = u - 'a' + 1;
            else if (u == '[' || u == '\\' || u == ']')
                ch = u - 0x40;
            else if (c == '\b')
                ch = 0x7F;
            else if (c == '\n')
                ch = '\n';
            else if (c != '\t' && c != 27)
                ch = 0;
        } else if (alt && shift) {
            ch = c >= 'a' && c <= 'z' ? c - 32 : c;
        }
    }
    if (!vk)
        return;
    bool sys = alt && !ctrl;                /* Ctrl+Alt (AltGr) gives WM_KEYDOWN */
    LPARAM lx = alt ? KF_ALTDOWN_LP : 0;
    unsigned down = sys ? WM_SYSKEYDOWN : WM_KEYDOWN, up = sys ? WM_SYSKEYUP : WM_KEYUP;
    if (shift)
        post(t, down, VK_SHIFT_, 1 | lx);
    if (ctrl)
        post(t, WM_KEYDOWN, VK_CONTROL_, 1 | lx);
    if (alt)
        post(t, WM_SYSKEYDOWN, VK_MENU_, 1 | KF_ALTDOWN_LP);
    post(t, down, vk, (LPARAM)(1 | ((ch & 0xFF) << 16) | lx));
    post(t, up, vk, (LPARAM)(0xC0000001u | lx));
    if (alt)
        post(t, ctrl ? WM_KEYUP : WM_SYSKEYUP, VK_MENU_, (LPARAM)(0xC0000001u | (ctrl ? 0 : KF_ALTDOWN_LP)));
    if (ctrl)
        post(t, WM_KEYUP, VK_CONTROL_, (LPARAM)0xC0000001u);
    if (shift)
        post(t, WM_KEYUP, VK_SHIFT_, (LPARAM)0xC0000001u);
}

static void track_key_state(const MSG *m)
{
    if (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN)
        key_state[m->wParam & 0xFF] |= 0x80;
    else if (m->message == WM_KEYUP || m->message == WM_SYSKEYUP)
        key_state[m->wParam & 0xFF] &= (BYTE)~0x80;
    else
        return;
    BYTE *l = NULL, *r = NULL, *both = NULL;     /* VK_SHIFT also sets VK_LSHIFT, ... */
    if ((m->wParam & 0xFF) == VK_SHIFT_)   both = &key_state[VK_SHIFT_], l = &key_state[0xA0], r = l;
    if ((m->wParam & 0xFF) == VK_CONTROL_) both = &key_state[VK_CONTROL_], l = &key_state[0xA2], r = l;
    if ((m->wParam & 0xFF) == VK_MENU_)    both = &key_state[VK_MENU_], l = &key_state[0xA4], r = l;
    if (both)
        *l = *r = *both;
}

DLLEXPORT SHORT WINAPI GetKeyState(int vk)
{
    return (SHORT)((key_state[vk & 0xFF] & 0x80) ? 0xFF80 : 0) | (key_state[vk & 0xFF] & 1);
}

/* No separate hardware state: the same as GetKeyState. */
DLLEXPORT SHORT WINAPI GetAsyncKeyState(int vk)
{
    return (SHORT)((key_state[vk & 0xFF] & 0x80) ? 0x8000 : 0);
}

DLLEXPORT BOOL WINAPI GetKeyboardState(BYTE *out)
{
    memcpy(out, key_state, 256);
    return 1;
}

static bool menu_key(struct wnd *top, unsigned key);
static struct wnd *menu_state_top(void);
static void menu_state_clear(void);
static bool menu_mouse(struct wnd *top, unsigned type, int x, int y);
static bool combo_mouse(struct wnd *top, unsigned type, int x, int y);
static bool sb_window_mouse(struct wnd *w, unsigned type, int x, int y);

/* Double clicks: a second press within 500 ms near the first one, on a
 * window whose class has CS_DBLCLKS, is WM_LBUTTONDBLCLK. */
#define CS_DBLCLKS 0x0008
static struct { struct wnd *w; int x, y; uint64_t t; } last_click;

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
            if (ev.type == EV_KEY) {
                struct wnd *t = focus_wnd && wnd_of(focus_wnd) && top_of(focus_wnd) == w ? focus_wnd : w;
                post_key(t, ev.data);
            } else if (ev.type == EV_CLOSE) {
                post(w, WM_CLOSE, 0, 0);
            } else if (ev.type >= EV_MOUSE_MOVE && ev.type <= EV_MOUSE_UP) {
                if (menu_mouse(w, ev.type, ev.x, ev.y))
                    continue;               /* menu bar / open menu */
                if (combo_mouse(w, ev.type, ev.x, ev.y))
                    continue;               /* an open combo box list */
                if (!capture && sb_window_mouse(w, ev.type, ev.x, ev.y))
                    continue;               /* the window's own scroll bars */
                if (ev.y < w->menu_h && !capture)
                    continue;
                if (!capture && (ev.x >= w->rect.right || ev.y - w->menu_h >= w->rect.bottom))
                    continue;               /* outside the client area */
                struct wnd *t = capture ? capture : hit_test(w, ev.x, ev.y - w->menu_h);
                RECT s = surface_rect(t);
                LPARAM lp = (LPARAM)((uint16_t)(ev.x - s.left) | ((uint32_t)(uint16_t)(ev.y - s.top) << 16));
                unsigned msg = ev.type == EV_MOUSE_MOVE ? WM_MOUSEMOVE :
                               ev.type == EV_MOUSE_DOWN ? WM_LBUTTONDOWN : WM_LBUTTONUP;
                if (msg == WM_LBUTTONDOWN) {
                    uint64_t now = (uint64_t)sc(SYS_UPTIME, 0, 0, 0);
                    int dx = ev.x - last_click.x, dy = ev.y - last_click.y;
                    if (last_click.w == t && now - last_click.t < 500 && dx * dx + dy * dy < 25 &&
                        t->cls && (t->cls->style & CS_DBLCLKS)) {
                        msg = WM_LBUTTONDBLCLK;
                        last_click.w = NULL;
                    } else {
                        last_click.w = t;
                        last_click.x = ev.x;
                        last_click.y = ev.y;
                        last_click.t = now;
                    }
                }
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
        if (remove)
            track_key_state(m);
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

/* WM_KEYDOWN / WM_SYSKEYDOWN -> WM_CHAR / WM_SYSCHAR, queued as the very
 * next message (before the WM_KEYUP), like on Windows. */
DLLEXPORT BOOL WINAPI TranslateMessage(const MSG *m)
{
    if (!m || (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN))
        return 0;
    unsigned ch = (unsigned)(m->lParam >> 16) & 0xFF;
    if (!ch || q_tail - q_head >= QUEUE)
        return 0;
    MSG *c = &queue[--q_head % QUEUE];
    *c = *m;
    c->message = m->message == WM_SYSKEYDOWN ? WM_SYSCHAR : WM_CHAR;
    c->wParam = ch;
    return 1;
}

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
    for (int b = 0; b < 2; b++) {
        RtlFreeHeap(heap(), 0, w->sb[b]);
        w->sb[b] = NULL;
    }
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

static bool menu_keymenu(struct wnd *top, unsigned c);
DLLEXPORT BOOL WINAPI MessageBeep(unsigned);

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
    case WM_SYSKEYDOWN:
        if (wp == VK_F4_ && (lp & KF_ALTDOWN_LP))       /* Alt+F4 */
            send(top_of(w), WM_SYSCOMMAND, SC_CLOSE, 0);
        return 0;
    case WM_SYSCHAR:
        send(top_of(w), WM_SYSCOMMAND, SC_KEYMENU, (LPARAM)wp);
        return 0;
    case WM_SYSCOMMAND:
        switch (wp & 0xFFF0) {
        case SC_CLOSE:
            send(top_of(w), WM_CLOSE, 0, 0);
            break;
        case SC_KEYMENU:
            if (!top_of(w)->menu || !menu_keymenu(top_of(w), (unsigned)lp))
                MessageBeep(0);
            break;
        default:
            break;
        }
        return 0;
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
#define DT_NOPREFIX   0x800

/* One line without its "&" prefix markers (unless DT_NOPREFIX); *mn =
 * index of the underlined character or -1. */
static int strip_prefix(const char *s, int n, char *out, int max, unsigned fmt, int *mn)
{
    int k = 0;
    *mn = -1;
    for (int i = 0; i < n && k < max; i++) {
        if (s[i] == '&' && !(fmt & DT_NOPREFIX)) {
            if (i + 1 < n && s[i + 1] != '&') {
                if (*mn < 0)
                    *mn = k;
                continue;
            }
            i++;
            if (i >= n)
                break;
        }
        out[k++] = s[i];
    }
    return k;
}

DLLEXPORT int WINAPI DrawTextA(HANDLE hdc, const char *s, int n, RECT *r, unsigned fmt)
{
    if (n < 0)
        n = (int)strlen(s);
    SIZE line;
    GetTextExtentPoint32A(hdc, "M", 1, &line);
    int ch = line.cy, cw = line.cx;
    char buf[256];
    int mn;
    /* Split into lines (single line: ignore \n). */
    int lines = 1;
    if (!(fmt & DT_SINGLELINE))
        for (int i = 0; i < n; i++)
            lines += s[i] == '\n';
    int total = lines * ch;
    if (fmt & DT_CALCRECT) {
        int widest = 0;
        for (int start = 0; start <= n;) {
            int end = start;
            while (end < n && !(s[end] == '\n' && !(fmt & DT_SINGLELINE)))
                end++;
            int len = strip_prefix(s + start, end - start, buf, sizeof(buf), fmt, &mn);
            widest = len > widest ? len : widest;
            start = end + 1;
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
        int raw = end - start;
        if (raw && s[start + raw - 1] == '\r')
            raw--;
        int len = strip_prefix(s + start, raw, buf, sizeof(buf), fmt, &mn);
        int x = r->left;
        if (fmt & DT_CENTER)
            x = (r->left + r->right - len * cw) / 2;
        else if (fmt & DT_RIGHT)
            x = r->right - len * cw;
        TextOutA(hdc, x, y, buf, len);
        if (mn >= 0) {                      /* underline the mnemonic */
            HANDLE b = CreateSolidBrush(GetTextColor(hdc));
            RECT u = { x + mn * cw, y + ch - 2, x + (mn + 1) * cw, y + ch - 1 };
            FillRect(hdc, &u, b);
            DeleteObject(b);
        }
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
        DrawTextA(dc, s->text, -1, &r, ((s->style & 1) ? DT_CENTER : 0) |     /* SS_CENTER */
                                       ((s->style & 0x80) ? DT_NOPREFIX : 0));  /* SS_NOPREFIX */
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

/* ------------------------------------------------------------ scroll bars
 *
 * One drawing / hit-testing routine serves three kinds of scroll bars:
 * the SCROLLBAR control (SB_CTL), the WS_VSCROLL / WS_HSCROLL bars of a
 * top-level window (outside its client area, like Windows' non-client
 * bars) and the bar a LISTBOX draws for itself. Like on Windows, a bar
 * only reports (WM_VSCROLL / WM_HSCROLL with SB_LINEUP, SB_PAGEDOWN,
 * SB_THUMBTRACK, ...); the program moves it with SetScrollPos/Info. */

#define WM_HSCROLL     0x0114
#define WM_VSCROLL     0x0115
#define SB_HORZ 0
#define SB_VERT 1
#define SB_CTL  2
#define SB_LINEUP        0
#define SB_LINEDOWN      1
#define SB_PAGEUP        2
#define SB_PAGEDOWN      3
#define SB_THUMBPOSITION 4
#define SB_THUMBTRACK    5
#define SB_TOP           6
#define SB_BOTTOM        7
#define SB_ENDSCROLL     8
#define SIF_RANGE 0x01
#define SIF_PAGE  0x02
#define SIF_POS   0x04
#define SIF_DISABLENOSCROLL 0x08
#define SIF_TRACKPOS 0x10
#define SBS_VERT 0x0001
#define SB_ARROW 16                         /* arrow button size */

typedef struct {
    unsigned cbSize, fMask;
    int nMin, nMax;
    unsigned nPage;
    int nPos, nTrackPos;
} SCROLLINFO;

struct sbar {
    int min, max, page, pos, track_pos;
    bool vert, tracking;
    int drag_off;                           /* mouse offset into the thumb */
};

/* Thumb position along the bar of length len (both arrows included). */
static bool sb_thumb(const struct sbar *b, int len, int *start, int *size)
{
    int track = len - 2 * SB_ARROW, range = b->max - b->min + 1;
    int page = b->page > 0 ? b->page : 1;
    if (track < 8 || range <= 0 || page >= range)
        return false;
    int t = b->page > 0 ? track * b->page / range : 16;
    if (t < 10) t = 10;
    if (t > track) t = track;
    int movable = range - page, pos = (b->tracking ? b->track_pos : b->pos) - b->min;
    if (pos < 0) pos = 0;
    if (pos > movable) pos = movable;
    *start = SB_ARROW + (movable ? (track - t) * pos / movable : 0);
    *size = t;
    return true;
}

static void sb_fill(HANDLE dc, RECT r, uint32_t bgr)
{
    HANDLE b = CreateSolidBrush(bgr);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void sb_arrow(HANDLE dc, RECT r, bool vert, bool forward)
{
    sb_fill(dc, r, 0xE0E0E0);
    int cx = (int)(r.left + r.right) / 2, cy = (int)(r.top + r.bottom) / 2;
    for (int i = 0; i < 4; i++) {                    /* a small triangle */
        RECT l;
        if (vert) {                                  /* forward = tip down */
            int y = forward ? cy + 1 - i : cy - 2 + i;
            l = (RECT){ cx - i, y, cx + i + 1, y + 1 };
        } else {                                     /* forward = tip right */
            int x = forward ? cx + 1 - i : cx - 2 + i;
            l = (RECT){ x, cy - i, x + 1, cy + i + 1 };
        }
        sb_fill(dc, l, 0x404040);
    }
}

static void sb_paint(HANDLE dc, RECT r, const struct sbar *b)
{
    sb_fill(dc, r, 0xF0F0F0);
    int len = b->vert ? r.bottom - r.top : r.right - r.left;
    RECT a1 = r, a2 = r;
    if (b->vert) {
        a1.bottom = r.top + SB_ARROW;
        a2.top = r.bottom - SB_ARROW;
    } else {
        a1.right = r.left + SB_ARROW;
        a2.left = r.right - SB_ARROW;
    }
    sb_arrow(dc, a1, b->vert, false);
    sb_arrow(dc, a2, b->vert, true);
    int s, n;
    if (sb_thumb(b, len, &s, &n)) {
        RECT t = r;
        if (b->vert) {
            t.top = r.top + s;
            t.bottom = r.top + s + n;
            t.left += 2;
            t.right -= 2;
        } else {
            t.left = r.left + s;
            t.right = r.left + s + n;
            t.top += 2;
            t.bottom -= 2;
        }
        sb_fill(dc, t, 0xA0A0A0);
    }
}

/* What a click at (x, y) inside r does: SB_LINEUP/DOWN, SB_PAGEUP/DOWN,
 * or SB_THUMBTRACK (on the thumb; *off = offset into it). */
static int sb_hit(const struct sbar *b, RECT r, int x, int y, int *off)
{
    int len = b->vert ? r.bottom - r.top : r.right - r.left;
    int p = b->vert ? y - r.top : x - r.left, s, n;
    if (p < SB_ARROW)
        return SB_LINEUP;
    if (p >= len - SB_ARROW)
        return SB_LINEDOWN;
    if (!sb_thumb(b, len, &s, &n))
        return -1;
    if (p < s)
        return SB_PAGEUP;
    if (p >= s + n)
        return SB_PAGEDOWN;
    *off = p - s;
    return SB_THUMBTRACK;
}

/* Position for the thumb's leading edge at pixel p (thumb dragging). */
static int sb_pos_at(const struct sbar *b, int len, int p)
{
    int s, n;
    if (!sb_thumb(b, len, &s, &n))
        return b->pos;
    int track = len - 2 * SB_ARROW - n, range = b->max - b->min + 1;
    int movable = range - (b->page > 0 ? b->page : 1);
    p -= SB_ARROW;
    if (p < 0) p = 0;
    if (p > track) p = track;
    return b->min + (track ? (movable * p + track / 2) / track : 0);
}

static int sb_clamp(struct sbar *b, int pos)
{
    int hi = b->max - (b->page > 0 ? b->page - 1 : 0);
    if (pos > hi) pos = hi;
    if (pos < b->min) pos = b->min;
    return pos;
}

static void sb_redraw(struct wnd *w, int bar);

static struct sbar *sb_of(struct wnd *w, int bar, bool create)
{
    if (bar == SB_CTL)
        return w->cls && name_eq(w->cls->name, "SCROLLBAR") ? w->ctl : NULL;
    if (bar != SB_HORZ && bar != SB_VERT)
        return NULL;
    if (!w->sb[bar] && create) {
        w->sb[bar] = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(struct sbar));
        if (w->sb[bar]) {
            w->sb[bar]->vert = bar == SB_VERT;
            w->sb[bar]->max = 100;
        }
    }
    return w->sb[bar];
}

DLLEXPORT int WINAPI SetScrollInfo(HWND h, int bar, const SCROLLINFO *si, BOOL redraw)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? sb_of(w, bar, true) : NULL;
    if (!b || !si)
        return 0;
    if (si->fMask & SIF_RANGE) {
        b->min = si->nMin;
        b->max = si->nMax;
    }
    if (si->fMask & SIF_PAGE)
        b->page = (int)si->nPage;
    if (si->fMask & SIF_POS)
        b->pos = si->nPos;
    b->pos = sb_clamp(b, b->pos);
    if (redraw)
        sb_redraw(w, bar);
    return b->pos;
}

DLLEXPORT BOOL WINAPI GetScrollInfo(HWND h, int bar, SCROLLINFO *si)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? sb_of(w, bar, false) : NULL;
    if (!b || !si)
        return 0;
    if (si->fMask & SIF_RANGE) {
        si->nMin = b->min;
        si->nMax = b->max;
    }
    if (si->fMask & SIF_PAGE)
        si->nPage = (unsigned)b->page;
    if (si->fMask & SIF_POS)
        si->nPos = b->pos;
    if (si->fMask & SIF_TRACKPOS)
        si->nTrackPos = b->tracking ? b->track_pos : b->pos;
    return 1;
}

DLLEXPORT int WINAPI SetScrollPos(HWND h, int bar, int pos, BOOL redraw)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? sb_of(w, bar, true) : NULL;
    if (!b)
        return 0;
    int old = b->pos;
    b->pos = sb_clamp(b, pos);
    if (redraw)
        sb_redraw(w, bar);
    return old;
}

DLLEXPORT int WINAPI GetScrollPos(HWND h, int bar)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? sb_of(w, bar, false) : NULL;
    return b ? b->pos : 0;
}

DLLEXPORT BOOL WINAPI SetScrollRange(HWND h, int bar, int min, int max, BOOL redraw)
{
    SCROLLINFO si = { sizeof(si), SIF_RANGE, min, max, 0, 0, 0 };
    struct wnd *w = wnd_of(h);
    if (!w || !sb_of(w, bar, true))
        return 0;
    SetScrollInfo(h, bar, &si, redraw);
    return 1;
}

DLLEXPORT BOOL WINAPI GetScrollRange(HWND h, int bar, int *min, int *max)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? sb_of(w, bar, false) : NULL;
    *min = b ? b->min : 0;
    *max = b ? b->max : 0;
    return b != NULL;
}

DLLEXPORT BOOL WINAPI ShowScrollBar(HWND h, int bar, BOOL show)
{
    (void)bar; (void)show;                  /* bars come from the window style */
    return wnd_of(h) != NULL;
}

DLLEXPORT BOOL WINAPI EnableScrollBar(HWND h, unsigned bar, unsigned arrows)
{
    (void)bar; (void)arrows;
    return wnd_of(h) != NULL;
}

/* A top-level window's bar rectangle in its buffer (false: no such bar). */
static bool sb_window_rect(struct wnd *w, int bar, RECT *r)
{
    if (w->parent || !(w->style & (bar == SB_VERT ? WS_VSCROLL : WS_HSCROLL)))
        return false;
    int cw = w->rect.right - w->rect.left, ch = w->rect.bottom - w->rect.top;
    if (bar == SB_VERT)
        *r = (RECT){ cw, w->menu_h, cw + SB_ARROW, w->menu_h + ch };
    else
        *r = (RECT){ 0, w->menu_h + ch, cw, w->menu_h + ch + SB_ARROW };
    return true;
}

static void sb_window_draw(struct wnd *top)
{
    for (int bar = SB_HORZ; bar <= SB_VERT; bar++) {
        RECT r;
        if (!sb_window_rect(top, bar, &r))
            continue;
        struct sbar *b = sb_of(top, bar, true);
        HANDLE dc = b ? NovaGdiCreateSurfaceDC(top->px, top->buf_w, top->buf_h, top->buf_w, 0, 0, NULL)
                      : NULL;
        if (!dc)
            continue;
        sb_paint(dc, r, b);
        if ((top->style & WS_VSCROLL) && (top->style & WS_HSCROLL) && bar == SB_VERT) {
            RECT corner = { r.left, r.bottom, r.right, r.bottom + SB_ARROW };
            sb_fill(dc, corner, 0xF0F0F0);
        }
        DeleteDC(dc);
    }
}

static void sb_redraw(struct wnd *w, int bar)
{
    if (bar == SB_CTL)
        invalidate(w, NULL, true);
    else if (!w->parent)
        present(w);
}

/* Mouse on a top-level window's own bars. Returns true if it took the event. */
static struct { struct wnd *w; int bar; } sb_drag;

static bool sb_window_mouse(struct wnd *w, unsigned type, int x, int y)
{
    unsigned msg_of[2] = { WM_HSCROLL, WM_VSCROLL };
    if (sb_drag.w == w) {
        struct sbar *b = sb_of(w, sb_drag.bar, false);
        RECT r;
        if (!b || !sb_window_rect(w, sb_drag.bar, &r)) {
            sb_drag.w = NULL;
            return false;
        }
        int len = b->vert ? r.bottom - r.top : r.right - r.left;
        int p = (b->vert ? y - r.top : x - r.left) - b->drag_off;
        b->track_pos = sb_pos_at(b, len, p);
        if (type == EV_MOUSE_UP) {
            b->tracking = false;
            sb_drag.w = NULL;
            post(w, msg_of[sb_drag.bar], (WPARAM)(SB_THUMBPOSITION | ((b->track_pos & 0xFFFF) << 16)), 0);
            post(w, msg_of[sb_drag.bar], SB_ENDSCROLL, 0);
        } else {
            post(w, msg_of[sb_drag.bar], (WPARAM)(SB_THUMBTRACK | ((b->track_pos & 0xFFFF) << 16)), 0);
            present(w);
        }
        return true;
    }
    for (int bar = SB_HORZ; bar <= SB_VERT; bar++) {
        RECT r;
        if (!sb_window_rect(w, bar, &r) || x < r.left || x >= r.right || y < r.top || y >= r.bottom)
            continue;
        if (type != EV_MOUSE_DOWN)
            return true;
        struct sbar *b = sb_of(w, bar, true);
        if (!b)
            return true;
        int off = 0, code = sb_hit(b, r, x, y, &off);
        if (code == SB_THUMBTRACK) {
            b->tracking = true;
            b->track_pos = b->pos;
            b->drag_off = off;
            sb_drag.w = w;
            sb_drag.bar = bar;
        } else if (code >= 0) {
            post(w, msg_of[bar], (WPARAM)code, 0);
            post(w, msg_of[bar], SB_ENDSCROLL, 0);
        }
        return true;
    }
    return false;
}

/* The SCROLLBAR control (SBS_VERT or horizontal): reports to its parent. */
static LRESULT WINAPI scrollbar_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct sbar *b = w ? w->ctl : NULL;
    if (!w)
        return 0;
    unsigned report = (w->style & SBS_VERT) ? WM_VSCROLL : WM_HSCROLL;
    switch (msg) {
    case WM_CREATE:
        w->ctl = b = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*b));
        if (!b)
            return -1;
        b->vert = (w->style & SBS_VERT) != 0;
        b->max = 100;
        return 0;
    case WM_DESTROY:
        RtlFreeHeap(heap(), 0, b);
        w->ctl = NULL;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        sb_paint(dc, r, b);
        if (focus_wnd == w) {
            HANDLE f = CreateSolidBrush(0xD77800);
            FrameRect(dc, &r, f);
            DeleteObject(f);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        RECT r;
        GetClientRect(h, &r);
        int x = (int16_t)(lp & 0xFFFF), y = (int16_t)((lp >> 16) & 0xFFFF), off = 0;
        int code = sb_hit(b, r, x, y, &off);
        if (w->style & WS_TABSTOP)
            SetFocus(h);
        if (code == SB_THUMBTRACK) {
            b->tracking = true;
            b->track_pos = b->pos;
            b->drag_off = off;
            capture = w;
        } else if (code >= 0 && w->parent) {
            send(w->parent, report, (WPARAM)code, (LPARAM)w);
            send(w->parent, report, SB_ENDSCROLL, (LPARAM)w);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP: {
        if (!b->tracking)
            return 0;
        RECT r;
        GetClientRect(h, &r);
        int x = (int16_t)(lp & 0xFFFF), y = (int16_t)((lp >> 16) & 0xFFFF);
        int len = b->vert ? r.bottom : r.right;
        b->track_pos = sb_pos_at(b, len, (b->vert ? y : x) - b->drag_off);
        if (msg == WM_LBUTTONUP) {
            b->tracking = false;
            capture = NULL;
            if (w->parent) {
                send(w->parent, report, (WPARAM)(SB_THUMBPOSITION | ((b->track_pos & 0xFFFF) << 16)), (LPARAM)w);
                send(w->parent, report, SB_ENDSCROLL, (LPARAM)w);
            }
        } else if (w->parent) {
            send(w->parent, report, (WPARAM)(SB_THUMBTRACK | ((b->track_pos & 0xFFFF) << 16)), (LPARAM)w);
        }
        invalidate(w, NULL, true);
        return 0;
    }
    case WM_KEYDOWN: {
        int code = -1;
        switch (wp) {
        case VK_UP_: case VK_LEFT_:    code = SB_LINEUP; break;
        case VK_DOWN_: case VK_RIGHT_: code = SB_LINEDOWN; break;
        case 0x21:                     code = SB_PAGEUP; break;      /* VK_PRIOR */
        case 0x22:                     code = SB_PAGEDOWN; break;    /* VK_NEXT */
        case VK_HOME_:                 code = SB_TOP; break;
        case VK_END_:                  code = SB_BOTTOM; break;
        default: break;
        }
        if (code >= 0 && w->parent) {
            send(w->parent, report, (WPARAM)code, (LPARAM)w);
            send(w->parent, report, SB_ENDSCROLL, (LPARAM)w);
        }
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        invalidate(w, NULL, true);
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

/* ------------------------------------------------------------ string lists
 *
 * The items of a LISTBOX or COMBOBOX: text + item data, LBS_SORT/CBS_SORT
 * keeps them sorted (case-insensitive, like Windows). */

struct sitem { char *text; ULONG_PTR data; };

struct slist {
    struct sitem *items;
    int n, cap;
    int sel, top;                           /* selection (-1: none), first visible */
    bool sorted;
};

static int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)(*a >= 'A' && *a <= 'Z' ? *a + 32 : *a);
        int y = (unsigned char)(*b >= 'A' && *b <= 'Z' ? *b + 32 : *b);
        if (x != y || !x)
            return x - y;
    }
}

/* Inserts at index (-1 = end, or the sorted place). Returns the index. */
static int sl_insert(struct slist *l, int at, const char *text)
{
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 16;
        struct sitem *n = l->items ? RtlReAllocateHeap(heap(), 0, l->items, cap * sizeof(*n))
                                   : RtlAllocateHeap(heap(), 0, cap * sizeof(*n));
        if (!n)
            return -2;                      /* LB_ERRSPACE */
        l->items = n;
        l->cap = cap;
    }
    size_t len = strlen(text ? text : "");
    char *copy = RtlAllocateHeap(heap(), 0, len + 1);
    if (!copy)
        return -2;
    memcpy(copy, text ? text : "", len + 1);
    if (l->sorted && at < 0) {
        at = 0;
        while (at < l->n && ci_cmp(l->items[at].text, copy) <= 0)
            at++;
    }
    if (at < 0 || at > l->n)
        at = l->n;
    for (int i = l->n; i > at; i--)
        l->items[i] = l->items[i - 1];
    l->items[at].text = copy;
    l->items[at].data = 0;
    l->n++;
    if (l->sel >= at)
        l->sel++;
    return at;
}

static int sl_delete(struct slist *l, int at)
{
    if (at < 0 || at >= l->n)
        return -1;
    RtlFreeHeap(heap(), 0, l->items[at].text);
    for (int i = at; i + 1 < l->n; i++)
        l->items[i] = l->items[i + 1];
    l->n--;
    if (l->sel == at)
        l->sel = -1;
    else if (l->sel > at)
        l->sel--;
    if (l->top >= l->n && l->top > 0)
        l->top = l->n - 1;
    return l->n;
}

static void sl_reset(struct slist *l)
{
    for (int i = 0; i < l->n; i++)
        RtlFreeHeap(heap(), 0, l->items[i].text);
    l->n = 0;
    l->sel = -1;
    l->top = 0;
}

static void sl_free(struct slist *l)
{
    sl_reset(l);
    RtlFreeHeap(heap(), 0, l->items);
    l->items = NULL;
    l->cap = 0;
}

/* First item after `after` (wrapping) whose text starts with (exact: is)
 * s, case-insensitive; -1 if none. */
static int sl_find(struct slist *l, int after, const char *s, bool exact)
{
    if (!s)
        return -1;
    for (int k = 1; k <= l->n; k++) {
        int i = (after + k + l->n) % l->n;
        const char *a = l->items[i].text, *b = s;
        while (*b && *a && (*a | 32) == (*b | 32))
            a++, b++;
        if (!*b && (!exact || !*a))
            return i;
    }
    return -1;
}

/* Messages shared by LISTBOX (LB_*) and COMBOBOX (CB_*): the CB_ codes map
 * onto the LB_ ones. Returns true if handled (*r = result). */
#define LB_ADDSTRING     0x0180
#define LB_INSERTSTRING  0x0181
#define LB_DELETESTRING  0x0182
#define LB_RESETCONTENT  0x0184
#define LB_SETCURSEL     0x0186
#define LB_GETSEL        0x0187
#define LB_GETCURSEL     0x0188
#define LB_GETTEXT       0x0189
#define LB_GETTEXTLEN    0x018A
#define LB_GETCOUNT      0x018B
#define LB_SELECTSTRING  0x018C
#define LB_GETTOPINDEX   0x018E
#define LB_FINDSTRING    0x018F
#define LB_SETTOPINDEX   0x0197
#define LB_GETITEMDATA   0x0199
#define LB_SETITEMDATA   0x019A
#define LB_GETITEMHEIGHT 0x01A1
#define LB_FINDSTRINGEXACT 0x01A2
#define LB_ERR (-1)

static bool sl_message(struct slist *l, unsigned msg, WPARAM wp, LPARAM lp, LRESULT *r)
{
    int i = (int)(LONG)wp;
    switch (msg) {
    case LB_ADDSTRING:     *r = sl_insert(l, -1, (const char *)lp); return true;
    case LB_INSERTSTRING:  *r = sl_insert(l, i < 0 ? l->n : i, (const char *)lp); return true;
    case LB_DELETESTRING:  *r = sl_delete(l, i); return true;
    case LB_RESETCONTENT:  sl_reset(l); *r = 0; return true;
    case LB_GETCOUNT:      *r = l->n; return true;
    case LB_GETCURSEL:     *r = l->sel; return true;
    case LB_SETCURSEL:
        l->sel = i >= 0 && i < l->n ? i : -1;
        *r = i >= 0 && i < l->n ? i : LB_ERR;
        return true;
    case LB_GETSEL:        *r = i >= 0 && i < l->n ? i == l->sel : LB_ERR; return true;
    case LB_GETTEXT:
        if (i < 0 || i >= l->n) { *r = LB_ERR; return true; }
        copy_str((char *)lp, l->items[i].text, strlen(l->items[i].text) + 1);
        *r = (LRESULT)strlen(l->items[i].text);
        return true;
    case LB_GETTEXTLEN:    *r = i >= 0 && i < l->n ? (LRESULT)strlen(l->items[i].text) : LB_ERR; return true;
    case LB_FINDSTRING:
    case LB_FINDSTRINGEXACT:
        *r = l->n ? sl_find(l, i < 0 ? -1 : i, (const char *)lp, msg == LB_FINDSTRINGEXACT) : LB_ERR;
        return true;
    case LB_SELECTSTRING: {
        int k = l->n ? sl_find(l, i < 0 ? -1 : i, (const char *)lp, false) : -1;
        if (k >= 0)
            l->sel = k;
        *r = k;
        return true;
    }
    case LB_GETITEMDATA:   *r = i >= 0 && i < l->n ? (LRESULT)l->items[i].data : LB_ERR; return true;
    case LB_SETITEMDATA:
        if (i < 0 || i >= l->n) { *r = LB_ERR; return true; }
        l->items[i].data = (ULONG_PTR)lp;
        *r = 0;
        return true;
    case LB_GETTOPINDEX:   *r = l->top; return true;
    case LB_SETTOPINDEX:
        if (i < 0 || (i >= l->n && l->n)) { *r = LB_ERR; return true; }
        l->top = i;
        *r = 0;
        return true;
    case LB_GETITEMHEIGHT: *r = 16; return true;
    default:
        return false;
    }
}

/* Draws rows [top, top + rows) of l into r; sel highlighted. */
static void sl_paint(HANDLE dc, RECT r, struct slist *l, int hot, bool focus)
{
    int rows = (int)(r.bottom - r.top) / 16;
    SetBkMode(dc, 1);
    for (int k = 0; k < rows && l->top + k < l->n; k++) {
        int i = l->top + k;
        RECT row = { r.left, r.top + k * 16, r.right, r.top + (k + 1) * 16 };
        if (i == hot) {
            sb_fill(dc, row, focus ? 0xD77800 : 0xD9D9D9);
            SetTextColor(dc, focus ? 0xFFFFFF : 0x000000);
        } else {
            SetTextColor(dc, 0x000000);
        }
        RECT t = { row.left + 3, row.top, row.right - 2, row.bottom };
        DrawTextA(dc, l->items[i].text, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
    }
}

/* Keeps item i visible in a list of `rows` rows. */
static void sl_show(struct slist *l, int i, int rows)
{
    if (rows < 1)
        rows = 1;
    if (i < l->top)
        l->top = i;
    if (i >= l->top + rows)
        l->top = i - rows + 1;
    int max_top = l->n - rows > 0 ? l->n - rows : 0;
    if (l->top > max_top)
        l->top = max_top;
    if (l->top < 0)
        l->top = 0;
}

/* Selection after a navigation key (VK code), or -2 if not one. */
static int sl_nav(struct slist *l, unsigned vk, int rows)
{
    if (!l->n)
        return -2;
    int s = l->sel < 0 ? -1 : l->sel;
    switch (vk) {
    case VK_UP_:   return s <= 0 ? 0 : s - 1;
    case VK_DOWN_: return s + 1 >= l->n ? l->n - 1 : s + 1;
    case VK_HOME_: return 0;
    case VK_END_:  return l->n - 1;
    case 0x21:     return s - rows < 0 ? 0 : s - rows;               /* PgUp */
    case 0x22:     return s + rows >= l->n ? l->n - 1 : s + rows;    /* PgDn */
    default:       return -2;
    }
}

/* ------------------------------------------------------------ LISTBOX
 *
 * Single selection; LBS_NOTIFY sends LBN_SELCHANGE / LBN_DBLCLK (double
 * click, or Enter is left to the dialog); LBS_SORT; WS_VSCROLL draws a bar
 * inside the box that scrolls it. Typing a letter selects the next item
 * starting with it. Not supported: multiple selection, owner draw,
 * multiple columns. */

#define LBS_NOTIFY 0x0001
#define LBS_SORT   0x0002
#define LBN_SELCHANGE 1
#define LBN_DBLCLK    2

struct listbox {
    struct slist l;
    struct sbar sb;
    bool dragging_thumb;
};

static struct listbox *listbox_of(struct wnd *w) { return w ? (struct listbox *)w->ctl : NULL; }

static int lb_rows(struct wnd *w)
{
    int h = (int)(w->rect.bottom - w->rect.top) - 4;
    return h / 16 > 0 ? h / 16 : 1;
}

static bool lb_has_bar(struct wnd *w)
{
    struct listbox *b = listbox_of(w);
    return (w->style & WS_VSCROLL) && b->l.n > lb_rows(w);
}

static void lb_notify(struct wnd *w, unsigned code)
{
    if ((w->style & LBS_NOTIFY) && w->parent)
        send(w->parent, WM_COMMAND, (WPARAM)((w->id & 0xFFFF) | (code << 16)), (LPARAM)w);
}

static void lb_select(struct wnd *w, int i, bool notify)
{
    struct listbox *b = listbox_of(w);
    if (i < 0 || i >= b->l.n)
        return;
    bool changed = b->l.sel != i;
    b->l.sel = i;
    sl_show(&b->l, i, lb_rows(w));
    invalidate(w, NULL, true);
    if (changed && notify)
        lb_notify(w, LBN_SELCHANGE);
}

static RECT lb_bar_rect(struct wnd *w)
{
    RECT r;
    GetClientRect(w, &r);
    return (RECT){ r.right - 1 - SB_ARROW, 1, r.right - 1, r.bottom - 1 };
}

static void lb_sync_bar(struct wnd *w)
{
    struct listbox *b = listbox_of(w);
    b->sb.vert = true;
    b->sb.min = 0;
    b->sb.max = b->l.n - 1;
    b->sb.page = lb_rows(w);
    b->sb.pos = b->l.top;
}

static LRESULT WINAPI listbox_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct listbox *b = listbox_of(w);
    if (!w)
        return 0;
    LRESULT r;
    if (b && sl_message(&b->l, msg, wp, lp, &r)) {
        if (msg == LB_SETCURSEL && r >= 0)
            sl_show(&b->l, (int)r, lb_rows(w));
        if (msg != LB_GETCOUNT && msg != LB_GETCURSEL && msg != LB_GETTEXT &&
            msg != LB_GETTEXTLEN && msg != LB_GETITEMDATA && msg != LB_GETTOPINDEX &&
            msg != LB_FINDSTRING && msg != LB_FINDSTRINGEXACT && msg != LB_GETSEL &&
            msg != LB_GETITEMHEIGHT)
            invalidate(w, NULL, true);
        return r;
    }
    switch (msg) {
    case WM_CREATE:
        w->ctl = b = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*b));
        if (!b)
            return -1;
        b->l.sel = -1;
        b->l.sorted = (w->style & LBS_SORT) != 0;
        return 0;
    case WM_DESTROY:
        sl_free(&b->l);
        RtlFreeHeap(heap(), 0, b);
        w->ctl = NULL;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, (HANDLE)(ULONG_PTR)(5 + 1));
        HANDLE border = CreateSolidBrush(focus_wnd == w ? 0xD77800 : 0x7A7A7A);
        FrameRect(dc, &rc, border);
        DeleteObject(border);
        bool bar = lb_has_bar(w);
        RECT items = { 1, 2, rc.right - 1 - (bar ? SB_ARROW : 0), rc.bottom - 2 };
        sl_paint(dc, items, &b->l, b->l.sel, focus_wnd == w);
        if (bar) {
            lb_sync_bar(w);
            sb_paint(dc, lb_bar_rect(w), &b->sb);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        invalidate(w, NULL, true);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        SetFocus(h);
        int x = (int16_t)(lp & 0xFFFF), y = (int16_t)((lp >> 16) & 0xFFFF);
        if (lb_has_bar(w)) {
            RECT br = lb_bar_rect(w);
            if (x >= br.left) {
                lb_sync_bar(w);
                int off = 0, code = sb_hit(&b->sb, br, x, y, &off), rows = lb_rows(w);
                int top = b->l.top;
                if (code == SB_LINEUP) top--;
                else if (code == SB_LINEDOWN) top++;
                else if (code == SB_PAGEUP) top -= rows;
                else if (code == SB_PAGEDOWN) top += rows;
                else if (code == SB_THUMBTRACK) {
                    b->sb.drag_off = off;
                    b->dragging_thumb = true;
                    capture = w;
                }
                int max_top = b->l.n - rows;
                b->l.top = top < 0 ? 0 : top > max_top ? max_top : top;
                invalidate(w, NULL, true);
                return 0;
            }
        }
        int i = b->l.top + (y - 2) / 16;
        if (y >= 2 && i < b->l.n) {
            lb_select(w, i, true);
            if (msg == WM_LBUTTONDBLCLK)
                lb_notify(w, LBN_DBLCLK);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (b->dragging_thumb) {
            RECT br = lb_bar_rect(w);
            int y = (int16_t)((lp >> 16) & 0xFFFF);
            lb_sync_bar(w);
            b->l.top = sb_pos_at(&b->sb, br.bottom - br.top, y - br.top - b->sb.drag_off);
            sl_show(&b->l, b->l.top, 1);
            if (b->l.top > b->l.n - lb_rows(w))
                b->l.top = b->l.n - lb_rows(w) > 0 ? b->l.n - lb_rows(w) : 0;
            if (msg == WM_LBUTTONUP) {
                b->dragging_thumb = false;
                capture = NULL;
            }
            invalidate(w, NULL, true);
        }
        return 0;
    case WM_KEYDOWN: {
        int i = sl_nav(&b->l, (unsigned)wp, lb_rows(w));
        if (i >= 0)
            lb_select(w, i, true);
        return 0;
    }
    case WM_CHAR:
        if (wp > ' ' && wp < 0x7F) {
            char s[2] = { (char)wp, 0 };
            int i = sl_find(&b->l, b->l.sel, s, false);
            if (i >= 0)
                lb_select(w, i, true);
        }
        return 0;
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

/* ------------------------------------------------------------ COMBOBOX
 *
 * CBS_DROPDOWNLIST (a list to pick from) and CBS_DROPDOWN (the same with
 * editable text: typing replaces/extends it, Backspace deletes). The window
 * is one row high; the rest of its height (from CreateWindow / the dialog
 * template, as on Windows) is the drop-down list, drawn over the window
 * like an open menu. F4 or Alt+Down opens it, arrows move, Enter takes,
 * Esc cancels; the mouse works too. Closed, Up/Down change the selection.
 * Notifications: CBN_SELCHANGE, CBN_DROPDOWN, CBN_CLOSEUP, CBN_EDITCHANGE,
 * CBN_SELENDOK. CBS_SIMPLE is drawn like CBS_DROPDOWN. */

#define CBS_SIMPLE       0x0001
#define CBS_DROPDOWN     0x0002
#define CBS_DROPDOWNLIST 0x0003
#define CBS_SORT         0x0100
#define CB_GETEDITSEL    0x0140
#define CB_LIMITTEXT     0x0141
#define CB_SETEDITSEL    0x0142
#define CB_ADDSTRING     0x0143
#define CB_DELETESTRING  0x0144
#define CB_GETCOUNT      0x0146
#define CB_GETCURSEL     0x0147
#define CB_GETLBTEXT     0x0148
#define CB_GETLBTEXTLEN  0x0149
#define CB_INSERTSTRING  0x014A
#define CB_RESETCONTENT  0x014B
#define CB_FINDSTRING    0x014C
#define CB_SELECTSTRING  0x014D
#define CB_SETCURSEL     0x014E
#define CB_SHOWDROPDOWN  0x014F
#define CB_GETITEMDATA   0x0150
#define CB_SETITEMDATA   0x0151
#define CB_GETDROPPEDSTATE 0x0157
#define CB_FINDSTRINGEXACT 0x0158
#define CB_GETITEMHEIGHT 0x0154
#define CB_GETTOPINDEX   0x015B
#define CB_SETTOPINDEX   0x015C
#define CBN_SELCHANGE  1
#define CBN_EDITCHANGE 5
#define CBN_DROPDOWN   7
#define CBN_CLOSEUP    8
#define CBN_SELENDOK   9
#define CBN_SELENDCANCEL 10
#define CB_ROW 24
#define WM_GETDLGCODE  0x0087
#define DLGC_WANTALLKEYS 0x0004

struct combo {
    struct slist l;
    int drop_h;                             /* list height below the window */
    bool dropped;
    int hot;                                /* highlighted item while dropped */
    char text[128];                         /* CBS_DROPDOWN: the edit text */
};

static struct wnd *dropped_combo;

static struct combo *combo_of(struct wnd *w) { return w ? (struct combo *)w->ctl : NULL; }
static bool combo_list_only(struct wnd *w) { return (w->style & 3) == CBS_DROPDOWNLIST; }

static void combo_notify(struct wnd *w, unsigned code)
{
    if (w->parent)
        send(w->parent, WM_COMMAND, (WPARAM)((w->id & 0xFFFF) | (code << 16)), (LPARAM)w);
}

/* The drop-down list in the top-level buffer. */
static RECT combo_drop_rect(struct wnd *w)
{
    struct combo *c = combo_of(w);
    struct wnd *top = top_of(w);
    RECT s = surface_rect(w);
    int rows = c->drop_h / 16;
    if (rows > c->l.n) rows = c->l.n;
    if (rows < 1) rows = 1;
    RECT r = { s.left, s.bottom, s.right, s.bottom + rows * 16 + 4 };
    if (r.bottom > top->buf_h) {                    /* no room below: open upwards */
        r.bottom = s.top;
        r.top = s.top - (rows * 16 + 4);
    }
    return r;
}

static int combo_drop_rows(struct wnd *w)
{
    RECT r = combo_drop_rect(w);
    return (int)(r.bottom - r.top - 4) / 16;
}

static void combo_set_sel(struct wnd *w, int i, bool notify)
{
    struct combo *c = combo_of(w);
    if (i < -1 || i >= c->l.n)
        return;
    bool changed = c->l.sel != i;
    c->l.sel = i;
    if (!combo_list_only(w))
        copy_str(c->text, i >= 0 ? c->l.items[i].text : "", sizeof(c->text));
    invalidate(w, NULL, true);
    if (changed && notify)
        combo_notify(w, CBN_SELCHANGE);
}

static void combo_show(struct wnd *w, bool show)
{
    struct combo *c = combo_of(w);
    if (c->dropped == show)
        return;
    if (show) {
        if (dropped_combo && dropped_combo != w && wnd_of(dropped_combo))
            combo_show(dropped_combo, false);
        combo_notify(w, CBN_DROPDOWN);
        c->dropped = true;
        c->hot = c->l.sel;
        dropped_combo = w;
        sl_show(&c->l, c->hot < 0 ? 0 : c->hot, combo_drop_rows(w));
        invalidate(w, NULL, true);           /* no selection highlight while open */
        present(top_of(w));
    } else {
        c->dropped = false;
        if (dropped_combo == w)
            dropped_combo = NULL;
        invalidate(top_of(w), NULL, true);   /* repaint what the list covered */
        combo_notify(w, CBN_CLOSEUP);
    }
}

/* Closes the list, taking the highlighted item (ok) or not. */
static void combo_close(struct wnd *w, bool ok)
{
    struct combo *c = combo_of(w);
    int hot = c->hot;
    combo_show(w, false);
    if (ok && hot >= 0) {
        combo_notify(w, CBN_SELENDOK);
        combo_set_sel(w, hot, true);
    } else {
        combo_notify(w, CBN_SELENDCANCEL);
    }
}

/* Called by present(): the open list over everything else. */
static void combo_draw_drop(struct wnd *top)
{
    struct wnd *w = dropped_combo;
    if (!w || !wnd_of(w) || top_of(w) != top)
        return;
    struct combo *c = combo_of(w);
    RECT r = combo_drop_rect(w);
    HANDLE dc = NovaGdiCreateSurfaceDC(top->px, top->buf_w, top->buf_h, top->buf_w, 0, 0, NULL);
    if (!dc)
        return;
    sb_fill(dc, r, 0xFFFFFF);
    HANDLE border = CreateSolidBrush(0x7A7A7A);
    FrameRect(dc, &r, border);
    DeleteObject(border);
    RECT items = { r.left + 1, r.top + 2, r.right - 1, r.bottom - 2 };
    sl_paint(dc, items, &c->l, c->hot, true);
    DeleteDC(dc);
}

/* Mouse while a list is open: inside it picks, elsewhere closes. */
static bool combo_mouse(struct wnd *top, unsigned type, int x, int y)
{
    struct wnd *w = dropped_combo;
    if (!w || !wnd_of(w) || top_of(w) != top)
        return false;
    struct combo *c = combo_of(w);
    RECT r = combo_drop_rect(w), s = surface_rect(w);
    bool in_list = x >= r.left && x < r.right && y >= r.top && y < r.bottom;
    int i = c->l.top + (y - (int)r.top - 2) / 16;
    if (in_list && (y - (int)r.top - 2) >= 0 && i < c->l.n) {
        if (type == EV_MOUSE_MOVE && i != c->hot) {
            c->hot = i;
            present(top);
        } else if (type == EV_MOUSE_UP && i == c->hot) {
            combo_close(w, true);
        } else if (type == EV_MOUSE_DOWN) {
            c->hot = i;
        }
        return true;
    }
    if (type == EV_MOUSE_DOWN) {
        bool on_combo = x >= s.left && x < s.right && y >= s.top && y < s.bottom;
        combo_close(w, false);
        (void)on_combo;
        return true;                        /* the click only closes the list */
    }
    return in_list || (x >= s.left && x < s.right && y >= s.top && y < s.bottom);
}

static LRESULT WINAPI combo_proc(HWND h, unsigned msg, WPARAM wp, LPARAM lp)
{
    struct wnd *w = wnd_of(h);
    struct combo *c = combo_of(w);
    if (!w)
        return 0;
    if (c && msg >= CB_GETEDITSEL && msg <= CB_SETTOPINDEX) {
        static const unsigned to_lb[] = {
            [CB_ADDSTRING - CB_GETEDITSEL] = LB_ADDSTRING,
            [CB_DELETESTRING - CB_GETEDITSEL] = LB_DELETESTRING,
            [CB_GETCOUNT - CB_GETEDITSEL] = LB_GETCOUNT,
            [CB_GETCURSEL - CB_GETEDITSEL] = LB_GETCURSEL,
            [CB_GETLBTEXT - CB_GETEDITSEL] = LB_GETTEXT,
            [CB_GETLBTEXTLEN - CB_GETEDITSEL] = LB_GETTEXTLEN,
            [CB_INSERTSTRING - CB_GETEDITSEL] = LB_INSERTSTRING,
            [CB_RESETCONTENT - CB_GETEDITSEL] = LB_RESETCONTENT,
            [CB_FINDSTRING - CB_GETEDITSEL] = LB_FINDSTRING,
            [CB_SELECTSTRING - CB_GETEDITSEL] = LB_SELECTSTRING,
            [CB_GETITEMDATA - CB_GETEDITSEL] = LB_GETITEMDATA,
            [CB_SETITEMDATA - CB_GETEDITSEL] = LB_SETITEMDATA,
            [CB_FINDSTRINGEXACT - CB_GETEDITSEL] = LB_FINDSTRINGEXACT,
            [CB_GETITEMHEIGHT - CB_GETEDITSEL] = LB_GETITEMHEIGHT,
            [CB_GETTOPINDEX - CB_GETEDITSEL] = LB_GETTOPINDEX,
            [CB_SETTOPINDEX - CB_GETEDITSEL] = LB_SETTOPINDEX,
        };
        switch (msg) {
        case CB_SETCURSEL: {
            int i = (int)(LONG)wp;
            combo_set_sel(w, i >= 0 && i < c->l.n ? i : -1, false);
            return i >= 0 && i < c->l.n ? i : LB_ERR;
        }
        case CB_SHOWDROPDOWN:
            combo_show(w, wp != 0);
            return 1;
        case CB_GETDROPPEDSTATE:
            return c->dropped;
        case CB_LIMITTEXT:
        case CB_SETEDITSEL:
            return 1;
        case CB_GETEDITSEL:
            return 0;
        default:
            break;
        }
        unsigned lbm = to_lb[msg - CB_GETEDITSEL];
        LRESULT r;
        if (lbm && sl_message(&c->l, lbm, wp, lp, &r)) {
            if (msg == CB_SELECTSTRING && r >= 0)
                combo_set_sel(w, (int)r, false);
            if (msg == CB_RESETCONTENT && !combo_list_only(w))
                c->text[0] = 0;
            invalidate(w, NULL, true);
            return r;
        }
        return LB_ERR;
    }
    switch (msg) {
    case WM_CREATE: {
        w->ctl = c = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*c));
        if (!c)
            return -1;
        c->l.sel = -1;
        c->hot = -1;
        c->l.sorted = (w->style & CBS_SORT) != 0;
        int height = w->rect.bottom - w->rect.top;
        c->drop_h = height > CB_ROW ? height - CB_ROW : 6 * 16;
        w->rect.bottom = w->rect.top + CB_ROW;       /* the list is not part of the window */
        return 0;
    }
    case WM_DESTROY:
        if (dropped_combo == w)
            dropped_combo = NULL;
        sl_free(&c->l);
        RtlFreeHeap(heap(), 0, c);
        w->ctl = NULL;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        bool list = combo_list_only(w);
        FillRect(dc, &r, (HANDLE)(ULONG_PTR)(list ? 15 + 1 : 5 + 1));
        HANDLE border = CreateSolidBrush(focus_wnd == w ? 0xD77800 : 0x7A7A7A);
        FrameRect(dc, &r, border);
        DeleteObject(border);
        RECT btn = { r.right - 18, 1, r.right - 1, r.bottom - 1 };
        sb_arrow(dc, btn, true, true);
        const char *t = list ? (c->l.sel >= 0 ? c->l.items[c->l.sel].text : "") : c->text;
        RECT tr = { 4, 0, r.right - 20, r.bottom };
        if (list && focus_wnd == w && !c->dropped) {
            RECT hl = { 2, 2, r.right - 20, r.bottom - 2 };
            sb_fill(dc, hl, 0xD77800);
            SetTextColor(dc, 0xFFFFFF);
        } else {
            SetTextColor(dc, 0x000000);
        }
        SetBkMode(dc, 1);
        DrawTextA(dc, t, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        if (!list && focus_wnd == w)                 /* caret at the end */
            PatBlt(dc, 4 + (int)strlen(c->text) * 8, (int)(r.bottom - 16) / 2, 1, 16, 0x00000042u);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (msg == WM_KILLFOCUS && c->dropped)
            combo_close(w, false);
        invalidate(w, NULL, true);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        combo_show(w, !c->dropped);
        return 0;
    case WM_GETDLGCODE:
        return c->dropped ? DLGC_WANTALLKEYS : 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_DOWN_ || wp == VK_UP_) {        /* Alt+Down / Alt+Up */
            if (c->dropped)
                combo_close(w, true);
            else
                combo_show(w, true);
            return 0;
        }
        return DefWindowProcA(h, msg, wp, lp);
    case WM_KEYDOWN:
        if (wp == 0x73) {                            /* F4 */
            if (c->dropped)
                combo_close(w, true);
            else
                combo_show(w, true);
            return 0;
        }
        if (c->dropped) {
            if (wp == VK_RETURN) {
                combo_close(w, true);
            } else if (wp == VK_ESCAPE) {
                combo_close(w, false);
            } else {
                struct slist tmp = c->l;
                tmp.sel = c->hot;
                int i = sl_nav(&tmp, (unsigned)wp, combo_drop_rows(w));
                if (i >= 0) {
                    c->hot = i;
                    sl_show(&c->l, i, combo_drop_rows(w));
                    present(top_of(w));
                }
            }
            return 0;
        }
        {
            int i = sl_nav(&c->l, (unsigned)wp, 1);
            if (i >= 0 && (wp == VK_UP_ || wp == VK_DOWN_ || wp == VK_HOME_ || wp == VK_END_))
                combo_set_sel(w, i, true);
        }
        return 0;
    case WM_CHAR:
        if (c->dropped && (wp == '\r' || wp == 27))
            return 0;                                /* done at WM_KEYDOWN */
        if (combo_list_only(w)) {
            if (wp > ' ' && wp < 0x7F) {             /* first letter */
                char s[2] = { (char)wp, 0 };
                int i = sl_find(&c->l, c->dropped ? c->hot : c->l.sel, s, false);
                if (i >= 0) {
                    if (c->dropped) {
                        c->hot = i;
                        sl_show(&c->l, i, combo_drop_rows(w));
                        present(top_of(w));
                    } else {
                        combo_set_sel(w, i, true);
                    }
                }
            }
            return 0;
        }
        {
            size_t n = strlen(c->text);
            if (wp == '\b' && n)
                c->text[n - 1] = 0;
            else if (wp >= ' ' && wp < 0x7F && n + 1 < sizeof(c->text))
                c->text[n] = (char)wp, c->text[n + 1] = 0;
            else
                return 0;
            c->l.sel = -1;
            invalidate(w, NULL, true);
            combo_notify(w, CBN_EDITCHANGE);
        }
        return 0;
    case WM_SETTEXT:
        if (combo_list_only(w)) {
            int i = c->l.n ? sl_find(&c->l, -1, (const char *)lp, true) : -1;
            combo_set_sel(w, i, false);
            return i >= 0;
        }
        copy_str(c->text, lp ? (const char *)lp : "", sizeof(c->text));
        invalidate(w, NULL, true);
        return 1;
    case WM_GETTEXT: {
        const char *t = combo_list_only(w) ? (c->l.sel >= 0 ? c->l.items[c->l.sel].text : "") : c->text;
        if (!wp)
            return 0;
        copy_str((char *)lp, t, (size_t)wp);
        return (LRESULT)strlen((char *)lp);
    }
    case WM_GETTEXTLENGTH:
        return (LRESULT)strlen(combo_list_only(w) ? (c->l.sel >= 0 ? c->l.items[c->l.sel].text : "") : c->text);
    default:
        return DefWindowProcA(h, msg, wp, lp);
    }
}

/* ------------------------------------------------------------ menus
 *
 * The menu bar is a 20-pixel strip at the top of the window buffer; the
 * client area starts below it. F10 opens the first menu, Alt+letter the
 * menu with that "&" mnemonic (WM_SYSCHAR -> DefWindowProc ->
 * WM_SYSCOMMAND SC_KEYMENU); arrows move, a letter or Enter chooses, Esc
 * closes; the mouse works on the bar and the open menu. Text after a tab
 * ("&Save\tCtrl+S") is right-aligned. A choice is posted as WM_COMMAND(id). */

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

/* "&File" -> 'f' (0 if none; "&&" is a literal '&'). */
static unsigned mnemonic(const char *t)
{
    for (; *t && *t != '\t'; t++)
        if (*t == '&') {
            if (t[1] == '&') {
                t++;
                continue;
            }
            unsigned c = (unsigned char)t[1];
            return c >= 'A' && c <= 'Z' ? c + 32 : c;
        }
    return 0;
}

/* The label without '&' markers, up to the tab; *mn = index of the
 * mnemonic character in it (-1 if none). Returns the length. */
static int label_text(const char *t, char *out, int max, int *mn)
{
    int n = 0;
    if (mn)
        *mn = -1;
    for (; *t && *t != '\t' && n < max - 1; t++) {
        if (*t == '&') {
            if (t[1] != '&') {
                if (mn && *mn < 0 && t[1])
                    *mn = n;
                continue;
            }
            t++;
        }
        out[n++] = *t;
    }
    out[n] = 0;
    return n;
}

static int label_len(const char *t)
{
    char buf[64];
    return label_text(t, buf, sizeof(buf), NULL);
}

/* Shortcut text after the tab, or "". */
static const char *label_right(const char *t)
{
    while (*t && *t != '\t')
        t++;
    return *t ? t + 1 : t;
}

static void label_out(HANDLE dc, int x, int y, const char *t, uint32_t color)
{
    char buf[64];
    int mn, n = label_text(t, buf, sizeof(buf), &mn);
    TextOutA(dc, x, y, buf, n);
    if (mn >= 0) {                                   /* underline the mnemonic */
        HANDLE b = CreateSolidBrush(color);
        RECT u = { x + mn * 8, y + 14, x + mn * 8 + 8, y + 15 };
        FillRect(dc, &u, b);
        DeleteObject(b);
    }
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
    int w = 0, r = 0;
    for (int i = 0; i < m->n; i++) {
        int l = label_len(m->items[i].text), k = (int)strlen(label_right(m->items[i].text));
        w = l > w ? l : w;
        r = k > r ? k : r;
    }
    return w * 8 + 48 + (r ? r * 8 + 24 : 0);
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
        uint32_t color = (m->items[i].flags & MF_GRAYED) ? 0x6D6D6D : 0x000000;
        SetTextColor(dc, color);
        label_out(dc, x + 8, 2, m->items[i].text, color);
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
            uint32_t color = (it->flags & MF_GRAYED) ? 0x6D6D6D : 0x000000;
            SetTextColor(dc, color);
            if (it->flags & MF_CHECKED)
                TextOutA(dc, x + 8, iy + 2, "*", 1);
            label_out(dc, x + 24, iy + 2, it->text, color);
            const char *right = label_right(it->text);
            if (*right)
                TextOutA(dc, x + wdt - 12 - (int)strlen(right) * 8, iy + 2, right, (int)strlen(right));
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

/* Index of the bar item (or popup item) whose mnemonic is c, or -1. */
static int find_mnemonic(struct menu *m, unsigned c)
{
    if (c >= 'A' && c <= 'Z')
        c += 32;
    for (int i = 0; m && c && i < m->n; i++)
        if (!(m->items[i].flags & MF_SEPARATOR) && mnemonic(m->items[i].text) == c)
            return i;
    return -1;
}

/* WM_SYSCOMMAND SC_KEYMENU: Alt+letter on a window with a menu bar. */
static bool menu_keymenu(struct wnd *top, unsigned c)
{
    struct menu *m = top->menu;
    int i = find_mnemonic(m, c);
    if (i < 0)
        return false;
    if (m->items[i].sub)
        menu_open(top, i);
    else
        menu_choose(top, &m->items[i]);
    return true;
}

static bool menu_key(struct wnd *top, unsigned key)
{
    struct menu *m = top->menu;
    unsigned k = key & 0xFF;
    if (!ms.open || ms.top != top) {
        if (k == K_F10 && !(key & (K_CTRL | K_ALT)) && m && m->n) {
            menu_open(top, 0);
            return true;
        }
        return false;
    }
    struct menu *sub = m->items[ms.bar].sub;
    switch (k) {
    case 27:
    case K_F10:
        menu_close();
        break;
    case K_LEFT:
    case K_RIGHT:
        menu_open(top, (ms.bar + (k == K_RIGHT ? 1 : m->n - 1)) % m->n);
        break;
    case K_UP:
    case K_DOWN:
        if (sub && ms.item >= 0) {
            int i = ms.item;
            for (int n = 0; n < sub->n; n++) {
                i = (i + (k == K_DOWN ? 1 : sub->n - 1)) % sub->n;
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
    default: {
        /* A letter (with or without Alt): an item of the open menu, else
         * another menu of the bar. */
        int i = find_mnemonic(sub, k);
        if (i >= 0) {
            if (selectable(&sub->items[i]))
                menu_choose(top, &sub->items[i]);
        } else if (find_mnemonic(m, k) >= 0) {
            menu_keymenu(top, k);
        }
        break;                              /* anything else is swallowed */
    }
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

/* ------------------------------------------------------------ menu resources
 *
 * RT_MENU templates: MENU (version 0) and MENUEX (version 1). */

#define RT_MENU 4
#define MF_END_ 0x0080

static const WORD *sz_or_ord(const WORD *p, char *text, size_t size, WORD *ord);

static const WORD *menu_items(struct menu *m, const WORD *p, bool ex, int depth)
{
    for (;;) {
        unsigned flags, id = 0, type = 0;
        bool popup, last;
        char text[64];
        if (ex) {
            p = (const WORD *)(((ULONG_PTR)p + 3) & ~(ULONG_PTR)3);
            type = *(const DWORD *)p;
            unsigned state = *(const DWORD *)(p + 2);
            id = *(const DWORD *)(p + 4);
            unsigned res = p[6];
            p += 7;
            p = sz_or_ord(p, text, sizeof(text), NULL);
            popup = res & 0x01;
            last = res & MF_END_;
            flags = (type & MF_SEPARATOR) | (state & (MF_GRAYED | MF_DISABLED | MF_CHECKED));
            if (popup) {
                p = (const WORD *)(((ULONG_PTR)p + 3) & ~(ULONG_PTR)3);
                p += 2;                              /* help id */
            }
        } else {
            flags = *p++;
            popup = flags & MF_POPUP;
            last = flags & MF_END_;
            if (!popup)
                id = *p++;
            p = sz_or_ord(p, text, sizeof(text), NULL);
            flags &= MF_GRAYED | MF_DISABLED | MF_CHECKED | MF_SEPARATOR;
            if (!popup && !id && !text[0])
                flags |= MF_SEPARATOR;
        }
        if (popup) {
            struct menu *sub = depth < 4 ? menu_new() : NULL;
            if (!sub)
                return NULL;
            p = menu_items(sub, p, ex, depth + 1);
            if (!p || !AppendMenuA(m, MF_POPUP | flags, (ULONG_PTR)sub, text))
                return NULL;
        } else if (!AppendMenuA(m, flags, id, (flags & MF_SEPARATOR) ? NULL : text)) {
            return NULL;
        }
        if (last)
            return p;
    }
}

DLLEXPORT HANDLE WINAPI LoadMenuIndirectA(const void *tmpl)
{
    const WORD *p = tmpl;
    bool ex = p[0] == 1;
    p = (const WORD *)((const BYTE *)(p + 2) + p[1]);   /* skip the header */
    HANDLE m = menu_new();
    if (m && !menu_items(m, p, ex, 0)) {
        DestroyMenu(m);
        return NULL;
    }
    return m;
}

DLLEXPORT HANDLE WINAPI LoadMenuIndirectW(const void *tmpl) { return LoadMenuIndirectA(tmpl); }

DLLEXPORT HANDLE WINAPI LoadMenuA(HANDLE inst, const char *name)
{
    PVOID r = FindResourceA(inst, name, (const char *)(ULONG_PTR)RT_MENU);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? LoadMenuIndirectA(t) : NULL;
}

DLLEXPORT HANDLE WINAPI LoadMenuW(HANDLE inst, const WCHAR *name)
{
    PVOID r = FindResourceW(inst, name, (const WCHAR *)(ULONG_PTR)RT_MENU);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? LoadMenuIndirectA(t) : NULL;
}

/* ------------------------------------------------------------ accelerators
 *
 * TranslateAccelerator matches WM_KEYDOWN / WM_SYSKEYDOWN against FVIRTKEY
 * entries (with the Shift/Ctrl/Alt state of the message), and WM_CHAR /
 * WM_SYSCHAR against character entries ("^S" is Ctrl+S's character 19).
 * A match sends WM_COMMAND(MAKEWPARAM(id, 1), 0) to the window, after
 * WM_INITMENU, unless the command is a grayed item of the window's menu. */

#define RT_ACCELERATOR 9
#define FVIRTKEY  0x01
#define FSHIFT    0x04
#define FCONTROL  0x08
#define FALT      0x10
#define ACCEL_MAGIC 0x4C434341u            /* "ACCL" */

typedef struct { BYTE fVirt; WORD key, cmd; } ACCEL;

struct accel_table {
    uint32_t magic;
    int n;
    ACCEL e[];
};

static struct accel_table *accel_of(HANDLE h)
{
    struct accel_table *t = h;
    return t && t->magic == ACCEL_MAGIC ? t : NULL;
}

DLLEXPORT HANDLE WINAPI CreateAcceleratorTableA(const ACCEL *a, int n)
{
    if (!a || n <= 0) {
        RtlSetLastWin32Error(87);
        return NULL;
    }
    struct accel_table *t = RtlAllocateHeap(heap(), 0, sizeof(*t) + (SIZE_T)n * sizeof(ACCEL));
    if (!t)
        return NULL;
    t->magic = ACCEL_MAGIC;
    t->n = n;
    memcpy(t->e, a, (SIZE_T)n * sizeof(ACCEL));
    return t;
}

DLLEXPORT HANDLE WINAPI CreateAcceleratorTableW(const ACCEL *a, int n)
{
    return CreateAcceleratorTableA(a, n);
}

DLLEXPORT BOOL WINAPI DestroyAcceleratorTable(HANDLE h)
{
    struct accel_table *t = accel_of(h);
    if (!t)
        return 0;
    t->magic = 0;
    RtlFreeHeap(heap(), 0, t);
    return 1;
}

DLLEXPORT int WINAPI CopyAcceleratorTableA(HANDLE h, ACCEL *out, int n)
{
    struct accel_table *t = accel_of(h);
    if (!t)
        return 0;
    if (!out)
        return t->n;
    int k = n < t->n ? n : t->n;
    memcpy(out, t->e, (SIZE_T)k * sizeof(ACCEL));
    return k;
}

DLLEXPORT int WINAPI CopyAcceleratorTableW(HANDLE h, ACCEL *out, int n)
{
    return CopyAcceleratorTableA(h, out, n);
}

/* Resource form: 8-byte entries { WORD fFlags, key, cmd, pad }, the last
 * one has 0x80 in fFlags. */
static HANDLE load_accel(const WORD *r, DWORD size)
{
    ACCEL a[128];
    int n = 0;
    for (DWORD off = 0; off + 8 <= size && n < 128; off += 8) {
        const WORD *e = (const WORD *)((const BYTE *)r + off);
        a[n].fVirt = (BYTE)(e[0] & 0x7F);
        a[n].key = e[1];
        a[n].cmd = e[2];
        n++;
        if (e[0] & 0x80)
            break;
    }
    return CreateAcceleratorTableA(a, n);
}

DLLEXPORT HANDLE WINAPI LoadAcceleratorsA(HANDLE inst, const char *name)
{
    PVOID r = FindResourceA(inst, name, (const char *)(ULONG_PTR)RT_ACCELERATOR);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? load_accel(t, SizeofResource(inst, r)) : NULL;
}

DLLEXPORT HANDLE WINAPI LoadAcceleratorsW(HANDLE inst, const WCHAR *name)
{
    PVOID r = FindResourceW(inst, name, (const WCHAR *)(ULONG_PTR)RT_ACCELERATOR);
    const void *t = r ? LoadResource(inst, r) : NULL;
    return t ? load_accel(t, SizeofResource(inst, r)) : NULL;
}

DLLEXPORT int WINAPI TranslateAcceleratorA(HWND h, HANDLE accel, MSG *m)
{
    struct accel_table *t = accel_of(accel);
    struct wnd *w = wnd_of(h);
    if (!t || !w || !m)
        return 0;
    bool key = m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN;
    bool chr = m->message == WM_CHAR || m->message == WM_SYSCHAR;
    if (!key && !chr)
        return 0;
    BYTE mods = (BYTE)(((GetKeyState(VK_SHIFT_) & 0x8000) ? FSHIFT : 0) |
                       ((GetKeyState(VK_CONTROL_) & 0x8000) ? FCONTROL : 0) |
                       ((GetKeyState(VK_MENU_) & 0x8000) ? FALT : 0));
    for (int i = 0; i < t->n; i++) {
        ACCEL *e = &t->e[i];
        bool hit;
        if (e->fVirt & FVIRTKEY)
            hit = key && e->key == (m->wParam & 0xFFFF) &&
                  (e->fVirt & (FSHIFT | FCONTROL | FALT)) == mods;
        else
            hit = chr && e->key == (m->wParam & 0xFFFF) &&
                  ((e->fVirt & FALT) != 0) == (m->message == WM_SYSCHAR);
        if (!hit)
            continue;
        struct wnd *top = top_of(w);
        if (top->menu) {
            struct mitem *it = find_item(top->menu, e->cmd, 0);
            send(top, WM_INITMENU, (WPARAM)top->menu, 0);
            if (it && (it->flags & (MF_GRAYED | MF_DISABLED)))
                return 1;                   /* swallowed, no command */
        }
        send(w, WM_COMMAND, (WPARAM)(e->cmd | (1u << 16)), 0);
        return 1;
    }
    return 0;
}

DLLEXPORT int WINAPI TranslateAcceleratorW(HWND h, HANDLE accel, MSG *m)
{
    return TranslateAcceleratorA(h, accel, m);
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

static struct wnd *prev_tabstop(struct wnd *dlg, struct wnd *from)
{
    struct wnd *list[64];
    int n = children_of(dlg, list, 64), at = 0;
    for (int i = 0; i < n; i++)
        if (list[i] == from)
            at = i;
    for (int k = 1; k <= n; k++) {
        struct wnd *c = list[(at - k + 2 * n) % n];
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
        else if (atom == 0x83)
            cname = "LISTBOX";
        else if (atom == 0x84)
            cname = "SCROLLBAR";
        else if (atom == 0x85)
            cname = "COMBOBOX";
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

/* The control a dialog mnemonic (Alt+letter, or the letter alone when
 * the focus is on a button) selects: a button with "&x" itself, or for a
 * label ("&Name:") the next tab stop after it. */
static struct wnd *dialog_mnemonic(struct wnd *dlg, unsigned c)
{
    struct wnd *list[64];
    int n = children_of(dlg, list, 64);
    if (c >= 'A' && c <= 'Z')
        c += 32;
    for (int i = 0; i < n; i++) {
        struct wnd *k = list[i];
        if (!k->visible || (k->style & WS_DISABLED) || mnemonic(k->text) != c)
            continue;
        if (k->cls && name_eq(k->cls->name, "STATIC"))
            return next_tabstop(dlg, k);
        return k;
    }
    return NULL;
}

/* Dialog keyboard: Tab / Shift+Tab = next / previous tab stop, Enter = the
 * focused push button or the default button, Esc = IDCANCEL, Alt+letter =
 * the control with that mnemonic. Everything else is translated
 * (WM_CHAR) and dispatched. */
DLLEXPORT BOOL WINAPI IsDialogMessageA(HWND h, MSG *m)
{
    struct wnd *dlg = wnd_of(h), *target = wnd_of(m->hwnd);
    if (!dlg || !target || top_of(target) != dlg)
        return 0;
    struct dialog *d = dialog_of(dlg);
    struct wnd *f = focus_wnd && wnd_of(focus_wnd) && top_of(focus_wnd) == dlg ? focus_wnd : NULL;
    bool want_return = f && f->cls && name_eq(f->cls->name, "EDIT") && (f->style & ES_WANTRETURN);
    bool in_edit = f && f->cls && name_eq(f->cls->name, "EDIT");
    if (f && (m->message == WM_KEYDOWN || m->message == WM_CHAR) &&
        (send(f, WM_GETDLGCODE, m->wParam, (LPARAM)m) & DLGC_WANTALLKEYS)) {
        TranslateMessage(m);                /* e.g. an open combo box list */
        DispatchMessageA(m);
        return 1;
    }
    if (m->message == WM_KEYDOWN && !(GetKeyState(VK_CONTROL_) & 0x8000)) {
        if (m->wParam == VK_TAB_) {
            struct wnd *n = (GetKeyState(VK_SHIFT_) & 0x8000) ? prev_tabstop(dlg, f) : next_tabstop(dlg, f);
            if (n)
                SetFocus(n);
            return 1;
        }
        if (m->wParam == VK_ESCAPE_) {
            send(dlg, WM_COMMAND, IDCANCEL_, (LPARAM)GetDlgItem(dlg, IDCANCEL_));
            return 1;
        }
        if (m->wParam == VK_RETURN_ && !want_return) {
            if (f && f->cls && name_eq(f->cls->name, "BUTTON") && !is_checkbox(f)) {
                send(f, BM_CLICK, 0, 0);
            } else {
                int id = d ? d->def_id : IDOK_;
                send(dlg, WM_COMMAND, (WPARAM)id, (LPARAM)GetDlgItem(dlg, id));
            }
            return 1;
        }
    }
    if (m->message == WM_CHAR && (m->wParam == '\t' || m->wParam == 27 ||
                                  (m->wParam == '\r' && !want_return)))
        return 1;                           /* handled at WM_KEYDOWN */
    if (m->message == WM_SYSCHAR || (m->message == WM_CHAR && !in_edit && m->wParam > ' ' &&
                                     m->wParam < 0x7F && dialog_mnemonic(dlg, (unsigned)m->wParam))) {
        struct wnd *k = dialog_mnemonic(dlg, (unsigned)m->wParam);
        if (!k) {
            MessageBeep(0);
            return 1;
        }
        SetFocus(k);
        if (k->cls && name_eq(k->cls->name, "BUTTON"))
            send(k, BM_CLICK, 0, 0);
        return 1;
    }
    TranslateMessage(m);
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
    CreateWindowExA(0, "STATIC", text, WS_CHILD | WS_VISIBLE | 0x80 /* SS_NOPREFIX */, 20, 20, 380, 80, w,
                    (HANDLE)(ULONG_PTR)MB_TEXT_ID, NULL, NULL);
    HWND ok = CreateWindowExA(0, "BUTTON", "OK", WS_CHILD | WS_VISIBLE, 310, 108, 90, 28, w,
                              (HANDLE)(ULONG_PTR)IDOK, NULL, NULL);
    ShowWindow(w, 1);
    SetFocus(ok);
    MSG m;
    while (!st.done && GetMessageA(&m, NULL, 0, 0)) {
        if (wnd_of(m.hwnd) && top_of(m.hwnd) != w && m.message != WM_PAINT && m.message != WM_TIMER)
            continue;                       /* modal: input to other windows is dropped */
        TranslateMessage(&m);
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

/* ------------------------------------------------------------ Phase 9.11: layout, bitmaps */

/* Child windows only: top-level windows are placed and sized by the
 * compositor (their buffer is fixed at creation). */
DLLEXPORT BOOL WINAPI MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL repaint)
{
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    if (!w->parent)
        return 1;
    if (cx < 0)
        cx = 0;
    if (cy < 0)
        cy = 0;
    RECT old = w->rect;
    bool resized = old.right - old.left != cx || old.bottom - old.top != cy;
    w->rect = (RECT){ x, y, x + cx, y + cy };
    if (repaint || resized) {
        invalidate(w->parent, &old, true);
        invalidate(w, NULL, true);
    }
    if (resized)
        send(w, WM_SIZE, 0, (LPARAM)(cx | ((LPARAM)cy << 16)));
    return 1;
}

#define SWP_NOSIZE     0x0001
#define SWP_NOMOVE     0x0002
#define SWP_SHOWWINDOW 0x0040
#define SWP_HIDEWINDOW 0x0080

/* Z order is not tracked for children (insert_after is ignored). */
DLLEXPORT BOOL WINAPI SetWindowPos(HWND h, HWND insert_after, int x, int y, int cx, int cy,
                                   unsigned flags)
{
    (void)insert_after;
    struct wnd *w = wnd_of(h);
    if (!w)
        return 0;
    if (!(flags & SWP_NOMOVE) || !(flags & SWP_NOSIZE)) {
        RECT r = w->rect;
        if (flags & SWP_NOMOVE) {
            x = r.left;
            y = r.top;
        }
        if (flags & SWP_NOSIZE) {
            cx = r.right - r.left;
            cy = r.bottom - r.top;
        }
        MoveWindow(h, x, y, cx, cy, 1);
    }
    if (flags & SWP_SHOWWINDOW)
        ShowWindow(h, 1);
    if (flags & SWP_HIDEWINDOW)
        ShowWindow(h, 0);
    return 1;
}

DLLEXPORT int WINAPI GetDlgCtrlID(HWND h)
{
    struct wnd *w = wnd_of(h);
    return w && w->parent ? (int)w->id : 0;
}

DLLIMPORT HANDLE WINAPI CreateCompatibleBitmap(HANDLE, int, int);
DLLIMPORT int WINAPI SetDIBits(HANDLE, HANDLE, unsigned, unsigned, const void *, const void *,
                               unsigned);

typedef struct {
    DWORD biSize;
    LONG biWidth, biHeight;
    uint16_t biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BMIH;

/* A RT_BITMAP resource (a DIB without the file header) as a bitmap. */
static HANDLE load_bitmap(HANDLE inst, const char *name)
{
    PVOID res = FindResourceA(inst, name, (const char *)(ULONG_PTR)2);   /* RT_BITMAP */
    const BMIH *bi = res ? LoadResource(inst, res) : NULL;
    if (!bi || bi->biSize < sizeof(BMIH) || bi->biWidth <= 0 || bi->biHeight == 0) {
        RtlSetLastWin32Error(1814);                    /* ERROR_RESOURCE_NAME_NOT_FOUND */
        return NULL;
    }
    int h = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight;
    DWORD colors = bi->biClrUsed ? bi->biClrUsed : bi->biBitCount <= 8 ? 1u << bi->biBitCount : 0;
    const uint8_t *bits = (const uint8_t *)bi + bi->biSize + colors * 4;
    HANDLE bm = CreateCompatibleBitmap(NULL, bi->biWidth, h);
    if (bm && SetDIBits(NULL, bm, 0, (unsigned)h, bits, bi, 0) != h) {
        DeleteObject(bm);
        bm = NULL;
    }
    return bm;
}

DLLEXPORT HANDLE WINAPI LoadBitmapA(HANDLE inst, const char *name)
{
    return load_bitmap(inst, name);
}

DLLEXPORT HANDLE WINAPI LoadBitmapW(HANDLE inst, const WCHAR *name)
{
    char a[128];
    if ((ULONG_PTR)name < 0x10000)
        return load_bitmap(inst, (const char *)name);
    w_to_a(name, a, sizeof(a));
    return load_bitmap(inst, a);
}

#define IMAGE_BITMAP 0

/* LoadImage: bitmaps from resources (no files, no resizing). */
DLLEXPORT HANDLE WINAPI LoadImageA(HANDLE inst, const char *name, unsigned type, int cx, int cy,
                                   unsigned flags)
{
    (void)cx; (void)cy;
    if (type != IMAGE_BITMAP || (flags & 0x10)) {     /* LR_LOADFROMFILE */
        RtlSetLastWin32Error(50);                      /* ERROR_NOT_SUPPORTED */
        return NULL;
    }
    return load_bitmap(inst, name);
}

DLLEXPORT HANDLE WINAPI LoadImageW(HANDLE inst, const WCHAR *name, unsigned type, int cx, int cy,
                                   unsigned flags)
{
    char a[128];
    if ((ULONG_PTR)name >= 0x10000) {
        w_to_a(name, a, sizeof(a));
        return LoadImageA(inst, a, type, cx, cy, flags);
    }
    return LoadImageA(inst, (const char *)name, type, cx, cy, flags);
}
