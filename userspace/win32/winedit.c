/* winedit.exe — Phase 9.3: EDIT controls (single-line and multi-line)
 * and a menu bar, driven by real key presses (arrows, Home/End,
 * Backspace/Delete, F10). Results are reported on the console. */
#include "win32.h"

typedef struct { void *hwnd; unsigned message; unsigned long long wParam; long long lParam;
                 DWORD time; long x, y; DWORD priv; } MSG;
typedef long long (WINAPI *WNDPROC)(HANDLE, unsigned, unsigned long long, long long);
typedef struct { unsigned style; WNDPROC proc; int ce, we; HANDLE inst, icon, cursor, bg;
                 const char *menu, *name; } WNDCLASSA;

IMPORT unsigned short WINAPI RegisterClassA(const WNDCLASSA *);
IMPORT HANDLE WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT BOOL WINAPI GetMessageA(MSG *, HANDLE, unsigned, unsigned);
IMPORT long long WINAPI DispatchMessageA(const MSG *);
IMPORT BOOL WINAPI TranslateMessage(const MSG *);
IMPORT long long WINAPI DefWindowProcA(HANDLE, unsigned, unsigned long long, long long);
IMPORT void WINAPI PostQuitMessage(int);
IMPORT BOOL WINAPI DestroyWindow(HANDLE);
IMPORT HANDLE WINAPI SetFocus(HANDLE);
IMPORT int WINAPI GetWindowTextA(HANDLE, char *, int);
IMPORT HANDLE WINAPI CreateMenu(void);
IMPORT HANDLE WINAPI CreatePopupMenu(void);
IMPORT BOOL WINAPI AppendMenuA(HANDLE, unsigned, unsigned long long, const char *);
IMPORT BOOL WINAPI SetMenu(HANDLE, HANDLE);
IMPORT long long WINAPI SendMessageA(HANDLE, unsigned, unsigned long long, long long);

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_COMMAND 0x0111
#define WM_INITMENUPOPUP 0x0117
#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_VISIBLE 0x10000000
#define WS_CHILD 0x40000000
#define ES_MULTILINE 0x0004
#define EN_CHANGE 0x0300
#define MF_STRING 0
#define MF_GRAYED 1
#define MF_CHECKED 8
#define MF_POPUP 0x10
#define MF_SEPARATOR 0x800

static HANDLE edit1, edit2;
static int changes;

static void say(const char *a, const char *b)
{
    char line[160] = "winedit: ";
    int n = 9;
    while (*a && n < 150)
        line[n++] = *a++;
    while (b && *b && n < 154) {
        char c = *b++;
        if (c == '\r') { line[n++] = '\\'; line[n++] = 'r'; }
        else if (c == '\n') { line[n++] = '\\'; line[n++] = 'n'; }
        else line[n++] = c;
    }
    line[n++] = '\r';
    line[n++] = '\n';
    line[n] = 0;
    out(line);
}

static int eq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static long long WINAPI proc(HANDLE hwnd, unsigned msg, unsigned long long wp, long long lp)
{
    char text[128];
    switch (msg) {
    case WM_CREATE: {
        HANDLE bar = CreateMenu(), file = CreatePopupMenu(), edit = CreatePopupMenu(),
               help = CreatePopupMenu();
        AppendMenuA(file, MF_STRING, 201, "&Hello");
        AppendMenuA(file, MF_SEPARATOR, 0, 0);
        AppendMenuA(file, MF_STRING, 202, "E&xit");
        AppendMenuA(edit, MF_STRING | MF_CHECKED, 251, "&Check");
        AppendMenuA(edit, MF_STRING | MF_GRAYED, 252, "&Gray");
        AppendMenuA(help, MF_STRING, 301, "&About");
        AppendMenuA(bar, MF_POPUP, (unsigned long long)file, "&File");
        AppendMenuA(bar, MF_POPUP, (unsigned long long)edit, "&Edit");
        AppendMenuA(bar, MF_POPUP, (unsigned long long)help, "&Help");
        SetMenu(hwnd, bar);
        edit1 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE, 20, 20, 300, 24, hwnd,
                                (HANDLE)401, 0, 0);
        edit2 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_MULTILINE, 20, 60, 300,
                                100, hwnd, (HANDLE)402, 0, 0);
        SetFocus(edit1);
        say(edit1 && edit2 ? "ready" : "edit creation FAILED", 0);
        return 0;
    }
    case WM_INITMENUPOPUP: {
        char t[] = "popup 0";
        t[6] = (char)('0' + (lp & 0xFF));
        say(t, 0);
        return 0;
    }
    case WM_COMMAND:
        switch (wp & 0xFFFF) {
        case 201: say("menu: Hello", 0); return 0;
        case 251: say("menu: Check", 0); return 0;
        case 252: say("menu: Gray (must not happen)", 0); return 0;
        case 301: say("menu: About", 0); return 0;
        case 202:
            say("menu: Exit", 0);
            DestroyWindow(hwnd);
            return 0;
        case 401:
            if ((wp >> 16) == EN_CHANGE) {
                changes++;
                GetWindowTextA(edit1, text, sizeof(text));
                if (eq(text, "-novax")) {
                    say("edit1 = ", text);
                    SetFocus(edit2);
                }
            }
            return 0;
        case 402:
            if ((wp >> 16) == EN_CHANGE) {
                GetWindowTextA(edit2, text, sizeof(text));
                if (eq(text, "axb\r\ncde")) {
                    say("edit2 = ", text);
                    SetFocus(hwnd);         /* F10 and the menu next */
                }
            }
            return 0;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(changes > 0 ? 0 : 1);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(void)
{
    WNDCLASSA wc = { 0, proc, 0, 0, 0, 0, 0, (HANDLE)(15 + 1), 0, "NovaEditTest" };
    RegisterClassA(&wc);
    if (!CreateWindowExA(0, "NovaEditTest", "winedit", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0,
                         360 + 16, 220 + 39, 0, 0, 0, 0)) {
        say("CreateWindowExA FAILED", 0);
        return 1;
    }
    MSG m;
    while (GetMessageA(&m, 0, 0, 0)) {
        TranslateMessage(&m);               /* WM_KEYDOWN -> WM_CHAR */
        DispatchMessageA(&m);
    }
    say("done", 0);
    return (int)m.wParam;
}
