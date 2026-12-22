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
IMPORT BOOL WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
IMPORT DWORD WINAPI SetFilePointer(HANDLE, long, long *, DWORD);
IMPORT BOOL WINAPI GetFileSizeEx(HANDLE, long long *);
IMPORT BOOL WINAPI DeleteFileA(const char *);
IMPORT BOOL WINAPI CreateDirectoryA(const char *, void *);
IMPORT BOOL WINAPI RemoveDirectoryA(const char *);
IMPORT DWORD WINAPI GetFileAttributesA(const char *);
IMPORT DWORD WINAPI GetFullPathNameA(const char *, DWORD, char *, char **);
IMPORT BOOL WINAPI MoveFileExA(const char *, const char *, DWORD);
IMPORT BOOL WINAPI SetCurrentDirectoryA(const char *);
IMPORT DWORD WINAPI GetCurrentDirectoryA(DWORD, char *);
IMPORT BOOL WINAPI SetEndOfFile(HANDLE);
IMPORT BOOL WINAPI GetFileSizeEx(HANDLE, long long *);
typedef struct {
    DWORD dwFileAttributes;
    DWORD ft[6];
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[260];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA;
IMPORT HANDLE WINAPI FindFirstFileA(const char *, WIN32_FIND_DATAA *);
IMPORT BOOL WINAPI FindNextFileA(HANDLE, WIN32_FIND_DATAA *);
IMPORT BOOL WINAPI FindClose(HANDLE);
#define GENERIC_READ 0x80000000
#define GENERIC_WRITE 0x40000000
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)

/* SEH */
typedef struct { unsigned long long Low; long long High; } M128A_T;
typedef struct __attribute__((aligned(16))) {
    unsigned long long PHome[6];
    DWORD ContextFlags, MxCsr;
    unsigned short Seg[6];
    DWORD EFlags;
    unsigned long long Dr[6];
    unsigned long long Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15;
    unsigned long long Rip;
    unsigned char FltSave[512];
    M128A_T Vec[26];
    unsigned long long Tail[6];
} CONTEXT;
typedef struct EXCEPTION_RECORD {
    DWORD ExceptionCode, ExceptionFlags;
    struct EXCEPTION_RECORD *ExceptionRecord;
    void *ExceptionAddress;
    DWORD NumberParameters;
    unsigned long long ExceptionInformation[15];
} EXCEPTION_RECORD;
typedef struct { EXCEPTION_RECORD *ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS;
typedef long (WINAPI *VECTORED_HANDLER)(EXCEPTION_POINTERS *);
IMPORT void WINAPI RaiseException(DWORD, DWORD, DWORD, const unsigned long long *);
IMPORT void *WINAPI AddVectoredExceptionHandler(DWORD, VECTORED_HANDLER);
IMPORT DWORD WINAPI RemoveVectoredExceptionHandler(void *);
IMPORT VECTORED_HANDLER WINAPI SetUnhandledExceptionFilter(VECTORED_HANDLER);
#define GetExceptionCode _exception_code
#define GetExceptionInformation() ((EXCEPTION_POINTERS *)_exception_info())
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define STATUS_ACCESS_VIOLATION 0xC0000005
#define STATUS_INTEGER_DIVIDE_BY_ZERO 0xC0000094
#define STATUS_BREAKPOINT 0x80000003
#define STATUS_ILLEGAL_INSTRUCTION 0xC000001D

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
