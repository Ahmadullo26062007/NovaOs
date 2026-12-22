/* wingui.exe — Phase 9.2: a classic Win32 GUI program (window class,
 * message loop, WM_PAINT with GDI, child BUTTON/STATIC controls, a timer,
 * keyboard input, MessageBox) on the NovaOS user32.dll / gdi32.dll.
 * Keys: b = focus the button, space = press it, m = message box, q = quit. */
#include "win32.h"

typedef struct { long left, top, right, bottom; } RECT;
typedef struct { void *hwnd; unsigned message; unsigned long long wParam; long long lParam;
                 DWORD time; long x, y; DWORD priv; } MSG;
typedef struct { HANDLE hdc; BOOL erase; RECT rc; BOOL a, b; unsigned char r[32]; } PAINTSTRUCT;
typedef long long (WINAPI *WNDPROC)(HANDLE, unsigned, unsigned long long, long long);
typedef struct { unsigned style; WNDPROC proc; int ce, we; HANDLE inst, icon, cursor, bg;
                 const char *menu, *name; } WNDCLASSA;

IMPORT unsigned short WINAPI RegisterClassA(const WNDCLASSA *);
IMPORT HANDLE WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT BOOL WINAPI ShowWindow(HANDLE, int);
IMPORT BOOL WINAPI UpdateWindow(HANDLE);
IMPORT BOOL WINAPI GetMessageA(MSG *, HANDLE, unsigned, unsigned);
IMPORT BOOL WINAPI TranslateMessage(const MSG *);
IMPORT long long WINAPI DispatchMessageA(const MSG *);
IMPORT long long WINAPI DefWindowProcA(HANDLE, unsigned, unsigned long long, long long);
IMPORT void WINAPI PostQuitMessage(int);
IMPORT HANDLE WINAPI BeginPaint(HANDLE, PAINTSTRUCT *);
IMPORT BOOL WINAPI EndPaint(HANDLE, const PAINTSTRUCT *);
IMPORT BOOL WINAPI GetClientRect(HANDLE, RECT *);
IMPORT int WINAPI FillRect(HANDLE, const RECT *, HANDLE);
IMPORT unsigned long long WINAPI SetTimer(HANDLE, unsigned long long, unsigned, void *);
IMPORT BOOL WINAPI KillTimer(HANDLE, unsigned long long);
IMPORT HANDLE WINAPI SetFocus(HANDLE);
IMPORT HANDLE WINAPI GetDC(HANDLE);
IMPORT int WINAPI ReleaseDC(HANDLE, HANDLE);
IMPORT BOOL WINAPI SetWindowTextA(HANDLE, const char *);
IMPORT BOOL WINAPI InvalidateRect(HANDLE, const RECT *, BOOL);
IMPORT HANDLE WINAPI LoadCursorA(HANDLE, const char *);
IMPORT HANDLE WINAPI CreateSolidBrush(DWORD);
IMPORT HANDLE WINAPI CreatePen(int, int, DWORD);
IMPORT HANDLE WINAPI SelectObject(HANDLE, HANDLE);
IMPORT BOOL WINAPI DeleteObject(HANDLE);
IMPORT BOOL WINAPI Rectangle(HANDLE, int, int, int, int);
IMPORT BOOL WINAPI Ellipse(HANDLE, int, int, int, int);
IMPORT BOOL WINAPI MoveToEx(HANDLE, int, int, void *);
IMPORT BOOL WINAPI LineTo(HANDLE, int, int);
IMPORT BOOL WINAPI TextOutA(HANDLE, int, int, const char *, int);
IMPORT DWORD WINAPI SetTextColor(HANDLE, DWORD);
IMPORT int WINAPI SetBkMode(HANDLE, int);
IMPORT DWORD WINAPI GetPixel(HANDLE, int, int);
IMPORT HANDLE WINAPI CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
                                 DWORD, DWORD, const char *);

#define RGB(r, g, b) ((DWORD)((r) | ((g) << 8) | ((b) << 16)))
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_PAINT 0x000F
#define WM_CHAR 0x0102
#define WM_COMMAND 0x0111
#define WM_TIMER 0x0113
#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_VISIBLE 0x10000000
#define WS_CHILD 0x40000000
#define ID_BUTTON 101
#define ID_LABEL 102

static HANDLE button, label;
static int paints, ticks, clicks;

/* One write per line, so kernel log lines cannot land in the middle. */
static void say(const char *s)
{
    char line[128] = "wingui: ";
    int n = 8;
    while (*s && n < 124)
        line[n++] = *s++;
    line[n++] = '\r';
    line[n++] = '\n';
    line[n] = 0;
    out(line);
}

