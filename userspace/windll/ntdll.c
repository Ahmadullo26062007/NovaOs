/* ntdll.dll for NovaOS — the lowest layer of the Windows subsystem.
 *
 * A real PE32+ DLL. The Nt* functions turn NT system services into NovaOS
 * system calls; the Rtl* functions (heap, last error, status mapping) are
 * implemented here, like on Windows. kernel32.dll is built on top of it.
 *
 * Simplifications (documented in docs/phase8-system.md, 8.5):
 *  - the last error is process-wide until there is a TEB (8.5b);
 *  - committed memory is always backed (MEM_RESERVE = MEM_COMMIT);
 *  - only the console handles can be written; no files yet.
 */
#include "nt.h"
#include <nova/syscall.h>

/* ------------------------------------------------------------ system calls */

static int64_t sc(int64_t nr, int64_t a1, int64_t a2, int64_t a3, int64_t a4)
{
    int64_t ret;
    register int64_t r10 __asm__("r10") = a4;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                     : "rcx", "r11", "memory");
    return ret;
}

/* NovaOS returns -errno (Linux numbering). */
static NTSTATUS errno_status(int64_t r)
{
    switch (-r) {
    case 12: return STATUS_NO_MEMORY;
    case 22: return STATUS_INVALID_PARAMETER;
    case 14: return (NTSTATUS)0xC0000005;           /* STATUS_ACCESS_VIOLATION */
    case 9:  return STATUS_INVALID_HANDLE;
    case 38: return STATUS_NOT_IMPLEMENTED;
    default: return (NTSTATUS)0xC0000001;           /* STATUS_UNSUCCESSFUL */
    }
}

/* ------------------------------------------------------------ C helpers */

DLLEXPORT void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

DLLEXPORT void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--)
        *a++ = *b++;
    return d;
}

DLLEXPORT void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a < b) {
        while (n--)
            *a++ = *b++;
    } else {
        while (n--)
            a[n] = b[n];
    }
    return d;
}

DLLEXPORT int memcmp(const void *x, const void *y, size_t n)
{
    const unsigned char *a = x, *b = y;
    for (; n; n--, a++, b++)
        if (*a != *b)
            return *a - *b;
    return 0;
}

DLLEXPORT size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

/* ------------------------------------------------------------ last error */

static ULONG last_error;                             /* -> TEB in 8.5b */

DLLEXPORT ULONG NTAPI RtlGetLastWin32Error(void) { return last_error; }
DLLEXPORT void NTAPI RtlSetLastWin32Error(ULONG e) { last_error = e; }

DLLEXPORT ULONG NTAPI RtlNtStatusToDosError(NTSTATUS s)
{
    switch (s) {
    case STATUS_SUCCESS:                return ERROR_SUCCESS;
    case STATUS_NOT_IMPLEMENTED:        return ERROR_INVALID_FUNCTION;
    case STATUS_INVALID_HANDLE:         return ERROR_INVALID_HANDLE;
    case STATUS_NO_MEMORY:              return ERROR_NOT_ENOUGH_MEMORY;
    case STATUS_INVALID_PARAMETER:
    case STATUS_INVALID_PAGE_PROTECTION: return ERROR_INVALID_PARAMETER;
    case STATUS_CONFLICTING_ADDRESSES:
    case STATUS_MEMORY_NOT_ALLOCATED:   return ERROR_INVALID_ADDRESS;
    case STATUS_DLL_NOT_FOUND:          return ERROR_MOD_NOT_FOUND;
    case STATUS_PROCEDURE_NOT_FOUND:    return ERROR_PROC_NOT_FOUND;
    case STATUS_INVALID_IMAGE_FORMAT:   return ERROR_BAD_EXE_FORMAT;
    case (NTSTATUS)0xC0000142:          return 1114; /* DLL_INIT_FAILED */
    default:                            return 317;  /* ERROR_MR_MID_NOT_FOUND */
    }
}

/* ------------------------------------------------------------ process, time */

