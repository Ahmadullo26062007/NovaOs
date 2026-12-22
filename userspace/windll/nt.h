/* NovaOS Windows layer: types shared by ntdll.dll, kernel32.dll and the
 * test DLLs. These DLLs are real PE32+ images (clang, MSVC target,
 * lld-link) loaded by winrun; they have no C runtime.
 *
 * Note the LLP64 model: long is 32-bit here, so 64-bit values use
 * int64_t / uint64_t / ULONG_PTR. */
#ifndef NOVA_NT_H
#define NOVA_NT_H

#include <stddef.h>
#include <stdint.h>

#define WINAPI  __stdcall
#define NTAPI   __stdcall
#define DLLEXPORT __declspec(dllexport)
#define DLLIMPORT __declspec(dllimport)

typedef void *HANDLE, *HMODULE, *PVOID;
typedef unsigned long ULONG, DWORD, *PULONG;
typedef long LONG, NTSTATUS;
typedef int BOOL;
typedef unsigned char BOOLEAN, BYTE;
typedef unsigned short USHORT, WORD;
typedef uint64_t ULONG_PTR, SIZE_T, *PSIZE_T;
typedef int64_t LONG_PTR;
typedef union { struct { ULONG LowPart; LONG HighPart; } u; int64_t QuadPart; } LARGE_INTEGER;
typedef void (WINAPI *FARPROC)(void);

typedef struct {
    union { NTSTATUS Status; PVOID Pointer; } u;
    ULONG_PTR Information;
} IO_STATUS_BLOCK;

typedef struct {
    NTSTATUS ExitStatus;
    PVOID PebBaseAddress;
    ULONG_PTR AffinityMask;
    LONG BasePriority;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
} PROCESS_BASIC_INFORMATION;

#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS               ((NTSTATUS)0x00000000)
#define STATUS_NOT_IMPLEMENTED       ((NTSTATUS)0xC0000002)
#define STATUS_INFO_LENGTH_MISMATCH  ((NTSTATUS)0xC0000004)
#define STATUS_INVALID_HANDLE        ((NTSTATUS)0xC0000008)
#define STATUS_INVALID_PARAMETER     ((NTSTATUS)0xC000000D)
#define STATUS_NO_MEMORY             ((NTSTATUS)0xC0000017)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xC0000018)
#define STATUS_MEMORY_NOT_ALLOCATED  ((NTSTATUS)0xC00000A0)
#define STATUS_INVALID_PAGE_PROTECTION ((NTSTATUS)0xC0000045)
#define STATUS_PROCEDURE_NOT_FOUND   ((NTSTATUS)0xC000007A)
#define STATUS_DLL_NOT_FOUND         ((NTSTATUS)0xC0000135)
#define STATUS_INVALID_IMAGE_FORMAT  ((NTSTATUS)0xC000007B)

#define ERROR_SUCCESS            0
#define ERROR_INVALID_FUNCTION   1
#define ERROR_INVALID_HANDLE     6
#define ERROR_NOT_ENOUGH_MEMORY  8
#define ERROR_INVALID_PARAMETER  87
#define ERROR_MOD_NOT_FOUND      126
#define ERROR_PROC_NOT_FOUND     127
#define ERROR_BAD_EXE_FORMAT     193
#define ERROR_INVALID_ADDRESS    487

#define MEM_COMMIT   0x00001000
#define MEM_RESERVE  0x00002000
#define MEM_DECOMMIT 0x00004000
#define MEM_RELEASE  0x00008000
#define PAGE_NOACCESS          0x01
#define PAGE_READONLY          0x02
#define PAGE_READWRITE         0x04
#define PAGE_EXECUTE           0x10
#define PAGE_EXECUTE_READ      0x20
#define PAGE_EXECUTE_READWRITE 0x40

#define HEAP_NO_SERIALIZE  0x00000001
#define HEAP_GROWABLE      0x00000002
#define HEAP_ZERO_MEMORY   0x00000008
#define HEAP_REALLOC_IN_PLACE_ONLY 0x00000010

#define DLL_PROCESS_DETACH 0
#define DLL_PROCESS_ATTACH 1

#define NtCurrentProcess() ((HANDLE)(LONG_PTR)-1)

/* Console handles (until there is a PEB with ProcessParameters). */
#define NOVA_HANDLE_STDIN  ((HANDLE)(ULONG_PTR)0x1000)
#define NOVA_HANDLE_STDOUT ((HANDLE)(ULONG_PTR)0x1001)
#define NOVA_HANDLE_STDERR ((HANDLE)(ULONG_PTR)0x1002)

/* The PE loader lives in winrun (a NovaOS ELF program). It hands ntdll its
 * entry points once ntdll is mapped; the NovaLdr* exports of ntdll call
 * them. Names are NovaOS-specific on purpose: they take ANSI strings, not
 * the UNICODE_STRING of the real LdrLoadDll. */
struct nova_ldr_ops {
    NTSTATUS (WINAPI *load_dll)(const char *name, HMODULE *module);
    NTSTATUS (WINAPI *get_dll_handle)(const char *name, HMODULE *module);
    NTSTATUS (WINAPI *get_proc)(HMODULE module, const char *name, ULONG ordinal,
                                PVOID *address);
    NTSTATUS (WINAPI *unload_dll)(HMODULE module);
};

#endif
