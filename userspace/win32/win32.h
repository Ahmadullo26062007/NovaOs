/* Minimal Win32 declarations for the NovaOS PE test programs (no SDK). */
#ifndef NOVA_WIN32_TEST_H
#define NOVA_WIN32_TEST_H

typedef void *HANDLE;
typedef unsigned long DWORD;          /* 32-bit on Windows (LLP64) */
typedef int BOOL;
typedef unsigned long long SIZE_T;

#define WINAPI __stdcall
#define IMPORT __declspec(dllimport)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define HEAP_ZERO_MEMORY 0x8
#define MB_OK 0

IMPORT HANDLE WINAPI GetStdHandle(DWORD);
IMPORT BOOL WINAPI WriteConsoleA(HANDLE, const void *, DWORD, DWORD *, void *);
IMPORT BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMPORT void WINAPI ExitProcess(unsigned);
IMPORT DWORD WINAPI GetTickCount(void);
IMPORT void WINAPI Sleep(DWORD);
IMPORT DWORD WINAPI GetCurrentProcessId(void);
IMPORT HANDLE WINAPI GetProcessHeap(void);
IMPORT void *WINAPI HeapAlloc(HANDLE, DWORD, SIZE_T);
IMPORT BOOL WINAPI HeapFree(HANDLE, DWORD, void *);
IMPORT int WINAPI lstrlenA(const char *);
IMPORT int WINAPI MessageBoxA(HANDLE, const char *, const char *, unsigned);
IMPORT HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);

/* Tiny helpers (no C runtime). */
static void out(const char *s)
{
    DWORD n;
    WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &n, 0);
}

static void out_num(unsigned long long v)
{
    char buf[24];
    int i = 23;
    buf[i] = 0;
    do {
        buf[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    out(buf + i);
}

#endif
