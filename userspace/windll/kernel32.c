/* kernel32.dll for NovaOS — a real PE32+ DLL built on ntdll.dll.
 *
 * Like on Windows, several exports are forwarders into ntdll (see
 * kernel32.def: HeapAlloc -> NTDLL.RtlAllocateHeap, SetLastError ->
 * NTDLL.RtlSetLastWin32Error, ...). Process and thread state (heap, ids,
 * last error, TLS slots) is read from the PEB/TEB through gs:, as on
 * Windows. */
#include "nt.h"

DLLIMPORT ULONG NTAPI RtlGetLastWin32Error(void);
DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
DLLIMPORT ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);
DLLIMPORT NTSTATUS NTAPI NtTerminateProcess(HANDLE, NTSTATUS);
DLLIMPORT NTSTATUS NTAPI NtQueryInformationProcess(HANDLE, ULONG, PVOID, ULONG, PULONG);
DLLIMPORT NTSTATUS NTAPI NtDelayExecution(BOOLEAN, LARGE_INTEGER *);
DLLIMPORT ULONG NTAPI NtGetTickCount(void);
DLLIMPORT NTSTATUS NTAPI NtQueryPerformanceCounter(LARGE_INTEGER *, LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *,
                                     const void *, ULONG, LARGE_INTEGER *, PULONG);
DLLIMPORT NTSTATUS NTAPI NtAllocateVirtualMemory(HANDLE, PVOID *, ULONG_PTR, PSIZE_T, ULONG, ULONG);
DLLIMPORT NTSTATUS NTAPI NtFreeVirtualMemory(HANDLE, PVOID *, PSIZE_T, ULONG);
DLLIMPORT NTSTATUS NTAPI RtlCreateUserThread(HANDLE, PVOID, BOOLEAN, ULONG, SIZE_T, SIZE_T,
                                             PVOID, PVOID, HANDLE *, CLIENT_ID *);
DLLIMPORT void NTAPI RtlExitUserThread(NTSTATUS);
DLLIMPORT NTSTATUS NTAPI NtWaitForSingleObject(HANDLE, BOOLEAN, LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI NtClose(HANDLE);
DLLIMPORT NTSTATUS NTAPI NtQueryInformationThread(HANDLE, ULONG, PVOID, ULONG, PULONG);
DLLIMPORT NTSTATUS NTAPI NovaTlsAlloc(ULONG *);
DLLIMPORT void NTAPI RtlRaiseException(EXCEPTION_RECORD *);
DLLIMPORT void NTAPI RtlSetUnhandledExceptionFilter(PTOP_LEVEL_EXCEPTION_FILTER);
DLLIMPORT NTSTATUS NTAPI NovaTlsFree(ULONG);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT NTSTATUS NTAPI NovaLdrLoadDll(const char *, HMODULE *);
DLLIMPORT NTSTATUS NTAPI NovaLdrGetDllHandle(const char *, HMODULE *);
DLLIMPORT NTSTATUS NTAPI NovaLdrGetProcedureAddress(HMODULE, const char *, ULONG, PVOID *);
DLLIMPORT NTSTATUS NTAPI NovaLdrUnloadDll(HMODULE);
DLLIMPORT size_t strlen(const char *);
DLLIMPORT void *memset(void *, int, size_t);

#define STD_INPUT_HANDLE  ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE  ((DWORD)-12)
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)

/* Sets the last error from an NTSTATUS and returns whether it succeeded. */
static BOOL status_ok(NTSTATUS s)
{
    if (NT_SUCCESS(s))
        return 1;
    RtlSetLastWin32Error(RtlNtStatusToDosError(s));
    return 0;
}

BOOL WINAPI DllMain(HMODULE self, DWORD reason, PVOID reserved)
{
    (void)self; (void)reserved;
    /* The process heap must exist (ntdll creates it in NovaProcessInit). */
    if (reason == DLL_PROCESS_ATTACH)
        return nova_teb()->ProcessEnvironmentBlock->ProcessHeap != NULL;
    return 1;
}

/* ------------------------------------------------------------ console, process */

