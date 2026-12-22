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
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_RELEASE 0x8000
#define PAGE_READWRITE 0x04
#define INFINITE 0xFFFFFFFF
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 0x102
#define STILL_ACTIVE 259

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
IMPORT void *WINAPI HeapReAlloc(HANDLE, DWORD, void *, SIZE_T);
IMPORT SIZE_T WINAPI HeapSize(HANDLE, DWORD, const void *);
IMPORT DWORD WINAPI GetLastError(void);
IMPORT void WINAPI SetLastError(DWORD);
IMPORT HANDLE WINAPI LoadLibraryA(const char *);
IMPORT HANDLE WINAPI GetModuleHandleA(const char *);
IMPORT void *WINAPI GetProcAddress(HANDLE, const char *);
IMPORT BOOL WINAPI FreeLibrary(HANDLE);
IMPORT void *WINAPI VirtualAlloc(void *, SIZE_T, DWORD, DWORD);
IMPORT BOOL WINAPI VirtualFree(void *, SIZE_T, DWORD);
typedef DWORD (WINAPI *THREAD_START)(void *);
IMPORT HANDLE WINAPI CreateThread(void *, SIZE_T, THREAD_START, void *, DWORD, DWORD *);
IMPORT DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
IMPORT BOOL WINAPI GetExitCodeThread(HANDLE, DWORD *);
IMPORT BOOL WINAPI CloseHandle(HANDLE);
IMPORT DWORD WINAPI GetCurrentThreadId(void);
IMPORT void WINAPI ExitThread(DWORD);
IMPORT DWORD WINAPI TlsAlloc(void);
IMPORT BOOL WINAPI TlsFree(DWORD);
IMPORT void *WINAPI TlsGetValue(DWORD);
IMPORT BOOL WINAPI TlsSetValue(DWORD, void *);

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