static long long WINAPI proc(HANDLE hwnd, unsigned msg, unsigned long long wp, long long lp)
{
    switch (msg) {
    case WM_CREATE:
        button = CreateWindowExA(0, "BUTTON", "Click me", WS_CHILD | WS_VISIBLE, 250, 200, 120, 32,
                                 hwnd, (HANDLE)ID_BUTTON, 0, 0);
        label = CreateWindowExA(0, "STATIC", "clicks: 0", WS_CHILD | WS_VISIBLE, 250, 240, 140, 20,
                                hwnd, (HANDLE)ID_LABEL, 0, 0);
        SetTimer(hwnd, 1, 50, 0);
        say(button && label ? "created button and label" : "child creation FAILED");
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HANDLE dc = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        HANDLE bg = CreateSolidBrush(RGB(250, 250, 255));
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        HANDLE green = CreateSolidBrush(RGB(13, 171, 57));
        HANDLE pink = CreateSolidBrush(RGB(220, 40, 160));
        HANDLE pen = CreatePen(0, 3, RGB(30, 60, 200));
        HANDLE old_brush = SelectObject(dc, green), old_pen = SelectObject(dc, pen);
        Rectangle(dc, 20, 20, 180, 120);
        SelectObject(dc, pink);
        Ellipse(dc, 200, 20, 360, 140);
        MoveToEx(dc, 20, 160, 0);
        LineTo(dc, 360, 180);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(green);
        DeleteObject(pink);
        DeleteObject(pen);
        SetBkMode(dc, 1);
        SetTextColor(dc, RGB(0, 0, 0));
        TextOutA(dc, 20, 200, "Hello from GDI!", 15);
        HANDLE big = CreateFontA(-32, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 0, 0, "Arial");
        HANDLE old_font = SelectObject(dc, big);
        SetTextColor(dc, RGB(200, 30, 30));
        TextOutA(dc, 20, 222, "NovaOS", 6);
        SelectObject(dc, old_font);
        DeleteObject(big);
        EndPaint(hwnd, &ps);
        if (++paints == 1) {
            HANDLE g = GetDC(hwnd);           /* read back what GDI drew */
            DWORD in_rect = GetPixel(g, 100, 70), in_ellipse = GetPixel(g, 280, 80),
                  outside = GetPixel(g, 195, 10);
            ReleaseDC(hwnd, g);
            say(in_rect == RGB(13, 171, 57) && in_ellipse == RGB(220, 40, 160) &&
                outside == RGB(250, 250, 255) ? "painted, GetPixel ok" : "painted, GetPixel WRONG");
        }
        return 0;
    }
    case WM_TIMER:
        if (++ticks == 3) {
            say("timer x3");
            KillTimer(hwnd, 1);
        }
        return 0;
    case WM_COMMAND:
        if ((wp & 0xFFFF) == ID_BUTTON) {
            clicks++;
            char text[] = "clicks: 0";
            text[8] = (char)('0' + clicks % 10);
            SetWindowTextA(label, text);
            say("button clicked");
            SetFocus(hwnd);                 /* keys go to the main window again */
        }
        return 0;
    case WM_CHAR:
        if (wp == 'b')
            SetFocus(button);
        else if (wp == 'm')
            say(MessageBoxA(hwnd, "A modal message box\nfrom user32.dll", "wingui", 0) == 1
                ? "message box returned IDOK" : "message box returned something else");
        else if (wp == 'q')
            PostQuitMessage(7);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(void)
{
    WNDCLASSA wc = { 0, proc, 0, 0, 0, 0, LoadCursorA(0, (const char *)32512), (HANDLE)(5 + 1), 0,
                     "NovaGuiTest" };
    if (!RegisterClassA(&wc)) {
        say("RegisterClassA FAILED");
        return 1;
    }
    HANDLE w = CreateWindowExA(0, "NovaGuiTest", "wingui", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                               100, 100, 400 + 16, 300 + 39, 0, 0, 0, 0);
    if (!w) {
        say("CreateWindowExA FAILED");
        return 1;
    }
    UpdateWindow(w);
    MSG m;
    while (GetMessageA(&m, 0, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    out("wingui: message loop ended, clicks=");
    out_num((unsigned)clicks);
    out(", quit code ");
    out_num((unsigned)m.wParam);
    out("\r\n");
    return (int)m.wParam;
}
