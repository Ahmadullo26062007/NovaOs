/* winlist.exe — Phase 9.7: LISTBOX, COMBOBOX (drop-down list and
 * drop-down with text), the SCROLLBAR control, a window's own WS_VSCROLL
 * bar, double clicks, and a dialog template with a list box and a combo
 * box. Driven by key presses and mouse clicks (QEMU monitor); every
 * notification is logged so the test can follow. */
#include "win32.h"
#include "winlist.h"

typedef struct { void *hwnd; unsigned message; unsigned long long wParam; long long lParam;
                 DWORD time; long x, y; DWORD priv; } MSG;
typedef long long (WINAPI *WNDPROC)(HANDLE, unsigned, unsigned long long, long long);
typedef struct { unsigned style; WNDPROC proc; int ce, we; HANDLE inst, icon, cursor, bg;
                 const char *menu, *name; } WNDCLASSA;
typedef long long (WINAPI *DLGPROC)(HANDLE, unsigned, unsigned long long, long long);
typedef struct { unsigned cbSize, fMask; int nMin, nMax; unsigned nPage; int nPos, nTrackPos; } SCROLLINFO;

IMPORT unsigned short WINAPI RegisterClassA(const WNDCLASSA *);
IMPORT HANDLE WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT BOOL WINAPI GetMessageA(MSG *, HANDLE, unsigned, unsigned);
IMPORT BOOL WINAPI TranslateMessage(const MSG *);
IMPORT long long WINAPI DispatchMessageA(const MSG *);
IMPORT BOOL WINAPI IsDialogMessageA(HANDLE, MSG *);
IMPORT long long WINAPI DefWindowProcA(HANDLE, unsigned, unsigned long long, long long);
IMPORT void WINAPI PostQuitMessage(int);
IMPORT BOOL WINAPI DestroyWindow(HANDLE);
IMPORT HANDLE WINAPI SetFocus(HANDLE);
IMPORT long long WINAPI SendMessageA(HANDLE, unsigned, unsigned long long, long long);
IMPORT int WINAPI GetWindowTextA(HANDLE, char *, int);
IMPORT int WINAPI SetScrollInfo(HANDLE, int, const SCROLLINFO *, BOOL);
IMPORT int WINAPI SetScrollPos(HANDLE, int, int, BOOL);
IMPORT int WINAPI GetScrollPos(HANDLE, int);
IMPORT unsigned long long WINAPI SetTimer(HANDLE, unsigned long long, unsigned, void *);
IMPORT BOOL WINAPI KillTimer(HANDLE, unsigned long long);
IMPORT long long WINAPI DialogBoxParamA(HANDLE, const char *, HANDLE, DLGPROC, long long);
IMPORT BOOL WINAPI EndDialog(HANDLE, long long);
IMPORT HANDLE WINAPI GetDlgItem(HANDLE, int);
IMPORT long long WINAPI SendDlgItemMessageA(HANDLE, int, unsigned, unsigned long long, long long);

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_KEYDOWN 0x0100
#define WM_COMMAND 0x0111
#define WM_TIMER 0x0113
#define WM_HSCROLL 0x0114
#define WM_VSCROLL 0x0115
#define WM_INITDIALOG 0x0110
#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_VISIBLE 0x10000000
#define WS_CHILD 0x40000000
#define LBS_SORT 0x0002
#define CBS_DROPDOWN 0x0002
#define LB_ADDSTRING 0x0180
#define LB_GETCURSEL 0x0188
#define LB_GETTEXT 0x0189
#define LB_GETCOUNT 0x018B
#define LB_SETCURSEL 0x0186
#define LB_GETTOPINDEX 0x018E
#define LB_FINDSTRINGEXACT 0x01A2
#define LB_SETITEMDATA 0x019A
#define LB_GETITEMDATA 0x0199
#define CB_ADDSTRING 0x0143
#define CB_GETCURSEL 0x0147
#define CB_GETLBTEXT 0x0148
#define CB_GETCOUNT 0x0146
#define CB_SETCURSEL 0x014E
#define CB_GETDROPPEDSTATE 0x0157
#define LBN_SELCHANGE 1
#define LBN_DBLCLK 2
#define CBN_SELCHANGE 1
#define CBN_EDITCHANGE 5
#define CBN_DROPDOWN 7
#define CBN_CLOSEUP 8
#define CBN_SELENDOK 9
#define CBN_SELENDCANCEL 10
#define SB_VERT 1
#define SB_CTL 2
#define SIF_RANGE 1
#define SIF_PAGE 2
#define SIF_POS 4
#define SBS_HORZ 0
#define MAKEINTRESOURCE(i) ((const char *)(unsigned long long)(i))

