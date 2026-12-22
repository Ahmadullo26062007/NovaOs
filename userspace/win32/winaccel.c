/* winaccel.exe — Phase 9.6: keyboard modifiers in Win32 programs.
 * A menu bar from an RT_MENU resource (class lpszMenuName), "&" mnemonics
 * (Alt+letter, then a letter), an accelerator table (LoadAccelerators /
 * TranslateAccelerator: Ctrl+N as a character, Ctrl+Shift+S and F5 as
 * virtual keys, Alt+Q), GetKeyState, Shift+Tab and Alt+letter in a dialog,
 * and Alt+F4. Every input comes from real key presses (QEMU sendkey). */
#include "win32.h"
#include "winaccel.h"

typedef struct { void *hwnd; unsigned message; unsigned long long wParam; long long lParam;
                 DWORD time; long x, y; DWORD priv; } MSG;
typedef long long (WINAPI *WNDPROC)(HANDLE, unsigned, unsigned long long, long long);
typedef struct { unsigned style; WNDPROC proc; int ce, we; HANDLE inst, icon, cursor, bg;
                 const char *menu, *name; } WNDCLASSA;
typedef long long (WINAPI *DLGPROC)(HANDLE, unsigned, unsigned long long, long long);

IMPORT unsigned short WINAPI RegisterClassA(const WNDCLASSA *);
IMPORT HANDLE WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT BOOL WINAPI GetMessageA(MSG *, HANDLE, unsigned, unsigned);
IMPORT BOOL WINAPI TranslateMessage(const MSG *);
IMPORT long long WINAPI DispatchMessageA(const MSG *);
IMPORT long long WINAPI DefWindowProcA(HANDLE, unsigned, unsigned long long, long long);
IMPORT void WINAPI PostQuitMessage(int);
IMPORT BOOL WINAPI DestroyWindow(HANDLE);
IMPORT HANDLE WINAPI GetMenu(HANDLE);
IMPORT HANDLE WINAPI LoadAcceleratorsA(HANDLE, const char *);
IMPORT int WINAPI TranslateAcceleratorA(HANDLE, HANDLE, MSG *);
IMPORT BOOL WINAPI DestroyAcceleratorTable(HANDLE);
IMPORT short WINAPI GetKeyState(int);
IMPORT long long WINAPI DialogBoxParamA(HANDLE, const char *, HANDLE, DLGPROC, long long);
IMPORT BOOL WINAPI EndDialog(HANDLE, long long);
IMPORT unsigned WINAPI GetDlgItemTextA(HANDLE, int, char *, int);
IMPORT unsigned WINAPI IsDlgButtonChecked(HANDLE, int);
IMPORT unsigned long long WINAPI SetTimer(HANDLE, unsigned long long, unsigned, void *);
IMPORT BOOL WINAPI KillTimer(HANDLE, unsigned long long);

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_CLOSE 0x0010
#define WM_KEYDOWN 0x0100
#define WM_CHAR 0x0102
#define WM_COMMAND 0x0111
#define WM_TIMER 0x0113
#define WM_INITMENUPOPUP 0x0117
#define WM_INITDIALOG 0x0110
#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_VISIBLE 0x10000000
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define MAKEINTRESOURCE(i) ((const char *)(unsigned long long)(i))

static char typed[32];
static int ntyped, bad_chars, disabled_runs;

static void say(const char *a, const char *b, long long n)
{
    char line[160] = "winaccel: ";
    int k = 10;
    for (; *a && k < 120; a++) line[k++] = *a;
    for (; b && *b && k < 140; b++) line[k++] = *b;
    if (n >= 0) {
        char d[24];
        int i = 23;
        d[i] = 0;
        do { d[--i] = (char)('0' + n % 10); n /= 10; } while (n);
        for (char *p = d + i; *p; p++) line[k++] = *p;
    }
    line[k++] = '\r'; line[k++] = '\n'; line[k] = 0;
    out(line);
}

static long long WINAPI options_proc(HANDLE h, unsigned msg, unsigned long long wp, long long lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        say("options dialog open", 0, -1);
        return 1;                           /* focus the first tab stop (Name) */
    }
    if (msg == WM_COMMAND && ((wp & 0xFFFF) == IDOK || (wp & 0xFFFF) == IDCANCEL)) {
        char name[32], age[16];
        GetDlgItemTextA(h, IDC_NAME, name, sizeof(name));
        GetDlgItemTextA(h, IDC_AGE, age, sizeof(age));
        say("options: name=", name, -1);
        say("options: age=", age, -1);
        say("options: verbose=", 0, IsDlgButtonChecked(h, IDC_VERBOSE));
        EndDialog(h, (long long)(wp & 0xFFFF));
        return 1;
    }
    return 0;
}

static long long WINAPI proc(HANDLE h, unsigned msg, unsigned long long wp, long long lp)
{
    switch (msg) {
    case WM_CREATE:
        SetTimer(h, 1, 150, 0);
        return 0;
    case WM_TIMER:
        KillTimer(h, 1);
        say("ready, menu from class: ", GetMenu(h) ? "yes" : "no", -1);
        return 0;
    case WM_INITMENUPOPUP:
        say("popup ", 0, (long long)(lp & 0xFFFF));
        return 0;
    case WM_COMMAND: {
        static const char *names[] = { "New", "SaveAs", "Disabled", "Exit", "Refresh", "Options", "AltQ" };
        unsigned id = (unsigned)(wp & 0xFFFF), accel = (unsigned)((wp >> 16) & 0xFFFF);
        if (id < IDM_NEW || id > IDM_ALTQ)
            return 0;
        say(accel ? "accelerator: " : "menu: ", names[id - IDM_NEW], -1);
        if (id == IDM_DISABLED)
            disabled_runs++;
        if (id == IDM_OPTIONS)
            say("options returned ", 0,
                DialogBoxParamA(0, MAKEINTRESOURCE(IDD_OPTIONS), h, options_proc, 0));
        if (id == IDM_EXIT)
            DestroyWindow(h);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == 'K')
            say((GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0)
                    ? "K down, GetKeyState: ctrl yes, shift no, alt no" : "K down, GetKeyState WRONG", 0, -1);
        return 0;
    case WM_CHAR:
        if (wp < 0x20 && wp != 11)          /* Ctrl+K gives 11; the accelerators none */
            bad_chars++;
        else if (wp >= 0x20 && ntyped < 31)
            typed[ntyped++] = (char)wp;
        return 0;
    case WM_CLOSE:
        say("WM_CLOSE (Alt+F4)", 0, -1);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

int main(void)
{
    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(0), 0, 0, (HANDLE)(5 + 1),
                     MAKEINTRESOURCE(IDM_MAIN), "NovaAccelTest" };
    RegisterClassA(&wc);
    HANDLE w = CreateWindowExA(0, "NovaAccelTest", "winaccel", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                               0, 0, 420, 240, 0, 0, 0, 0);
    HANDLE acc = LoadAcceleratorsA(GetModuleHandleA(0), MAKEINTRESOURCE(IDA_MAIN));
    if (!w || !acc) {
        say("setup FAILED", 0, -1);
        return 1;
    }
    MSG m;
    while (GetMessageA(&m, 0, 0, 0)) {
        if (TranslateAcceleratorA(w, acc, &m))
            continue;
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    DestroyAcceleratorTable(acc);
    typed[ntyped] = 0;
    say("typed: ", typed, -1);
    say("stray control characters: ", 0, bad_chars);
    say("grayed command ran: ", 0, disabled_runs);
    say("done", 0, -1);
    return 0;
}
