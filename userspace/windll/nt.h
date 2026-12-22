/* NovaOS Windows layer: types shared by ntdll.dll, kernel32.dll and the
 * test DLLs. These DLLs are real PE32+ images (clang, MSVC target,
 * lld-link) loaded by winrun; they have no C runtime.
 *
 * Note the LLP64 model: long is 32-bit here, so 64-bit values use
 * int64_t / uint64_t / ULONG_PTR. */
#ifndef NOVA_NT_H
#define NOVA_NT_H

#include <stdbool.h>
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
#define STATUS_INVALID_ADDRESS       ((NTSTATUS)0xC0000141)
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
#define PAGE_WRITECOPY         0x08
#define PAGE_EXECUTE_WRITECOPY 0x80
#define MEM_FREE     0x00010000
#define MEM_PRIVATE  0x00020000
#define MEM_IMAGE    0x01000000

typedef struct {
    PVOID BaseAddress, AllocationBase;
    DWORD AllocationProtect;
    WORD PartitionId;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
} MEMORY_BASIC_INFORMATION;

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

typedef struct { USHORT Length, MaximumLength; uint16_t *Buffer; } UNICODE_STRING;

/* The parts of RTL_USER_PROCESS_PARAMETERS that NovaOS fills. */
typedef struct {
    BYTE pad0[0x38];
    UNICODE_STRING CurrentDirectory;    /* 0x38 (DosPath) */
    BYTE pad1[0x60 - 0x48];
    UNICODE_STRING ImagePathName;       /* 0x60 */
    UNICODE_STRING CommandLine;         /* 0x70 */
    uint16_t *Environment;              /* 0x80 */
} RTL_USER_PROCESS_PARAMETERS;
_Static_assert(__builtin_offsetof(RTL_USER_PROCESS_PARAMETERS, CommandLine) == 0x70, "params");

/* Only the fields NovaOS fills are named; the offsets are those of x64
 * Windows, because compiled code reads them directly through gs:. */
typedef struct _PEB {
    BYTE InheritedAddressSpace, ReadImageFileExecOptions, BeingDebugged, BitField;
    BYTE pad0[4];
    HANDLE Mutant;                      /* 0x08 */
    PVOID ImageBaseAddress;             /* 0x10 */
    PVOID Ldr;                          /* 0x18 */
    RTL_USER_PROCESS_PARAMETERS *ProcessParameters; /* 0x20 */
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

/* ------------------------------------------------------------ exceptions (SEH) */

typedef struct { uint64_t Low; int64_t High; } M128A;

typedef struct __attribute__((aligned(16))) _CONTEXT {
    uint64_t P1Home, P2Home, P3Home, P4Home, P5Home, P6Home;
    ULONG ContextFlags, MxCsr;
    USHORT SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
    ULONG EFlags;
    uint64_t Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    uint64_t Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi;  /* unwind register order */
    uint64_t R8, R9, R10, R11, R12, R13, R14, R15;
    uint64_t Rip;
    BYTE FltSave[512];                  /* FXSAVE image; Xmm0 at +0xA0 */
    M128A VectorRegister[26];
    uint64_t VectorControl, DebugControl, LastBranchToRip, LastBranchFromRip,
             LastExceptionToRip, LastExceptionFromRip;
} CONTEXT;
_Static_assert(__builtin_offsetof(CONTEXT, Rax) == 0x78, "CONTEXT.Rax");
_Static_assert(__builtin_offsetof(CONTEXT, Rip) == 0xF8, "CONTEXT.Rip");
_Static_assert(__builtin_offsetof(CONTEXT, FltSave) == 0x100, "CONTEXT.FltSave");
_Static_assert(sizeof(CONTEXT) == 0x4D0, "CONTEXT size");

#define EXCEPTION_MAXIMUM_PARAMETERS 15
typedef struct _EXCEPTION_RECORD {
    ULONG ExceptionCode, ExceptionFlags;
    struct _EXCEPTION_RECORD *ExceptionRecord;
    PVOID ExceptionAddress;
    ULONG NumberParameters;
    ULONG_PTR ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
} EXCEPTION_RECORD;

typedef struct { EXCEPTION_RECORD *ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS;

typedef struct { ULONG BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION;

typedef enum {
    ExceptionContinueExecution, ExceptionContinueSearch, ExceptionNestedException,
    ExceptionCollidedUnwind
} EXCEPTION_DISPOSITION;

struct _DISPATCHER_CONTEXT;
typedef EXCEPTION_DISPOSITION (NTAPI *PEXCEPTION_ROUTINE)(EXCEPTION_RECORD *, PVOID frame,
                                                          CONTEXT *, struct _DISPATCHER_CONTEXT *);
typedef struct _DISPATCHER_CONTEXT {
    uint64_t ControlPc, ImageBase;
    RUNTIME_FUNCTION *FunctionEntry;
    uint64_t EstablisherFrame, TargetIp;
    CONTEXT *ContextRecord;
    PEXCEPTION_ROUTINE LanguageHandler;
    PVOID HandlerData;
    PVOID HistoryTable;
    ULONG ScopeIndex, Fill0;
} DISPATCHER_CONTEXT;

typedef LONG (NTAPI *PVECTORED_EXCEPTION_HANDLER)(EXCEPTION_POINTERS *);
typedef LONG (NTAPI *PTOP_LEVEL_EXCEPTION_FILTER)(EXCEPTION_POINTERS *);

#define EXCEPTION_NONCONTINUABLE 0x01
#define EXCEPTION_UNWINDING      0x02
#define EXCEPTION_EXIT_UNWIND    0x04
#define EXCEPTION_TARGET_UNWIND  0x20
#define EXCEPTION_EXECUTE_HANDLER     1
#define EXCEPTION_CONTINUE_SEARCH     0
#define EXCEPTION_CONTINUE_EXECUTION  (-1)
#define UNW_FLAG_NHANDLER  0
#define UNW_FLAG_EHANDLER  1
#define UNW_FLAG_UHANDLER  2
#define UNW_FLAG_CHAININFO 4

#define STATUS_BREAKPOINT              ((NTSTATUS)0x80000003)
#define STATUS_SINGLE_STEP             ((NTSTATUS)0x80000004)
#define STATUS_DATATYPE_MISALIGNMENT   ((NTSTATUS)0x80000002)
#define STATUS_ACCESS_VIOLATION        ((NTSTATUS)0xC0000005)
#define STATUS_ILLEGAL_INSTRUCTION     ((NTSTATUS)0xC000001D)
#define STATUS_NONCONTINUABLE_EXCEPTION ((NTSTATUS)0xC0000025)
#define STATUS_INVALID_DISPOSITION     ((NTSTATUS)0xC0000026)
#define STATUS_UNWIND                  ((NTSTATUS)0xC0000027)
#define STATUS_ARRAY_BOUNDS_EXCEEDED   ((NTSTATUS)0xC000008C)
#define STATUS_FLOAT_INVALID_OPERATION ((NTSTATUS)0xC0000090)
#define STATUS_INTEGER_DIVIDE_BY_ZERO  ((NTSTATUS)0xC0000094)
#define STATUS_INTEGER_OVERFLOW        ((NTSTATUS)0xC0000095)
#define STATUS_FLOAT_MULTIPLE_TRAPS    ((NTSTATUS)0xC00002B5)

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
    /* File name of a module ("winhello.exe"); NULL module = the exe. */
    NTSTATUS (WINAPI *get_module_name)(HMODULE module, char *buf, ULONG size);
};

#endif
