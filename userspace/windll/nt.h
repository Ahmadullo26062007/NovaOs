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

#define STATUS_TIMEOUT  ((NTSTATUS)0x00000102)
#define STATUS_PENDING  ((NTSTATUS)0x00000103)    /* = STILL_ACTIVE (259) */
#define STATUS_NO_MORE_ENTRIES ((NTSTATUS)0x8000001A)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define DLL_THREAD_ATTACH  2
#define DLL_THREAD_DETACH  3
#define NtCurrentThread() ((HANDLE)(LONG_PTR)-2)
#define NOVA_TLS_SLOTS 64

typedef struct { HANDLE UniqueProcess, UniqueThread; } CLIENT_ID;

typedef struct _NT_TIB {
    PVOID ExceptionList, StackBase, StackLimit, SubSystemTib, FiberData, ArbitraryUserPointer;
    struct _NT_TIB *Self;
} NT_TIB;

/* Only the fields NovaOS fills are named; the offsets are those of x64
 * Windows, because compiled code reads them directly through gs:. */
typedef struct _PEB {
    BYTE InheritedAddressSpace, ReadImageFileExecOptions, BeingDebugged, BitField;
    BYTE pad0[4];
    HANDLE Mutant;                      /* 0x08 */
    PVOID ImageBaseAddress;             /* 0x10 */
    PVOID Ldr;                          /* 0x18 */
    PVOID ProcessParameters;            /* 0x20 */
    PVOID SubSystemData;                /* 0x28 */
    HANDLE ProcessHeap;                 /* 0x30 */
    BYTE pad1[0x400 - 0x38];
} PEB;

struct nova_thread;

typedef struct _TEB {
    NT_TIB Tib;                         /* 0x000, Self at 0x30 */
    PVOID EnvironmentPointer;           /* 0x038 */
    CLIENT_ID ClientId;                 /* 0x040 */
    PVOID ActiveRpcHandle;              /* 0x050 */
    PVOID ThreadLocalStoragePointer;    /* 0x058: implicit TLS blocks */
    PEB *ProcessEnvironmentBlock;       /* 0x060 */
    ULONG LastErrorValue;               /* 0x068 */
    BYTE pad0[0x1480 - 0x6C];
    PVOID TlsSlots[NOVA_TLS_SLOTS];     /* 0x1480: TlsGetValue/TlsSetValue */
    BYTE pad1[0x1780 - 0x1680];
    PVOID TlsExpansionSlots;            /* 0x1780 */
    BYTE pad2[0x1F00 - 0x1788];
    /* NovaOS private (beyond the Windows-defined part). */
    struct nova_thread *NovaThread;     /* 0x1F00: NULL on the main thread */
    struct _TEB *NovaNextTeb;           /* 0x1F08: list of all TEBs */
    BYTE pad3[0x2000 - 0x1F10];
} TEB;

_Static_assert(__builtin_offsetof(TEB, Tib.Self) == 0x30, "TEB.Self");
_Static_assert(__builtin_offsetof(TEB, ClientId) == 0x40, "TEB.ClientId");
_Static_assert(__builtin_offsetof(TEB, ThreadLocalStoragePointer) == 0x58, "TEB.TLS");
_Static_assert(__builtin_offsetof(TEB, ProcessEnvironmentBlock) == 0x60, "TEB.PEB");
_Static_assert(__builtin_offsetof(TEB, LastErrorValue) == 0x68, "TEB.LastError");
_Static_assert(__builtin_offsetof(TEB, TlsSlots) == 0x1480, "TEB.TlsSlots");
_Static_assert(__builtin_offsetof(PEB, ProcessHeap) == 0x30, "PEB.ProcessHeap");
_Static_assert(sizeof(TEB) == 0x2000, "TEB size");

static inline TEB *nova_teb(void)
{
    TEB *t;
    __asm__ volatile("mov %%gs:0x30, %0" : "=r"(t));
    return t;
}

typedef struct {
    NTSTATUS ExitStatus;
    PVOID TebBaseAddress;
    CLIENT_ID ClientId;
    ULONG_PTR AffinityMask;
    LONG Priority, BasePriority;
} THREAD_BASIC_INFORMATION;

typedef struct {
    uint64_t StartAddressOfRawData, EndAddressOfRawData, AddressOfIndex, AddressOfCallBacks;
    ULONG SizeOfZeroFill, Characteristics;
} IMAGE_TLS_DIRECTORY64;

typedef void (WINAPI *PIMAGE_TLS_CALLBACK)(PVOID base, ULONG reason, PVOID reserved);
typedef BOOL (WINAPI *DLL_MAIN)(PVOID base, ULONG reason, PVOID reserved);

/* The PE loader lives in winrun (a NovaOS ELF program). It hands ntdll its
 * entry points once ntdll is mapped; the NovaLdr* exports of ntdll call
 * them. Names are NovaOS-specific on purpose: they take ANSI strings, not
 * the UNICODE_STRING of the real LdrLoadDll.
 *
 * NovaProcessInit(ops, exe_base) is called once, right after ntdll is
 * mapped: it creates the PEB, the process heap and the main thread's TEB
 * (GS base). NovaLdrRegisterModule(base, dll_main, tls_dir) is called for
 * every image before its DllMain: it sets up implicit TLS and remembers
 * the image for DLL_THREAD_ATTACH / DETACH. */
struct nova_ldr_ops {
    NTSTATUS (WINAPI *load_dll)(const char *name, HMODULE *module);
    NTSTATUS (WINAPI *get_dll_handle)(const char *name, HMODULE *module);
    NTSTATUS (WINAPI *get_proc)(HMODULE module, const char *name, ULONG ordinal,
                                PVOID *address);
    NTSTATUS (WINAPI *unload_dll)(HMODULE module);
};

#endif