DLLEXPORT NTSTATUS NTAPI NtTerminateProcess(HANDLE process, NTSTATUS status)
{
    if (process && process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;                /* other processes: not yet */
    sc(SYS_EXIT, (int64_t)status, 0, 0, 0);
    __builtin_unreachable();
}

DLLEXPORT NTSTATUS NTAPI NtQueryInformationProcess(HANDLE process, ULONG cls, PVOID info,
                                                   ULONG len, PULONG ret_len)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    if (cls != 0)                                    /* ProcessBasicInformation */
        return STATUS_NOT_IMPLEMENTED;
    if (len < sizeof(PROCESS_BASIC_INFORMATION))
        return STATUS_INFO_LENGTH_MISMATCH;
    PROCESS_BASIC_INFORMATION *pbi = info;
    memset(pbi, 0, sizeof(*pbi));
    pbi->ExitStatus = 0x103;                         /* STATUS_PENDING: running */
    pbi->AffinityMask = 1;
    pbi->BasePriority = 8;
    pbi->UniqueProcessId = (ULONG_PTR)sc(SYS_GETPID, 0, 0, 0, 0);
    if (ret_len)
        *ret_len = sizeof(*pbi);
    return STATUS_SUCCESS;
}

/* interval: negative = relative, in 100 ns units. */
DLLEXPORT NTSTATUS NTAPI NtDelayExecution(BOOLEAN alertable, LARGE_INTEGER *interval)
{
    (void)alertable;
    int64_t q = interval->QuadPart;
    if (q > 0)
        return STATUS_NOT_IMPLEMENTED;               /* absolute time: no RTC yet */
    int64_t ms = (-q + 9999) / 10000;
    if (ms == 0)
        sc(SYS_YIELD, 0, 0, 0, 0);
    else
        sc(SYS_SLEEP, ms, 0, 0, 0);
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtYieldExecution(void)
{
    sc(SYS_YIELD, 0, 0, 0, 0);
    return STATUS_SUCCESS;
}

DLLEXPORT ULONG NTAPI NtGetTickCount(void)
{
    return (ULONG)sc(SYS_UPTIME, 0, 0, 0, 0);
}

/* The NovaOS clock counts milliseconds, so the frequency is 1000 Hz. */
DLLEXPORT NTSTATUS NTAPI NtQueryPerformanceCounter(LARGE_INTEGER *counter, LARGE_INTEGER *freq)
{
    counter->QuadPart = sc(SYS_UPTIME, 0, 0, 0, 0);
    if (freq)
        freq->QuadPart = 1000;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ files */

static int console_fd(HANDLE h)
{
    if (h == NOVA_HANDLE_STDOUT)
        return 1;
    if (h == NOVA_HANDLE_STDERR)
        return 2;
    return -1;
}

DLLEXPORT NTSTATUS NTAPI NtWriteFile(HANDLE file, HANDLE event, PVOID apc, PVOID apc_ctx,
                                     IO_STATUS_BLOCK *iosb, const void *buf, ULONG len,
                                     LARGE_INTEGER *offset, PULONG key)
{
    (void)event; (void)apc; (void)apc_ctx; (void)offset; (void)key;
    int fd = console_fd(file);
    if (fd < 0)
        return STATUS_INVALID_HANDLE;
    ULONG done = 0;
    while (done < len) {
        ULONG chunk = len - done > 4096 ? 4096 : len - done;   /* console limit */
        int64_t r = sc(SYS_WRITE, fd, (int64_t)((const char *)buf + done), chunk, 0);
        if (r < 0) {
            iosb->Information = done;
            return iosb->u.Status = errno_status(r);
        }
        done += (ULONG)r;
        if ((ULONG)r < chunk)
            break;
    }
    iosb->u.Status = STATUS_SUCCESS;
    iosb->Information = done;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ virtual memory */

#define PAGE 4096ull
#define PROT_R 1
#define PROT_W 2
#define PROT_X 4

/* Windows page protection -> NovaOS (Linux) PROT_*; W+X is refused. */
static int win_prot(ULONG protect, int64_t *prot)
{
    switch (protect) {
    case PAGE_NOACCESS:     *prot = 0; return 1;
    case PAGE_READONLY:     *prot = PROT_R; return 1;
    case PAGE_READWRITE:    *prot = PROT_R | PROT_W; return 1;
    case PAGE_EXECUTE:
    case PAGE_EXECUTE_READ: *prot = PROT_R | PROT_X; return 1;
    default:                return 0;                /* incl. EXECUTE_READWRITE */
    }
}

/* Allocations by base address, so MEM_RELEASE with size 0 knows the size. */
#define MAX_VM 512
static struct { ULONG_PTR base; SIZE_T size; } vm_table[MAX_VM];
static volatile int vm_lock;

static void lock(volatile int *l)
{
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
        while (*l)
            __builtin_ia32_pause();
}

static void unlock(volatile int *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

static void vm_record(ULONG_PTR base, SIZE_T size)
{
    lock(&vm_lock);
    for (int i = 0; i < MAX_VM; i++)
        if (!vm_table[i].base) {
            vm_table[i].base = base;
            vm_table[i].size = size;
            break;
        }
    unlock(&vm_lock);
}

static SIZE_T vm_forget(ULONG_PTR base)
{
    SIZE_T size = 0;
    lock(&vm_lock);
    for (int i = 0; i < MAX_VM; i++)
        if (vm_table[i].base == base) {
            size = vm_table[i].size;
            vm_table[i].base = 0;
            break;
        }
    unlock(&vm_lock);
    return size;
}

DLLEXPORT NTSTATUS NTAPI NtAllocateVirtualMemory(HANDLE process, PVOID *base, ULONG_PTR zero_bits,
                                                 PSIZE_T size, ULONG type, ULONG protect)
{
    (void)zero_bits;
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    int64_t prot;
    if (!win_prot(protect, &prot))
        return STATUS_INVALID_PAGE_PROTECTION;
    if (!(type & (MEM_COMMIT | MEM_RESERVE)) || !*size)
        return STATUS_INVALID_PARAMETER;
    ULONG_PTR addr = (ULONG_PTR)*base & ~(PAGE - 1);
    SIZE_T len = (((ULONG_PTR)*base + *size + PAGE - 1) & ~(PAGE - 1)) - addr;

    if (addr && !(type & MEM_RESERVE)) {
        /* Commit inside a range reserved earlier: memory is already
         * backed, only the protection changes. */
        int64_t r = sc(SYS_MPROTECT, (int64_t)addr, (int64_t)len, prot, 0);
        if (r < 0)
            return STATUS_CONFLICTING_ADDRESSES;
    } else {
        int64_t flags = 0x02 | 0x20 | (addr ? 0x10 : 0);   /* PRIVATE|ANONYMOUS|FIXED */
        int64_t r = sc(SYS_MMAP, (int64_t)addr, (int64_t)len, prot, flags);
        if (r < 0)
            return errno_status(r);
        addr = (ULONG_PTR)r;
        vm_record(addr, len);
    }
    *base = (PVOID)addr;
    *size = len;
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtFreeVirtualMemory(HANDLE process, PVOID *base, PSIZE_T size, ULONG type)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    ULONG_PTR addr = (ULONG_PTR)*base & ~(PAGE - 1);
    if (type == MEM_RELEASE) {
        if (*size)
            return STATUS_INVALID_PARAMETER;         /* Windows: size must be 0 */
        SIZE_T len = vm_forget(addr);
        if (!len)
            return STATUS_MEMORY_NOT_ALLOCATED;
        sc(SYS_MUNMAP, (int64_t)addr, (int64_t)len, 0, 0);
        *size = len;
    } else if (type == MEM_DECOMMIT) {
        SIZE_T len = (((ULONG_PTR)*base + *size + PAGE - 1) & ~(PAGE - 1)) - addr;
        if (sc(SYS_MPROTECT, (int64_t)addr, (int64_t)len, 0, 0) < 0)
            return STATUS_MEMORY_NOT_ALLOCATED;
        *size = len;
    } else {
        return STATUS_INVALID_PARAMETER;
    }
    *base = (PVOID)addr;
    return STATUS_SUCCESS;
}

static void *vm_alloc(SIZE_T bytes)
{
    PVOID base = NULL;
    SIZE_T size = bytes;
    if (!NT_SUCCESS(NtAllocateVirtualMemory(NtCurrentProcess(), &base, 0, &size,
                                            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)))
        return NULL;
    return base;
}

static void vm_free(void *p)
{
    PVOID base = p;
    SIZE_T size = 0;
    NtFreeVirtualMemory(NtCurrentProcess(), &base, &size, MEM_RELEASE);
}

/* ------------------------------------------------------------ heap
 *
 * Size classes of 32 B .. 32 KiB (header included) with a free list each;
 * larger blocks get their own pages. Every block starts with a 16-byte
 * header recording its class and the size the caller asked for. */

#define HEAP_MAGIC  0x4E4F5641u                      /* "NOVA" */
#define BLOCK_MAGIC 0xB10CB10Cu
#define NCLASS 11                                    /* 2^5 .. 2^15 */
#define CLASS_LARGE 0xFF
#define CHUNK (64 * 1024)

struct block_hdr {
    uint32_t cls;
    uint32_t magic;
    uint64_t size;                                   /* requested size */
};

struct heap {
    uint32_t magic;
    ULONG flags;
    volatile int lock;
    void *free_list[NCLASS];
    char *cur, *end;                                 /* current refill chunk */
};

static size_t class_size(unsigned c) { return (size_t)32 << c; }

static unsigned size_class(SIZE_T total)
{
    unsigned c = 0;
    while (c < NCLASS && class_size(c) < total)
        c++;
    return c < NCLASS ? c : CLASS_LARGE;
}

static struct block_hdr *hdr_of(struct heap *h, void *p)
{
    if (!p || ((ULONG_PTR)p & 15))
        return NULL;
    struct block_hdr *b = (struct block_hdr *)p - 1;
    if (b->magic != BLOCK_MAGIC || (b->cls >= NCLASS && b->cls != CLASS_LARGE))
        return NULL;
    (void)h;
    return b;
}

static void heap_lock(struct heap *h, ULONG flags)
{
    if (!((h->flags | flags) & HEAP_NO_SERIALIZE))
        lock(&h->lock);
}

static void heap_unlock(struct heap *h, ULONG flags)
{
    if (!((h->flags | flags) & HEAP_NO_SERIALIZE))
        unlock(&h->lock);
}

DLLEXPORT HANDLE NTAPI RtlCreateHeap(ULONG flags, PVOID base, SIZE_T reserve, SIZE_T commit,
                                     PVOID lock_, PVOID params)
{
    (void)reserve; (void)commit; (void)lock_; (void)params;
    if (base)
        return NULL;                                 /* caller-supplied memory: no */
    struct heap *h = vm_alloc(sizeof(struct heap));
    if (!h)
        return NULL;
    h->magic = HEAP_MAGIC;
    h->flags = flags;
    return h;
}

static struct heap *heap_of(HANDLE handle)
{
    struct heap *h = handle;
    return h && h->magic == HEAP_MAGIC ? h : NULL;
}

DLLEXPORT PVOID NTAPI RtlAllocateHeap(HANDLE handle, ULONG flags, SIZE_T size)
{
    struct heap *h = heap_of(handle);
    if (!h || size > ((SIZE_T)1 << 40))
        return NULL;
    SIZE_T total = size + sizeof(struct block_hdr);
    unsigned c = size_class(total);
    struct block_hdr *b;
    if (c == CLASS_LARGE) {
        b = vm_alloc(total);
        if (!b)
            return NULL;
    } else {
        heap_lock(h, flags);
        b = h->free_list[c];
        if (b) {
            h->free_list[c] = *(void **)(b + 1);
        } else {
            if ((size_t)(h->end - h->cur) < class_size(c)) {
                char *chunk = vm_alloc(CHUNK);       /* the old chunk's tail is dropped */
                if (!chunk) {
                    heap_unlock(h, flags);
                    return NULL;
                }
                h->cur = chunk;
                h->end = chunk + CHUNK;
            }
            b = (struct block_hdr *)h->cur;
            h->cur += class_size(c);
        }
        heap_unlock(h, flags);
    }
    b->cls = c;
    b->magic = BLOCK_MAGIC;
    b->size = size;
    if ((flags | h->flags) & HEAP_ZERO_MEMORY)
        memset(b + 1, 0, size);
    return b + 1;
}

DLLEXPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE handle, ULONG flags, PVOID p)
{
    struct heap *h = heap_of(handle);
    if (!p)
        return 1;
    struct block_hdr *b = h ? hdr_of(h, p) : NULL;
    if (!b)
        return 0;
    b->magic = 0;                                    /* catches double frees */
    if (b->cls == CLASS_LARGE) {
        vm_free(b);
        return 1;
    }
    /* The free-list link lives in the user area, so the header (class,
     * cleared magic) stays intact and a double free is still detected. */
    heap_lock(h, flags);
    *(void **)(b + 1) = h->free_list[b->cls];
    h->free_list[b->cls] = b;
    heap_unlock(h, flags);
    return 1;
}

DLLEXPORT SIZE_T NTAPI RtlSizeHeap(HANDLE handle, ULONG flags, PVOID p)
{
    (void)flags;
    struct heap *h = heap_of(handle);
    struct block_hdr *b = h ? hdr_of(h, p) : NULL;
    return b ? b->size : (SIZE_T)-1;
}

DLLEXPORT PVOID NTAPI RtlReAllocateHeap(HANDLE handle, ULONG flags, PVOID p, SIZE_T size)
{
    struct heap *h = heap_of(handle);
    struct block_hdr *b = h ? hdr_of(h, p) : NULL;
    if (!b)
        return NULL;
    SIZE_T old = b->size;
    int fits = b->cls != CLASS_LARGE && size + sizeof(*b) <= class_size(b->cls);
    if (fits) {
        b->size = size;
        if (size > old && ((flags | h->flags) & HEAP_ZERO_MEMORY))
            memset((char *)p + old, 0, size - old);
        return p;
    }
    if (flags & HEAP_REALLOC_IN_PLACE_ONLY)
        return NULL;
    void *n = RtlAllocateHeap(handle, flags, size);
    if (!n)
        return NULL;
    memcpy(n, p, old < size ? old : size);
    RtlFreeHeap(handle, flags, p);
    return n;
}

DLLEXPORT PVOID NTAPI RtlDestroyHeap(HANDLE handle)
{
    /* Blocks are not tracked per heap, so only the header is retired. */
    struct heap *h = heap_of(handle);
    if (!h)
        return handle;
    h->magic = 0;
    vm_free(h);
    return NULL;
}

/* ------------------------------------------------------------ loader */

static struct nova_ldr_ops ldr;

DLLEXPORT void NTAPI NovaLdrSetOps(const struct nova_ldr_ops *ops) { ldr = *ops; }

DLLEXPORT NTSTATUS NTAPI NovaLdrLoadDll(const char *name, HMODULE *module)
{
    return ldr.load_dll ? ldr.load_dll(name, module) : STATUS_NOT_IMPLEMENTED;
}

DLLEXPORT NTSTATUS NTAPI NovaLdrGetDllHandle(const char *name, HMODULE *module)
{
    return ldr.get_dll_handle ? ldr.get_dll_handle(name, module) : STATUS_NOT_IMPLEMENTED;
}

DLLEXPORT NTSTATUS NTAPI NovaLdrGetProcedureAddress(HMODULE module, const char *name,
                                                    ULONG ordinal, PVOID *address)
{
    return ldr.get_proc ? ldr.get_proc(module, name, ordinal, address)
                        : STATUS_NOT_IMPLEMENTED;
}

DLLEXPORT NTSTATUS NTAPI NovaLdrUnloadDll(HMODULE module)
{
    return ldr.unload_dll ? ldr.unload_dll(module) : STATUS_NOT_IMPLEMENTED;
}
