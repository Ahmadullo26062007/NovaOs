/* windlg.exe — Phase 9.4: resources (string table, RCDATA) and a modal
 * dialog from a DIALOG template, operated with the keyboard (Tab, typing,
 * space on the check box, Enter = default button, Esc = Cancel). */
#include "win32.h"
#include "windlg.h"

typedef long long (WINAPI *DLGPROC)(HANDLE, unsigned, unsigned long long, long long);
IMPORT int WINAPI LoadStringA(HANDLE, unsigned, char *, int);
IMPORT int WINAPI LoadStringW(HANDLE, unsigned, unsigned short *, int);
IMPORT void *WINAPI FindResourceA(HANDLE, const char *, const char *);
IMPORT void *WINAPI LoadResource(HANDLE, void *);
IMPORT void *WINAPI LockResource(void *);
IMPORT DWORD WINAPI SizeofResource(HANDLE, void *);
IMPORT long long WINAPI DialogBoxParamA(HANDLE, const char *, HANDLE, DLGPROC, long long);
IMPORT BOOL WINAPI EndDialog(HANDLE, long long);
IMPORT BOOL WINAPI SetDlgItemTextA(HANDLE, int, const char *);
IMPORT unsigned WINAPI GetDlgItemTextA(HANDLE, int, char *, int);
IMPORT unsigned WINAPI GetDlgItemInt(HANDLE, int, BOOL *, BOOL);
IMPORT unsigned WINAPI IsDlgButtonChecked(HANDLE, int);

#define WM_INITDIALOG 0x0110
#define WM_COMMAND 0x0111
#define MAKEINTRESOURCE(i) ((const char *)(unsigned long long)(i))

static int passed, failed;
static void check(int ok, const char *what)
{
    char line[160] = "windlg: ";
    int n = 8;
    const char *p = ok ? "ok: " : "FAILED: ";
    while (*p) line[n++] = *p++;
    while (*what && n < 150) line[n++] = *what++;
    line[n++] = '\r'; line[n++] = '\n'; line[n] = 0;
    out(line);
    if (ok) passed++; else failed++;
}

static int eq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static char name[64];
static unsigned age;
static BOOL age_ok;
static unsigned subscribed;
static long long init_param;

static long long WINAPI dlg_proc(HANDLE h, unsigned msg, unsigned long long wp, long long lp)
{
    switch (msg) {
    case WM_INITDIALOG:
        init_param = lp;
        SetDlgItemTextA(h, IDC_NAME, "nova");
        out("windlg: dialog init\r\n");
        return 1;                           /* focus the first control */
    case WM_COMMAND:
        if ((wp & 0xFFFF) == IDOK) {
            GetDlgItemTextA(h, IDC_NAME, name, sizeof(name));
            age = GetDlgItemInt(h, IDC_AGE, &age_ok, 0);
            subscribed = IsDlgButtonChecked(h, IDC_SUBSCRIBE);
            EndDialog(h, 77);
            return 1;
        }
        if ((wp & 0xFFFF) == IDCANCEL) {
            EndDialog(h, IDCANCEL);
            return 1;
        }
        return 0;
    }
    return 0;
}

int main(void)
{
    char s[64];
    check(LoadStringA(0, 1, s, sizeof(s)) == 25 && eq(s, "Hello from a string table"), "LoadStringA(1)");
    check(LoadStringA(0, 17, s, sizeof(s)) == 16 && eq(s, "String seventeen"), "LoadStringA(17), second block");
    check(LoadStringA(0, 5, s, sizeof(s)) == 0, "missing string -> 0");
    const unsigned short *ptr = 0;
    check(LoadStringW(0, 1, (unsigned short *)&ptr, 0) == 25 && ptr && ptr[0] == 'H', "LoadStringW pointer form");
    void *r = FindResourceA(0, MAKEINTRESOURCE(IDR_DATA), MAKEINTRESOURCE(10));   /* RT_RCDATA */
    const char *data = r ? LockResource(LoadResource(0, r)) : 0;
    check(r && data && SizeofResource(0, r) == 19 && eq(data, "raw resource bytes"),
          "FindResource/LoadResource/SizeofResource (RCDATA)");
    check(!FindResourceA(0, MAKEINTRESOURCE(999), MAKEINTRESOURCE(10)) && GetLastError() == 1814,
          "missing resource -> ERROR_RESOURCE_NAME_NOT_FOUND");

    out("windlg: opening dialog 1\r\n");
    long long rc = DialogBoxParamA(0, MAKEINTRESOURCE(IDD_MAIN), 0, dlg_proc, 42);
    check(rc == 77, "DialogBoxParamA returned EndDialog's value");
    check(init_param == 42, "WM_INITDIALOG lParam");
    check(eq(name, "novaos"), "name field (typed after SetDlgItemText)");
    check(age_ok && age == 33, "GetDlgItemInt = 33");
    check(subscribed == 1, "check box toggled with space");

    out("windlg: opening dialog 2\r\n");
    rc = DialogBoxParamA(0, MAKEINTRESOURCE(IDD_MAIN), 0, dlg_proc, 0);
    check(rc == IDCANCEL, "Esc -> IDCANCEL");

    out("windlg: ");
    out_num((unsigned)passed);
    out(" checks passed, ");
    out_num((unsigned)failed);
    out(" failed\r\n");
    out("windlg: done\r\n");
    return failed ? 1 : 0;
}
