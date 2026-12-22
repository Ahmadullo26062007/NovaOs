/* mggui.exe — Phase 9.5: a GUI program in the usual Win32 style, built with
 * mingw-w64 GCC (-mwindows: GUI subsystem, WinMain via mingw's start-up
 * code), using <windows.h> as on Windows. Nothing here knows about NovaOS.
 *
 * Space presses the focused "Count" button, F10 + Enter picks File > Exit.
 * The log lines (stdout) are only there for the automated test. */
#include <windows.h>
#include <stdio.h>

#define IDC_COUNT 101
#define IDC_EDIT  102
#define IDM_EXIT  201
#define IDM_ABOUT 202
#define IDT_READY 1

static HWND count_button, edit;
static int clicks;
static HBRUSH teal;

static void say(const char *fmt, int v)
{
    printf(fmt, v);
    fflush(stdout);
}

static HMENU build_menu(void)
{
    HMENU bar = CreateMenu(), file = CreatePopupMenu(), help = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, IDM_EXIT, "E&xit");
    AppendMenuA(help, MF_STRING, IDM_ABOUT, "&About");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)help, "&Help");
    return bar;
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        HINSTANCE inst = ((CREATESTRUCTA *)lp)->hInstance;
        count_button = CreateWindowExA(0, "BUTTON", "Count", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                       20, 130, 100, 28, hwnd, (HMENU)IDC_COUNT, inst, NULL);
        edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "clicks: 0",
                               WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 140, 130, 160, 24, hwnd,
                               (HMENU)IDC_EDIT, inst, NULL);
        SetTimer(hwnd, IDT_READY, 100, NULL);
        return 0;
    }
    case WM_TIMER:
        if (wp == IDT_READY) {
            KillTimer(hwnd, IDT_READY);
            say("mggui: ready (%d)\n", IsWindowVisible(hwnd));
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_COUNT: {
            char text[32];
            snprintf(text, sizeof(text), "clicks: %d", ++clicks);
            SetWindowTextA(edit, text);
            GetWindowTextA(edit, text, sizeof(text));
            printf("mggui: button -> edit says \"%s\"\n", text);
            fflush(stdout);
            return 0;
        }
        case IDM_ABOUT:
            MessageBoxA(hwnd, "Built with mingw-w64", "About", MB_OK);
            return 0;
        case IDM_EXIT:
            say("mggui: File > Exit (%d clicks)\n", clicks);
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT band = { 10, 10, 330, 110 };
        FillRect(dc, &band, teal);
        HPEN pen = CreatePen(PS_SOLID, 3, RGB(250, 200, 30));
        HGDIOBJ old_pen = SelectObject(dc, pen);
        HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, 230, 20, 320, 100);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(pen);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        const char *line = "Hello from mingw-w64!";
        TextOutA(dc, 24, 50, line, lstrlenA(line));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(clicks);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev; (void)cmdline;
    /* mingw's printf emits characters one by one: buffer them, so each log
     * line reaches the console in one write (fflush after every line). */
    setvbuf(stdout, NULL, _IOFBF, 1024);
    teal = CreateSolidBrush(RGB(16, 128, 128));
    WNDCLASSEXA wc = { 0 };
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "MgGuiWindow";
    if (!RegisterClassExA(&wc))
        return 1;
    HWND hwnd = CreateWindowExA(0, "MgGuiWindow", "mingw-w64 GUI", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 360, 230, NULL, build_menu(), inst,
                                NULL);
    if (!hwnd)
        return 2;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    SetFocus(count_button);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    DeleteObject(teal);
    say("mggui: message loop ended, exit code %d\n", (int)msg.wParam);
    return (int)msg.wParam;
}