HANDLE WINAPI GetStdHandle(DWORD which)
{
    switch (which) {
    case STD_INPUT_HANDLE:  return NOVA_HANDLE_STDIN;
    case STD_OUTPUT_HANDLE: return NOVA_HANDLE_STDOUT;
    case STD_ERROR_HANDLE:  return NOVA_HANDLE_STDERR;
    default:
        RtlSetLastWin32Error(ERROR_INVALID_HANDLE);
        return INVALID_HANDLE_VALUE;
    }
}

BOOL nova_write_overlapped(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID overlapped);

BOOL WINAPI WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID overlapped)
{
    if (overlapped)
        return nova_write_overlapped(h, buf, n, written, overlapped);   /* kernel32_file.c */
    IO_STATUS_BLOCK io = { 0 };
    NTSTATUS s = NtWriteFile(h, NULL, NULL, NULL, &io, buf, n, NULL, NULL);
    if (written)
        *written = (DWORD)io.Information;
    return status_ok(s);
}

BOOL WINAPI WriteConsoleA(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID reserved)
{
    return WriteFile(h, buf, n, written, reserved);
}

void WINAPI ExitProcess(unsigned code)
{
    NtTerminateProcess(NtCurrentProcess(), (NTSTATUS)code);
    for (;;)
        ;
}

DWORD WINAPI GetCurrentProcessId(void) { return (DWORD)(ULONG_PTR)nova_teb()->ClientId.UniqueProcess; }
DWORD WINAPI GetCurrentThreadId(void) { return (DWORD)(ULONG_PTR)nova_teb()->ClientId.UniqueThread; }
HANDLE WINAPI GetCurrentProcess(void) { return NtCurrentProcess(); }
HANDLE WINAPI GetCurrentThread(void) { return NtCurrentThread(); }

/* ------------------------------------------------------------ threads */

#define WAIT_OBJECT_0 0x00000000
#define WAIT_TIMEOUT  0x00000102
#define WAIT_FAILED   0xFFFFFFFF
#define INFINITE      0xFFFFFFFF
#define CREATE_SUSPENDED 0x4
#define TLS_OUT_OF_INDEXES 0xFFFFFFFF

typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(PVOID);

HANDLE WINAPI CreateThread(PVOID sa, SIZE_T stack, LPTHREAD_START_ROUTINE start, PVOID param,
                           DWORD flags, DWORD *tid)
{
    (void)sa;
    HANDLE h = NULL;
    CLIENT_ID cid;
    /* DWORD (WINAPI *)(PVOID) and NTSTATUS (NTAPI *)(PVOID) are the same
     * call on x64: one pointer argument in rcx, a 32-bit result in eax. */
    NTSTATUS s = RtlCreateUserThread(NtCurrentProcess(), NULL, (flags & CREATE_SUSPENDED) != 0,
                                     0, stack, 0, (PVOID)start, param, &h, &cid);
    if (!status_ok(s))
        return NULL;
    if (tid)
        *tid = (DWORD)(ULONG_PTR)cid.UniqueThread;
    return h;
}

void WINAPI ExitThread(DWORD code) { RtlExitUserThread((NTSTATUS)code); }

DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(int64_t)ms * 10000;
    NTSTATUS s = NtWaitForSingleObject(h, 0, ms == INFINITE ? NULL : &t);
    if (s == STATUS_TIMEOUT)
        return WAIT_TIMEOUT;
    return status_ok(s) ? WAIT_OBJECT_0 : WAIT_FAILED;
}

BOOL WINAPI GetExitCodeThread(HANDLE h, DWORD *code)
{
    THREAD_BASIC_INFORMATION tbi;
    if (!status_ok(NtQueryInformationThread(h, 0, &tbi, sizeof(tbi), NULL)))
        return 0;
    *code = (DWORD)tbi.ExitStatus;                   /* STILL_ACTIVE = 259 */
    return 1;
}

BOOL WINAPI CloseHandle(HANDLE h) { return status_ok(NtClose(h)); }

/* ------------------------------------------------------------ TLS slots */

DWORD WINAPI TlsAlloc(void)
{
    ULONG i;
    return status_ok(NovaTlsAlloc(&i)) ? i : TLS_OUT_OF_INDEXES;
}

BOOL WINAPI TlsFree(DWORD i) { return status_ok(NovaTlsFree(i)); }