#define ID_LIST 10
#define ID_COMBO 20
#define ID_EDITCOMBO 21
#define ID_SCROLL 30

static HANDLE list, combo, ecombo, bar;

static void say(const char *a, const char *b, long long n)
{
    char line[160] = "winlist: ";
    int k = 9;
    for (; *a && k < 120; a++) line[k++] = *a;
    for (; b && *b && k < 140; b++) line[k++] = *b;
    if (n != -9999) {
        char d[24];
        int i = 23;
        int neg = n < 0;
        unsigned long long v = neg ? (unsigned long long)-n : (unsigned long long)n;
        d[i] = 0;
        do { d[--i] = (char)('0' + v % 10); v /= 10; } while (v);
        if (neg) d[--i] = '-';
        for (char *p = d + i; *p; p++) line[k++] = *p;
    }
    line[k++] = '\r'; line[k++] = '\n'; line[k] = 0;
    out(line);
}

static void report_list(HANDLE l, const char *what, unsigned get_sel, unsigned get_text)
{
    char text[64] = "";
    long long sel = SendMessageA(l, get_sel, 0, 0);
    if (sel >= 0)
        SendMessageA(l, get_text, (unsigned long long)sel, (long long)text);
    char line[100];
    int k = 0;
    for (const char *p = what; *p; p++) line[k++] = *p;
    for (const char *p = " -> "; *p; p++) line[k++] = *p;
    for (const char *p = text; *p; p++) line[k++] = *p;
    for (const char *p = ", index "; *p; p++) line[k++] = *p;
    line[k] = 0;
    say(line, 0, sel);
}

static void scroll(HANDLE h, int bar_kind, unsigned long long wp, HANDLE ctl)
{
    unsigned code = (unsigned)(wp & 0xFFFF);
    HANDLE target = ctl ? ctl : h;
    int kind = ctl ? SB_CTL : bar_kind;
    int pos = GetScrollPos(target, kind), page = ctl ? 5 : 10, max = ctl ? 50 : 90;
    switch (code) {
    case 0: pos -= 1; break;                 /* SB_LINEUP */
    case 1: pos += 1; break;                 /* SB_LINEDOWN */
    case 2: pos -= page; break;              /* SB_PAGEUP */
    case 3: pos += page; break;              /* SB_PAGEDOWN */
    case 4: pos = (int)((wp >> 16) & 0xFFFF); break;   /* SB_THUMBPOSITION */
    case 5: return;                          /* SB_THUMBTRACK: only on release */
    case 6: pos = 0; break;                  /* SB_TOP */
    case 7: pos = max; break;                /* SB_BOTTOM */
    default: return;                         /* SB_ENDSCROLL */
    }
    static const char *names[] = { "LINEUP", "LINEDOWN", "PAGEUP", "PAGEDOWN", "THUMBPOSITION",
                                   "THUMBTRACK", "TOP", "BOTTOM" };
    SetScrollPos(target, kind, pos, 1);
    say(ctl ? "scroll bar control " : "window scroll bar ", names[code], -9999);
    say(ctl ? "scroll bar control pos " : "window scroll bar pos ", 0, GetScrollPos(target, kind));
}

static long long WINAPI pick_proc(HANDLE h, unsigned msg, unsigned long long wp, long long lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        static const char *colors[] = { "red", "green", "blue", "cyan", "magenta" };
        for (int i = 0; i < 5; i++) {
            SendDlgItemMessageA(h, IDC_DLIST, LB_ADDSTRING, 0, (long long)colors[i]);
            SendDlgItemMessageA(h, IDC_DCOMBO, CB_ADDSTRING, 0, (long long)colors[4 - i]);
        }
        say("pick dialog open", 0, -9999);
        return 1;
    }
    if (msg == WM_COMMAND && (wp & 0xFFFF) == IDOK) {
        report_list(GetDlgItem(h, IDC_DLIST), "pick: list", LB_GETCURSEL, LB_GETTEXT);
        report_list(GetDlgItem(h, IDC_DCOMBO), "pick: combo", CB_GETCURSEL, CB_GETLBTEXT);
        EndDialog(h, 1);
        return 1;
    }
    return 0;
}

