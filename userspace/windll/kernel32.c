/* kernel32.dll for NovaOS — a real PE32+ DLL built on ntdll.dll.
 *
 * Like on Windows, several exports are forwarders into ntdll (see
 * kernel32.def: HeapAlloc -> NTDLL.RtlAllocateHeap, SetLastError ->
 * NTDLL.RtlSetLastWin32Error, ...). The process heap is created in
 * DllMain. */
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
DLLIMPORT HANDLE NTAPI RtlCreateHeap(ULONG, PVOID, SIZE_T, SIZE_T, PVOID, PVOID);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT NTSTATUS NTAPI NovaLdrLoadDll(const char *, HMODULE *);
DLLIMPORT NTSTATUS NTAPI NovaLdrGetDllHandle(const char *, HMODULE *);
DLLIMPORT NTSTATUS NTAPI NovaLdrGetProcedureAddress(HMODULE, const char *, ULONG, PVOID *);
DLLIMPORT NTSTATUS NTAPI NovaLdrUnloadDll(HMODULE);
DLLIMPORT size_t strlen(const char *);

#define STD_INPUT_HANDLE  ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE  ((DWORD)-12)
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)

static HANDLE process_heap;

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
    if (reason == DLL_PROCESS_ATTACH) {
        process_heap = RtlCreateHeap(HEAP_GROWABLE, NULL, 0, 0, NULL, NULL);
        return process_heap != NULL;
    }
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

BOOL WINAPI WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID overlapped)
{
    (void)overlapped;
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

DWORD WINAPI GetCurrentProcessId(void)
{
    PROCESS_BASIC_INFORMATION pbi;
    if (!NT_SUCCESS(NtQueryInformationProcess(NtCurrentProcess(), 0, &pbi, sizeof(pbi), NULL)))
        return 0;
    return (DWORD)pbi.UniqueProcessId;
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

HANDLE WINAPI GetProcessHeap(void) { return process_heap; }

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