PVOID WINAPI TlsGetValue(DWORD i)
{
    if (i >= NOVA_TLS_SLOTS) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    RtlSetLastWin32Error(ERROR_SUCCESS);             /* NULL can be a real value */
    return nova_teb()->TlsSlots[i];
}

BOOL WINAPI TlsSetValue(DWORD i, PVOID v)
{
    if (i >= NOVA_TLS_SLOTS) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    nova_teb()->TlsSlots[i] = v;
    return 1;
}

/* ------------------------------------------------------------ time */

DWORD WINAPI GetTickCount(void) { return NtGetTickCount(); }

uint64_t WINAPI GetTickCount64(void)
{
    LARGE_INTEGER c, f;
    NtQueryPerformanceCounter(&c, &f);
    return (uint64_t)c.QuadPart * 1000 / (uint64_t)f.QuadPart;
}

void WINAPI Sleep(DWORD ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(int64_t)ms * 10000;
    NtDelayExecution(0, &t);
}

BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *c) { return status_ok(NtQueryPerformanceCounter(c, NULL)); }

BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *f)
{
    LARGE_INTEGER c;
    return status_ok(NtQueryPerformanceCounter(&c, f));
}

/* ------------------------------------------------------------ memory */

HANDLE WINAPI GetProcessHeap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }

BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, PVOID p)
{
    if (RtlFreeHeap(heap, flags, p))
        return 1;
    RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
    return 0;
}

PVOID WINAPI VirtualAlloc(PVOID addr, SIZE_T size, DWORD type, DWORD protect)
{
    PVOID base = addr;
    SIZE_T len = size;
    if (!status_ok(NtAllocateVirtualMemory(NtCurrentProcess(), &base, 0, &len, type, protect)))
        return NULL;
    return base;
}

BOOL WINAPI VirtualFree(PVOID addr, SIZE_T size, DWORD type)
{
    PVOID base = addr;
    SIZE_T len = size;
    return status_ok(NtFreeVirtualMemory(NtCurrentProcess(), &base, &len, type));
}

/* ------------------------------------------------------------ strings */

int WINAPI lstrlenA(const char *s) { return s ? (int)strlen(s) : 0; }

/* ------------------------------------------------------------ modules */

HMODULE WINAPI LoadLibraryA(const char *name)
{
    HMODULE m = NULL;
    if (!name) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return status_ok(NovaLdrLoadDll(name, &m)) ? m : NULL;
}

/* name == NULL: the executable. */
HMODULE WINAPI GetModuleHandleA(const char *name)
{
    HMODULE m = NULL;
    return status_ok(NovaLdrGetDllHandle(name, &m)) ? m : NULL;
}

/* A "name" below 0x10000 is an ordinal (MAKEINTRESOURCE). */
FARPROC WINAPI GetProcAddress(HMODULE module, const char *name)
{
    PVOID addr = NULL;
    ULONG_PTR v = (ULONG_PTR)name;
    NTSTATUS s = v < 0x10000 ? NovaLdrGetProcedureAddress(module, NULL, (ULONG)v, &addr)
                             : NovaLdrGetProcedureAddress(module, name, 0, &addr);
    return status_ok(s) ? (FARPROC)addr : NULL;
}

BOOL WINAPI FreeLibrary(HMODULE module) { return status_ok(NovaLdrUnloadDll(module)); }

/* ------------------------------------------------------------ exceptions */

void WINAPI RaiseException(DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR *args)
{
    EXCEPTION_RECORD rec;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = code;
    rec.ExceptionFlags = flags & EXCEPTION_NONCONTINUABLE;
    rec.ExceptionAddress = __builtin_return_address(0);
    if (nargs > EXCEPTION_MAXIMUM_PARAMETERS)
        nargs = EXCEPTION_MAXIMUM_PARAMETERS;
    rec.NumberParameters = args ? nargs : 0;
    for (DWORD i = 0; args && i < nargs; i++)
        rec.ExceptionInformation[i] = args[i];
    RtlRaiseException(&rec);
}

static PTOP_LEVEL_EXCEPTION_FILTER top_filter;

PTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(PTOP_LEVEL_EXCEPTION_FILTER f)
{
    PTOP_LEVEL_EXCEPTION_FILTER old = top_filter;
    top_filter = f;
    RtlSetUnhandledExceptionFilter(f);
    return old;
}