static long long WINAPI proc(HANDLE h, unsigned msg, unsigned long long wp, long long lp)
{
    switch (msg) {
    case WM_CREATE: {
        list = CreateWindowExA(0, "LISTBOX", 0,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_SORT,
                               10, 10, 160, 116, h, (HANDLE)ID_LIST, 0, 0);
        static const char *fruit[] = { "plum", "apple", "mango", "kiwi", "banana", "cherry",
                                       "lemon", "orange", "grape", "melon", "peach", "fig" };
        for (int i = 0; i < 12; i++)
            SendMessageA(list, LB_ADDSTRING, 0, (long long)fruit[i]);
        SendMessageA(list, LB_SETITEMDATA, 3, 333);
        combo = CreateWindowExA(0, "COMBOBOX", 0, WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                190, 10, 150, 124, h, (HANDLE)ID_COMBO, 0, 0);
        static const char *sizes[] = { "small", "medium", "large", "huge", "giant" };
        for (int i = 0; i < 5; i++)
            SendMessageA(combo, CB_ADDSTRING, 0, (long long)sizes[i]);
        ecombo = CreateWindowExA(0, "COMBOBOX", 0, WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN,
                                 190, 50, 150, 124, h, (HANDLE)ID_EDITCOMBO, 0, 0);
        SendMessageA(ecombo, CB_ADDSTRING, 0, (long long)"alpha");
        SendMessageA(ecombo, CB_ADDSTRING, 0, (long long)"beta");
        bar = CreateWindowExA(0, "SCROLLBAR", 0, WS_CHILD | WS_VISIBLE | WS_TABSTOP | SBS_HORZ,
                              190, 90, 200, 16, h, (HANDLE)ID_SCROLL, 0, 0);
        SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, 54, 5, 0, 0 };
        SetScrollInfo(bar, SB_CTL, &si, 1);
        SCROLLINFO wsi = { sizeof(wsi), SIF_RANGE | SIF_PAGE | SIF_POS, 0, 99, 10, 0, 0 };
        SetScrollInfo(h, SB_VERT, &wsi, 1);
        SetTimer(h, 1, 150, 0);
        return 0;
    }
    case WM_TIMER: {
        KillTimer(h, 1);
        char first[32] = "", last[32] = "";
        SendMessageA(list, LB_GETTEXT, 0, (long long)first);
        SendMessageA(list, LB_GETTEXT, 11, (long long)last);
        say("sorted list: first ", first, -9999);
        say("sorted list: last ", last, -9999);
        say("item data of index 3: ", 0, SendMessageA(list, LB_GETITEMDATA, 3, 0));
        say("find exact 'melon': ", 0, SendMessageA(list, LB_FINDSTRINGEXACT, (unsigned long long)-1,
                                                    (long long)"melon"));
        SetFocus(list);
        say("ready", 0, -9999);
        return 0;
    }
    case WM_COMMAND: {
        unsigned id = (unsigned)(wp & 0xFFFF), code = (unsigned)(wp >> 16);
        if (id == ID_LIST && code == LBN_SELCHANGE)
            report_list(list, "list selchange", LB_GETCURSEL, LB_GETTEXT);
        if (id == ID_LIST && code == LBN_DBLCLK) {
            report_list(list, "list double click", LB_GETCURSEL, LB_GETTEXT);
            say("dialog returned ", 0, DialogBoxParamA(0, MAKEINTRESOURCE(IDD_PICK), h, pick_proc, 0));
        }
        if (id == ID_COMBO) {
            static const char *codes[] = { 0, "selchange", 0, 0, 0, 0, 0, "dropdown", "closeup",
                                           "selendok", "selendcancel" };
            if (code < 11 && codes[code])
                say("combo ", codes[code], -9999);
            if (code == CBN_SELCHANGE)
                report_list(combo, "combo", CB_GETCURSEL, CB_GETLBTEXT);
        }
        if (id == ID_EDITCOMBO && (code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) {
            char t[64];
            GetWindowTextA(ecombo, t, sizeof(t));
            say(code == CBN_EDITCHANGE ? "edit combo text: " : "edit combo selected: ", t, -9999);
        }
        return 0;
    }
    case WM_VSCROLL:
        scroll(h, SB_VERT, wp, 0);
        return 0;
    case WM_HSCROLL:
        if ((HANDLE)lp == bar)
            scroll(h, SB_CTL, wp, bar);
        return 0;
    case WM_KEYDOWN:
        if (wp == 0x51)                      /* Q (no control has the focus) */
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
    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(0), 0, 0, (HANDLE)(15 + 1), 0, "NovaListTest" };
    RegisterClassA(&wc);
    HANDLE w = CreateWindowExA(0, "NovaListTest", "winlist", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_VSCROLL,
                               0, 0, 496, 339, 0, 0, 0, 0);
    if (!w) {
        say("CreateWindowExA FAILED", 0, -9999);
        return 1;
    }
    MSG m;
    while (GetMessageA(&m, 0, 0, 0)) {
        if (m.message == WM_KEYDOWN && m.wParam == 0x51) {    /* Q quits from anywhere */
            DestroyWindow(w);
            continue;
        }
        if (IsDialogMessageA(w, &m))          /* Tab between the controls */
            continue;
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    say("done", 0, -9999);
    return 0;
}
