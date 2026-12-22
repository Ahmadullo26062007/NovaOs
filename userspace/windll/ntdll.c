/* ntdll.dll for NovaOS — the lowest layer of the Windows subsystem.
 *
 * A real PE32+ DLL. The Nt* functions turn NT system services into NovaOS
 * system calls; the Rtl* functions (heap, last error, status mapping) are
 * implemented here, like on Windows. kernel32.dll is built on top of it.
 *
 * Simplifications (documented in docs/phase8-system.md, 8.5):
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

/* Per thread, in the TEB (gs:0x68), as on Windows. */
DLLEXPORT ULONG NTAPI RtlGetLastWin32Error(void) { return nova_teb()->LastErrorValue; }
DLLEXPORT void NTAPI RtlSetLastWin32Error(ULONG e) { nova_teb()->LastErrorValue = e; }

DLLEXPORT TEB *NTAPI NtCurrentTeb(void) { return nova_teb(); }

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
    case STATUS_MEMORY_NOT_ALLOCATED:
    case STATUS_INVALID_ADDRESS:        return ERROR_INVALID_ADDRESS;
    case 0xC0000046:                    return 288;    /* MUTANT_NOT_OWNED: ERROR_NOT_OWNER */
    case 0xC0000047:                    return 298;    /* SEMAPHORE_LIMIT: ERROR_TOO_MANY_POSTS */
    case STATUS_DLL_NOT_FOUND:          return ERROR_MOD_NOT_FOUND;
    case STATUS_PROCEDURE_NOT_FOUND:    return ERROR_PROC_NOT_FOUND;
    case STATUS_INVALID_IMAGE_FORMAT:   return ERROR_BAD_EXE_FORMAT;
    case (NTSTATUS)0xC0000011:          return 38;   /* END_OF_FILE -> ERROR_HANDLE_EOF */
    case (NTSTATUS)0xC0000022:          return 5;    /* ACCESS_DENIED */
    case (NTSTATUS)0xC0000033:          return 123;  /* OBJECT_NAME_INVALID -> ERROR_INVALID_NAME */
    case (NTSTATUS)0xC0000034:          return 2;    /* -> ERROR_FILE_NOT_FOUND */
    case (NTSTATUS)0xC0000035:          return 183;  /* COLLISION -> ERROR_ALREADY_EXISTS */
    case (NTSTATUS)0xC00000D4:          return 17;   /* NOT_SAME_DEVICE */
    case (NTSTATUS)0xC000003A:          return 3;    /* -> ERROR_PATH_NOT_FOUND */
    case (NTSTATUS)0xC000007F:          return 112;  /* DISK_FULL */
    case (NTSTATUS)0xC00000A2:          return 19;   /* MEDIA_WRITE_PROTECTED -> ERROR_WRITE_PROTECT */
    case (NTSTATUS)0xC00000BA:          return 5;    /* FILE_IS_A_DIRECTORY -> ACCESS_DENIED */
    case (NTSTATUS)0xC00000BB:          return 50;   /* NOT_SUPPORTED */
    case (NTSTATUS)0xC0000101:          return 145;  /* DIRECTORY_NOT_EMPTY */
    case (NTSTATUS)0xC0000103:          return 267;  /* NOT_A_DIRECTORY -> ERROR_DIRECTORY */
    case (NTSTATUS)0x8000001A:          return 18;   /* NO_MORE_ENTRIES -> ERROR_NO_MORE_FILES */
    case (NTSTATUS)0xC0000142:          return 1114; /* DLL_INIT_FAILED */
    case (NTSTATUS)0xC0000054:                       /* FILE_LOCK_CONFLICT */
    case (NTSTATUS)0xC0000055:          return 33;   /* LOCK_NOT_GRANTED -> ERROR_LOCK_VIOLATION */
    case (NTSTATUS)0xC000007E:          return 158;  /* RANGE_NOT_LOCKED -> ERROR_NOT_LOCKED */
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
                                     LARGE_INTEGER *offset, PULONG key);
static NTSTATUS file_write(HANDLE file, IO_STATUS_BLOCK *iosb, const void *buf, ULONG len,
                           LARGE_INTEGER *offset);

/* Console handles here; file handles in file_write (further down). */
DLLEXPORT NTSTATUS NTAPI NtWriteFile(HANDLE file, HANDLE event, PVOID apc, PVOID apc_ctx,
                                     IO_STATUS_BLOCK *iosb, const void *buf, ULONG len,
                                     LARGE_INTEGER *offset, PULONG key)
{
    (void)event; (void)apc; (void)apc_ctx; (void)key;
    int fd = console_fd(file);
    if (fd < 0)
        return file_write(file, iosb, buf, len, offset);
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
#define MAX_VM 4096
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

DLLEXPORT PVOID NTAPI RtlPcToFileHeader(PVOID pc, PVOID *base);

/* MEMORY_BASIC_INFORMATION from the kernel's page tables (SYS_VMQUERY).
 * NovaOS has no reserved-but-uncommitted state: pages are either backed
 * (MEM_COMMIT) or not there (MEM_FREE). */
static ULONG nt_prot(uint32_t prot)
{
    if (!(prot & PROT_R))
        return PAGE_NOACCESS;
    if (prot & PROT_X)
        return PAGE_EXECUTE_READ;
    return (prot & PROT_W) ? PAGE_READWRITE : PAGE_READONLY;
}

DLLEXPORT NTSTATUS NTAPI NtQueryVirtualMemory(HANDLE process, PVOID addr, ULONG cls,
                                              PVOID info, SIZE_T len, PSIZE_T ret)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    if (cls != 0)                                     /* MemoryBasicInformation */
        return STATUS_INVALID_PARAMETER;
    if (len < sizeof(MEMORY_BASIC_INFORMATION))
        return STATUS_INFO_LENGTH_MISMATCH;
    struct nova_vmregion r;
    if (sc(SYS_VMQUERY, (int64_t)addr, (int64_t)&r, 0, 0) < 0)
        return STATUS_INVALID_PARAMETER;
    MEMORY_BASIC_INFORMATION *m = info;
    m->BaseAddress = (PVOID)r.base;
    m->RegionSize = r.size;
    m->PartitionId = 0;
    if (!r.mapped) {
        m->AllocationBase = NULL;
        m->AllocationProtect = 0;
        m->State = MEM_FREE;
        m->Protect = PAGE_NOACCESS;
        m->Type = 0;
    } else {
        ULONG_PTR alloc = r.base;
        m->Type = MEM_IMAGE;
        lock(&vm_lock);
        for (int i = 0; i < MAX_VM; i++)
            if (vm_table[i].base && r.base >= vm_table[i].base &&
                r.base < vm_table[i].base + vm_table[i].size) {
                alloc = vm_table[i].base;
                m->Type = MEM_PRIVATE;
                if (r.base + r.size > alloc + vm_table[i].size)
                    m->RegionSize = alloc + vm_table[i].size - r.base;
                break;
            }
        unlock(&vm_lock);
        if (m->Type == MEM_IMAGE) {
            PVOID mod;
            if (RtlPcToFileHeader((PVOID)r.base, &mod))
                alloc = (ULONG_PTR)mod;
            else
                m->Type = MEM_PRIVATE;
        }
        m->AllocationBase = (PVOID)alloc;
        m->AllocationProtect = PAGE_EXECUTE_READ;
        m->State = MEM_COMMIT;
        m->Protect = nt_prot(r.prot);
    }
    if (ret)
        *ret = sizeof(*m);
    return STATUS_SUCCESS;
}

/* W^X: NovaOS never maps a page writable and executable at once, so
 * PAGE_EXECUTE_READWRITE / WRITECOPY become PAGE_READWRITE (the pages lose
 * execute until protected back). This is what mingw's pseudo-relocation
 * code asks for while it patches .rdata / .data. */
DLLEXPORT NTSTATUS NTAPI NtProtectVirtualMemory(HANDLE process, PVOID *base, PSIZE_T size,
                                                ULONG protect, ULONG *old)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    if (protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY ||
        protect == PAGE_WRITECOPY)
        protect = PAGE_READWRITE;
    int64_t prot;
    if (!win_prot(protect, &prot))
        return STATUS_INVALID_PAGE_PROTECTION;
    ULONG_PTR addr = (ULONG_PTR)*base & ~(PAGE - 1);
    SIZE_T len = (((ULONG_PTR)*base + *size + PAGE - 1) & ~(PAGE - 1)) - addr;
    struct nova_vmregion r;
    if (sc(SYS_VMQUERY, (int64_t)addr, (int64_t)&r, 0, 0) < 0 || !r.mapped)
        return STATUS_INVALID_ADDRESS;
    if (sc(SYS_MPROTECT, (int64_t)addr, (int64_t)len, prot, 0) < 0)
        return STATUS_INVALID_ADDRESS;
    if (old)
        *old = nt_prot(r.prot);
    *base = (PVOID)addr;
    *size = len;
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

/* ------------------------------------------------------------ handles
 *
 * Kernel objects of this process: threads, files, events, mutexes and
 * semaphores. Handle values are
 * multiples of 4 from 0x2000 up, like on Windows they are small numbers;
 * the console handles 0x1000-0x1002 and the pseudo handles -1/-2 are
 * separate. */

#define MAX_HANDLES 256
#define HANDLE_BASE 0x2000u
enum { H_FREE, H_THREAD, H_FILE, H_EVENT, H_MUTEX, H_SEMAPHORE, H_SECTION };
static struct { int type; void *obj; } handles[MAX_HANDLES];
static volatile int handle_lock;

static HANDLE handle_new(int type, void *obj)
{
    HANDLE h = NULL;
    lock(&handle_lock);
    for (unsigned i = 0; i < MAX_HANDLES; i++)
        if (handles[i].type == H_FREE) {
            handles[i].type = type;
            handles[i].obj = obj;
            h = (HANDLE)(ULONG_PTR)(HANDLE_BASE + 4 * i);
            break;
        }
    unlock(&handle_lock);
    return h;
}

static int handle_index(HANDLE h)
{
    ULONG_PTR v = (ULONG_PTR)h;
    if (v < HANDLE_BASE || (v & 3) || (v - HANDLE_BASE) / 4 >= MAX_HANDLES)
        return -1;
    return (int)((v - HANDLE_BASE) / 4);
}

static void *handle_get(HANDLE h, int type)
{
    int i = handle_index(h);
    void *obj = NULL;
    lock(&handle_lock);
    if (i >= 0 && handles[i].type == type)
        obj = handles[i].obj;
    unlock(&handle_lock);
    return obj;
}

/* Object and type of a handle (H_FREE if it is not valid). */
static void *handle_lookup(HANDLE h, int *type)
{
    int i = handle_index(h);
    void *obj = NULL;
    *type = H_FREE;
    lock(&handle_lock);
    if (i >= 0 && handles[i].type != H_FREE) {
        *type = handles[i].type;
        obj = handles[i].obj;
    }
    unlock(&handle_lock);
    return obj;
}

/* Removes a handle; returns its type (H_FREE if it was not valid). */
static int handle_take(HANDLE h, void **obj)
{
    int i = handle_index(h), type = H_FREE;
    lock(&handle_lock);
    if (i >= 0 && handles[i].type != H_FREE) {
        type = handles[i].type;
        *obj = handles[i].obj;
        handles[i].type = H_FREE;
    }
    unlock(&handle_lock);
    return type;
}

/* ------------------------------------------------------------ PEB, TEBs */

static PEB *peb;
static struct nova_ldr_ops ldr;
static TEB *teb_list;                                /* every live TEB */
static volatile int teb_lock;

static TEB *teb_new(void)
{
    TEB *t = vm_alloc(sizeof(TEB));                  /* zeroed */
    if (!t)
        return NULL;
    t->Tib.Self = &t->Tib;
    t->ProcessEnvironmentBlock = peb;
    t->ClientId.UniqueProcess = (HANDLE)(ULONG_PTR)sc(SYS_GETPID, 0, 0, 0, 0);
    lock(&teb_lock);
    t->NovaNextTeb = teb_list;
    teb_list = t;
    unlock(&teb_lock);
    return t;
}

static void teb_free(TEB *t)
{
    lock(&teb_lock);
    for (TEB **pp = &teb_list; *pp; pp = &(*pp)->NovaNextTeb)
        if (*pp == t) {
            *pp = t->NovaNextTeb;
            break;
        }
    unlock(&teb_lock);
    vm_free(t);
}

static void set_gs(TEB *t) { sc(SYS_SET_GS, (int64_t)t, 0, 0, 0); }

/* ------------------------------------------------------------ modules, implicit TLS
 *
 * Every image is registered before its DllMain runs. Images with a TLS
 * directory (__declspec(thread) data) get a TLS index; each thread owns
 * an array (TEB.ThreadLocalStoragePointer, gs:0x58) of per-image blocks
 * copied from the image's template. */

#define MAX_MODULES 32
static struct {
    PVOID base;
    DLL_MAIN dll_main;                               /* NULL for the executable */
    const IMAGE_TLS_DIRECTORY64 *tls;
    ULONG tls_index;
} mods[MAX_MODULES];
static volatile int nmods;
static ULONG ntls;                                   /* TLS indexes handed out */
static volatile int mod_lock;

static void *tls_block_new(const IMAGE_TLS_DIRECTORY64 *tls)
{
    SIZE_T data = tls->EndAddressOfRawData - tls->StartAddressOfRawData;
    SIZE_T total = data + tls->SizeOfZeroFill;
    void *b = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, total ? total : 1);
    if (b)
        memcpy(b, (const void *)tls->StartAddressOfRawData, data);
    return b;
}

/* The TLS array of a new thread: one block per registered TLS image. */
static void **tls_array_new(void)
{
    lock(&mod_lock);
    int n = nmods;
    ULONG count = ntls;
    unlock(&mod_lock);
    void **arr = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, (count ? count : 1) * 8);
    for (int i = 0; arr && i < n; i++)
        if (mods[i].tls)
            arr[mods[i].tls_index] = tls_block_new(mods[i].tls);
    return arr;
}

static void tls_array_free(TEB *teb)
{
    void **arr = teb->ThreadLocalStoragePointer;
    if (!arr)
        return;
    teb->ThreadLocalStoragePointer = NULL;
    for (ULONG i = 0; i < ntls; i++)
        RtlFreeHeap(peb->ProcessHeap, 0, arr[i]);
    RtlFreeHeap(peb->ProcessHeap, 0, arr);
}

/* TLS callbacks, then DllMain, of every image: forwards for ATTACH,
 * backwards for DETACH (as the Windows loader does). */
static void notify_images(ULONG reason)
{
    int n = __atomic_load_n(&nmods, __ATOMIC_ACQUIRE);
    for (int k = 0; k < n; k++) {
        int i = reason == DLL_THREAD_DETACH ? n - 1 - k : k;
        if (mods[i].tls && mods[i].tls->AddressOfCallBacks)
            for (PIMAGE_TLS_CALLBACK *cb = (PIMAGE_TLS_CALLBACK *)mods[i].tls->AddressOfCallBacks;
                 *cb; cb++)
                (*cb)(mods[i].base, reason, NULL);
        if (mods[i].dll_main)
            mods[i].dll_main(mods[i].base, reason, NULL);
    }
}

/* For the unwinder (ntdll_except.c): images registered so far. */
PVOID nova_module_base(int i)
{
    return i < __atomic_load_n(&nmods, __ATOMIC_ACQUIRE) ? mods[i].base : NULL;
}

HANDLE nova_process_heap(void) { return peb ? peb->ProcessHeap : NULL; }

void nova_exc_entry(void);                           /* ntdll_asm.S */

/* UTF-16 copy of an ASCII string in a UNICODE_STRING (heap memory). */
static void ustr_init(UNICODE_STRING *u, const char *a)
{
    size_t n = a ? strlen(a) : 0;
    u->Buffer = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, (n + 1) * 2);
    for (size_t i = 0; u->Buffer && i < n; i++)
        u->Buffer[i] = (unsigned char)a[i];
    u->Length = (USHORT)(n * 2);
    u->MaximumLength = (USHORT)((n + 1) * 2);
}

DLLEXPORT NTSTATUS NTAPI NovaProcessInit(const struct nova_ldr_ops *ops, PVOID exe_base,
                                         const char *image_path, const char *cmdline)
{
    if (peb)
        return STATUS_INVALID_PARAMETER;             /* once per process */
    ldr = *ops;
    peb = vm_alloc(sizeof(PEB));
    if (!peb)
        return STATUS_NO_MEMORY;
    peb->ImageBaseAddress = exe_base;
    peb->ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, NULL, 0, 0, NULL, NULL);
    if (!peb->ProcessHeap)
        return STATUS_NO_MEMORY;
    RTL_USER_PROCESS_PARAMETERS *pp =
        RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, sizeof(*pp));
    if (pp) {
        ustr_init(&pp->ImagePathName, image_path);
        ustr_init(&pp->CommandLine, cmdline);
        ustr_init(&pp->CurrentDirectory, "C:\\");
        peb->ProcessParameters = pp;
    }
    TEB *teb = peb->ProcessHeap ? teb_new() : NULL;
    if (!teb)
        return STATUS_NO_MEMORY;
    teb->ClientId.UniqueThread = (HANDLE)(ULONG_PTR)sc(SYS_GETTID, 0, 0, 0, 0);
    set_gs(teb);                                     /* main thread: gs -> TEB */
    /* CPU exceptions (#PF, #DE, #UD, int3...) now come to us (SEH). */
    sc(SYS_SET_EXC_HANDLER, (int64_t)nova_exc_entry, 0, 0, 0);
    return STATUS_SUCCESS;
}

/* Called on the main thread before the image's DllMain / entry point. */
DLLEXPORT NTSTATUS NTAPI NovaLdrRegisterModule(PVOID base, DLL_MAIN dll_main,
                                               const IMAGE_TLS_DIRECTORY64 *tls)
{
    lock(&mod_lock);
    int i = nmods;
    if (i >= MAX_MODULES) {
        unlock(&mod_lock);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    mods[i].base = base;
    mods[i].dll_main = dll_main;
    mods[i].tls = tls;
    if (tls) {
        mods[i].tls_index = ntls++;
        *(ULONG *)tls->AddressOfIndex = mods[i].tls_index;
    }
    __atomic_store_n(&nmods, i + 1, __ATOMIC_RELEASE);
    unlock(&mod_lock);

    /* The calling thread gets its block now. Threads that already run
     * do not (Windows XP behaved the same for LoadLibrary'd DLLs). */
    if (tls) {
        TEB *teb = nova_teb();
        void **old = teb->ThreadLocalStoragePointer;
        void **arr = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, ntls * 8);
        if (!arr)
            return STATUS_NO_MEMORY;
        for (ULONG k = 0; old && k + 1 < ntls; k++)
            arr[k] = old[k];
        arr[mods[i].tls_index] = tls_block_new(tls);
        teb->ThreadLocalStoragePointer = arr;
        RtlFreeHeap(peb->ProcessHeap, 0, old);
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ TLS slots */

static uint64_t tls_bitmap;

/* A new slot is zero in every thread (TlsAlloc guarantees it). */
DLLEXPORT NTSTATUS NTAPI NovaTlsAlloc(ULONG *index)
{
    NTSTATUS st = STATUS_NO_MORE_ENTRIES;
    lock(&teb_lock);
    for (ULONG i = 0; i < NOVA_TLS_SLOTS; i++)
        if (!(tls_bitmap & (1ull << i))) {
            tls_bitmap |= 1ull << i;
            for (TEB *t = teb_list; t; t = t->NovaNextTeb)
                t->TlsSlots[i] = NULL;
            *index = i;
            st = STATUS_SUCCESS;
            break;
        }
    unlock(&teb_lock);
    return st;
}

DLLEXPORT NTSTATUS NTAPI NovaTlsFree(ULONG index)
{
    NTSTATUS st = STATUS_INVALID_PARAMETER;
    lock(&teb_lock);
    if (index < NOVA_TLS_SLOTS && (tls_bitmap & (1ull << index))) {
        tls_bitmap &= ~(1ull << index);
        for (TEB *t = teb_list; t; t = t->NovaNextTeb)
            t->TlsSlots[index] = NULL;
        st = STATUS_SUCCESS;
    }
    unlock(&teb_lock);
    return st;
}

/* ------------------------------------------------------------ threads */

struct nova_thread {
    volatile uint32_t done;              /* set to 1 by the kernel at exit */
    NTSTATUS exit_status;
    ULONG tid;
    void *stack;
    TEB *teb;
    NTSTATUS (NTAPI *start)(PVOID);
    PVOID param;
    volatile int closed;                 /* its handle is closed */
    struct nova_thread *next;
};

static struct nova_thread *threads;      /* created by RtlCreateUserThread */
static volatile int thread_lock;

/* Frees threads that have exited and whose handle is closed: only then is
 * nobody on their stack or using their TEB any more. */
static void reap_threads(void)
{
    struct nova_thread *dead = NULL;
    lock(&thread_lock);
    for (struct nova_thread **pp = &threads; *pp;) {
        struct nova_thread *t = *pp;
        if (t->closed && __atomic_load_n(&t->done, __ATOMIC_ACQUIRE)) {
            *pp = t->next;
            t->next = dead;
            dead = t;
        } else {
            pp = &t->next;
        }
    }
    unlock(&thread_lock);
    while (dead) {
        struct nova_thread *t = dead;
        dead = t->next;
        vm_free(t->stack);
        teb_free(t->teb);
        RtlFreeHeap(peb->ProcessHeap, 0, t);
    }
}

DLLEXPORT __attribute__((noreturn)) void NTAPI RtlExitUserThread(NTSTATUS status)
{
    TEB *teb = nova_teb();
    struct nova_thread *t = teb->NovaThread;
    notify_images(DLL_THREAD_DETACH);
    tls_array_free(teb);
    if (t)
        t->exit_status = status;
    /* The kernel sets t->done once we are off the user stack. */
    sc(SYS_THREAD_EXIT, (int64_t)status, t ? (int64_t)&t->done : 0, 0, 0);
    __builtin_unreachable();
}

/* First code of a new thread. The kernel enters it with the System V
 * convention (argument in rdi), hence the attribute. */
__attribute__((sysv_abi, noreturn)) static void thread_start(struct nova_thread *t)
{
    set_gs(t->teb);
    t->teb->ClientId.UniqueThread = (HANDLE)(ULONG_PTR)sc(SYS_GETTID, 0, 0, 0, 0);
    t->teb->ThreadLocalStoragePointer = tls_array_new();
    notify_images(DLL_THREAD_ATTACH);
    RtlExitUserThread(t->start(t->param));
}

DLLEXPORT NTSTATUS NTAPI RtlCreateUserThread(HANDLE process, PVOID sd, BOOLEAN suspended,
                                             ULONG zero_bits, SIZE_T max_stack,
                                             SIZE_T commit_stack,
                                             NTSTATUS (NTAPI *start)(PVOID), PVOID param,
                                             HANDLE *thread, CLIENT_ID *cid)
{
    (void)sd; (void)zero_bits; (void)commit_stack;
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    if (suspended)
        return STATUS_NOT_IMPLEMENTED;               /* CREATE_SUSPENDED: later */
    reap_threads();

    SIZE_T size = max_stack ? (max_stack + 0xFFFF) & ~(SIZE_T)0xFFFF : (1 << 20);
    struct nova_thread *t = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, sizeof(*t));
    uint8_t *stack = t ? vm_alloc(size + PAGE) : NULL;   /* + guard page */
    TEB *teb = stack ? teb_new() : NULL;
    HANDLE h = teb ? handle_new(H_THREAD, t) : NULL;
    if (!h) {
        if (teb)
            teb_free(teb);
        if (stack)
            vm_free(stack);
        RtlFreeHeap(peb->ProcessHeap, 0, t);
        return STATUS_NO_MEMORY;
    }
    sc(SYS_MPROTECT, (int64_t)stack, PAGE, 0, 0);    /* guard: overflow faults */
    teb->Tib.StackBase = stack + PAGE + size;
    teb->Tib.StackLimit = stack + PAGE;
    teb->NovaThread = t;
    t->stack = stack;
    t->teb = teb;
    t->start = start;
    t->param = param;
    lock(&thread_lock);
    t->next = threads;
    threads = t;
    unlock(&thread_lock);

    /* System V entry: rsp % 16 == 8, as if a call had pushed a return. */
    uint64_t top = (((uint64_t)stack + PAGE + size) & ~15ull) - 8;
    int64_t tid = sc(SYS_THREAD_CREATE, (int64_t)thread_start, (int64_t)top, (int64_t)t, 0);
    if (tid < 0) {
        void *o;
        handle_take(h, &o);
        t->done = 1;                                 /* never ran: reap it */
        t->closed = 1;
        reap_threads();
        return errno_status(tid);
    }
    t->tid = (ULONG)tid;
    *thread = h;
    if (cid) {
        cid->UniqueProcess = teb->ClientId.UniqueProcess;
        cid->UniqueThread = (HANDLE)(ULONG_PTR)tid;
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ waits
 *
 * Events, mutexes and semaphores live in this process (names are accepted
 * but not shared: every Create makes a new object). Every state change
 * bumps sync_seq and wakes its futex; a waiter re-checks its objects under
 * sync_lock, so WaitForMultipleObjects(bWaitAll) takes all of them at once.
 * Thread handles are signalled by the kernel through their own `done`
 * word: a wait on one thread sleeps on that word, a wait on several
 * objects that include a thread re-checks every 5 ms. */

struct nova_event { int manual, signaled; };
struct nova_mutex { HANDLE owner; LONG count; };
struct nova_semaphore { LONG count, max; };

static volatile uint32_t sync_seq;
static volatile int sync_lock;

static void sync_changed(void)
{
    __atomic_add_fetch(&sync_seq, 1, __ATOMIC_SEQ_CST);
    sc(SYS_FUTEX, (int64_t)&sync_seq, FUTEX_WAKE, 0x7FFFFFFF, 0);
}

static HANDLE current_tid(void);

/* Under sync_lock. */
static bool obj_ready(int type, void *o)
{
    switch (type) {
    case H_THREAD:    return __atomic_load_n(&((struct nova_thread *)o)->done, __ATOMIC_ACQUIRE);
    case H_EVENT:     return ((struct nova_event *)o)->signaled;
    case H_MUTEX:     return !((struct nova_mutex *)o)->owner ||
                             ((struct nova_mutex *)o)->owner == current_tid();
    case H_SEMAPHORE: return ((struct nova_semaphore *)o)->count > 0;
    default:          return false;
    }
}

static void obj_take(int type, void *o)
{
    if (type == H_EVENT && !((struct nova_event *)o)->manual)
        ((struct nova_event *)o)->signaled = 0;
    else if (type == H_MUTEX) {
        ((struct nova_mutex *)o)->owner = current_tid();
        ((struct nova_mutex *)o)->count++;
    } else if (type == H_SEMAPHORE)
        ((struct nova_semaphore *)o)->count--;
}

#define MAXIMUM_WAIT_OBJECTS 64

static NTSTATUS wait_objects(ULONG n, const HANDLE *hs, bool all, const LARGE_INTEGER *timeout)
{
    if (n == 0 || n > MAXIMUM_WAIT_OBJECTS)
        return STATUS_INVALID_PARAMETER;
    int types[MAXIMUM_WAIT_OBJECTS];
    void *objs[MAXIMUM_WAIT_OBJECTS];
    bool has_thread = false;
    for (ULONG i = 0; i < n; i++) {
        objs[i] = handle_lookup(hs[i], &types[i]);
        if (types[i] == H_FREE || types[i] == H_FILE)
            return STATUS_INVALID_HANDLE;
        has_thread |= types[i] == H_THREAD;
    }
    int64_t ms = -1;
    if (timeout) {
        if (timeout->QuadPart > 0)
            return STATUS_NOT_IMPLEMENTED;           /* absolute time: no RTC */
        ms = (-timeout->QuadPart + 9999) / 10000;
    }
    int64_t start = sc(SYS_UPTIME, 0, 0, 0, 0);
    for (;;) {
        uint32_t seq = __atomic_load_n(&sync_seq, __ATOMIC_SEQ_CST);
        long got = -1;
        lock(&sync_lock);
        if (all) {
            bool ok = true;
            for (ULONG i = 0; i < n && ok; i++)
                ok = obj_ready(types[i], objs[i]);
            if (ok) {
                for (ULONG i = 0; i < n; i++)
                    obj_take(types[i], objs[i]);
                got = 0;
            }
        } else {
            for (ULONG i = 0; i < n && got < 0; i++)
                if (obj_ready(types[i], objs[i])) {
                    obj_take(types[i], objs[i]);
                    got = (long)i;
                }
        }
        unlock(&sync_lock);
        if (got >= 0)
            return (NTSTATUS)(STATUS_SUCCESS + got);   /* STATUS_WAIT_0 + i */
        int64_t left = 0;                            /* 0 = no timeout */
        if (ms >= 0) {
            left = ms - (sc(SYS_UPTIME, 0, 0, 0, 0) - start);
            if (left <= 0)
                return STATUS_TIMEOUT;
        }
        if (n == 1 && has_thread) {
            sc(SYS_FUTEX, (int64_t)&((struct nova_thread *)objs[0])->done, FUTEX_WAIT, 0, left);
        } else {
            if (has_thread && (left == 0 || left > 5))
                left = 5;
            sc(SYS_FUTEX, (int64_t)&sync_seq, FUTEX_WAIT, seq, left);
        }
    }
}

DLLEXPORT NTSTATUS NTAPI NtWaitForSingleObject(HANDLE h, BOOLEAN alertable, LARGE_INTEGER *timeout)
{
    (void)alertable;
    return wait_objects(1, &h, true, timeout);
}

DLLEXPORT NTSTATUS NTAPI NtWaitForMultipleObjects(ULONG n, const HANDLE *hs, ULONG wait_any,
                                                  BOOLEAN alertable, LARGE_INTEGER *timeout)
{
    (void)alertable;
    return wait_objects(n, hs, !wait_any, timeout);
}

static NTSTATUS new_object(HANDLE *out, int type, void *o)
{
    if (!o)
        return STATUS_NO_MEMORY;
    *out = handle_new(type, o);
    if (!*out) {
        RtlFreeHeap(peb->ProcessHeap, 0, o);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

/* type: 0 = NotificationEvent (manual reset), 1 = SynchronizationEvent. */
DLLEXPORT NTSTATUS NTAPI NtCreateEvent(HANDLE *out, ULONG access, PVOID oa, ULONG type,
                                       BOOLEAN initial)
{
    (void)access; (void)oa;
    struct nova_event *e = RtlAllocateHeap(peb->ProcessHeap, 0, sizeof(*e));
    if (e) {
        e->manual = type == 0;
        e->signaled = initial != 0;
    }
    return new_object(out, H_EVENT, e);
}

static NTSTATUS event_set(HANDLE h, LONG *prev, int value)
{
    struct nova_event *e = handle_get(h, H_EVENT);
    if (!e)
        return STATUS_INVALID_HANDLE;
    lock(&sync_lock);
    if (prev)
        *prev = e->signaled;
    e->signaled = value;
    unlock(&sync_lock);
    if (value)
        sync_changed();
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtSetEvent(HANDLE h, LONG *prev) { return event_set(h, prev, 1); }
DLLEXPORT NTSTATUS NTAPI NtResetEvent(HANDLE h, LONG *prev) { return event_set(h, prev, 0); }

DLLEXPORT NTSTATUS NTAPI NtCreateMutant(HANDLE *out, ULONG access, PVOID oa, BOOLEAN owned)
{
    (void)access; (void)oa;
    struct nova_mutex *m = RtlAllocateHeap(peb->ProcessHeap, 0, sizeof(*m));
    if (m) {
        m->owner = owned ? current_tid() : NULL;
        m->count = owned ? 1 : 0;
    }
    return new_object(out, H_MUTEX, m);
}

#define STATUS_MUTANT_NOT_OWNED         ((NTSTATUS)0xC0000046)
#define STATUS_SEMAPHORE_LIMIT_EXCEEDED ((NTSTATUS)0xC0000047)

DLLEXPORT NTSTATUS NTAPI NtReleaseMutant(HANDLE h, LONG *prev)
{
    struct nova_mutex *m = handle_get(h, H_MUTEX);
    if (!m)
        return STATUS_INVALID_HANDLE;
    lock(&sync_lock);
    if (m->owner != current_tid()) {
        unlock(&sync_lock);
        return STATUS_MUTANT_NOT_OWNED;
    }
    if (prev)
        *prev = 1 - m->count;                        /* Windows: <= 0 while owned */
    if (--m->count == 0)
        m->owner = NULL;
    bool freed = m->count == 0;
    unlock(&sync_lock);
    if (freed)
        sync_changed();
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtCreateSemaphore(HANDLE *out, ULONG access, PVOID oa, LONG initial,
                                           LONG max)
{
    (void)access; (void)oa;
    if (max <= 0 || initial < 0 || initial > max)
        return STATUS_INVALID_PARAMETER;
    struct nova_semaphore *sm = RtlAllocateHeap(peb->ProcessHeap, 0, sizeof(*sm));
    if (sm) {
        sm->count = initial;
        sm->max = max;
    }
    return new_object(out, H_SEMAPHORE, sm);
}

DLLEXPORT NTSTATUS NTAPI NtReleaseSemaphore(HANDLE h, ULONG count, ULONG *prev)
{
    struct nova_semaphore *sm = handle_get(h, H_SEMAPHORE);
    if (!sm)
        return STATUS_INVALID_HANDLE;
    lock(&sync_lock);
    if (count == 0 || (int64_t)sm->count + count > sm->max) {
        unlock(&sync_lock);
        return count ? STATUS_SEMAPHORE_LIMIT_EXCEEDED : STATUS_INVALID_PARAMETER;
    }
    if (prev)
        *prev = (ULONG)sm->count;
    sm->count += (LONG)count;
    unlock(&sync_lock);
    sync_changed();
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtClose(HANDLE h)
{
    if (h == NOVA_HANDLE_STDIN || h == NOVA_HANDLE_STDOUT || h == NOVA_HANDLE_STDERR)
        return STATUS_SUCCESS;
    void *obj = NULL;
    int type = handle_take(h, &obj);
    if (type == H_FREE)
        return STATUS_INVALID_HANDLE;
    if (type == H_FILE) {
        extern void nova_file_close(void *);
        nova_file_close(obj);
    }
    if (type == H_THREAD) {
        ((struct nova_thread *)obj)->closed = 1;
        reap_threads();
    }
    if (type == H_EVENT || type == H_MUTEX || type == H_SEMAPHORE)
        RtlFreeHeap(peb->ProcessHeap, 0, obj);
    if (type == H_SECTION) {
        extern void nova_section_close(void *);
        nova_section_close(obj);
    }
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtQueryInformationThread(HANDLE h, ULONG cls, PVOID info, ULONG len,
                                                  PULONG ret_len)
{
    if (cls != 0)                                    /* ThreadBasicInformation */
        return STATUS_NOT_IMPLEMENTED;
    if (len < sizeof(THREAD_BASIC_INFORMATION))
        return STATUS_INFO_LENGTH_MISMATCH;
    THREAD_BASIC_INFORMATION *tbi = info;
    memset(tbi, 0, sizeof(*tbi));
    TEB *teb;
    ULONG tid = 0;
    if (h == NtCurrentThread()) {
        teb = nova_teb();
        tbi->ExitStatus = STATUS_PENDING;
    } else {
        struct nova_thread *t = handle_get(h, H_THREAD);
        if (!t)
            return STATUS_INVALID_HANDLE;
        teb = t->teb;
        tid = t->tid;
        tbi->ExitStatus = __atomic_load_n(&t->done, __ATOMIC_ACQUIRE) ? t->exit_status
                                                                      : STATUS_PENDING;
    }
    tbi->TebBaseAddress = teb;
    tbi->ClientId = teb->ClientId;
    if (tid)                                         /* the new thread may not have */
        tbi->ClientId.UniqueThread = (HANDLE)(ULONG_PTR)tid;   /* set its TEB's yet */
    tbi->AffinityMask = 1;
    tbi->Priority = tbi->BasePriority = 8;
    if (ret_len)
        *ret_len = sizeof(*tbi);
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ loader */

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

DLLEXPORT NTSTATUS NTAPI NovaLdrGetModuleName(HMODULE module, char *buf, ULONG size)
{
    return ldr.get_module_name ? ldr.get_module_name(module, buf, size) : STATUS_NOT_IMPLEMENTED;
}

DLLEXPORT NTSTATUS NTAPI NovaLdrUnloadDll(HMODULE module)
{
    return ldr.unload_dll ? ldr.unload_dll(module) : STATUS_NOT_IMPLEMENTED;
}

/* ------------------------------------------------------------ Wine debug channels
 *
 * Wine's PE DLLs print FIXME/ERR/WARN/TRACE through these. NovaOS shows
 * fixme and err (useful to see what a DLL misses), not warn/trace. */

struct wine_debug_channel { unsigned char flags; char name[15]; };

static void dbg_write(const char *s, size_t n);
DLLEXPORT unsigned char __cdecl __wine_dbg_get_channel_flags(struct wine_debug_channel *ch)
{
    unsigned char f = (1 << 0) | (1 << 1);           /* __WINE_DBCL_FIXME | __WINE_DBCL_ERR */
    if (ch)
        ch->flags = f;                               /* clears the "not initialised" bit */
    return f;
}

static void dbg_write(const char *s, size_t n)
{
    IO_STATUS_BLOCK io;
    NtWriteFile(NOVA_HANDLE_STDERR, NULL, NULL, NULL, &io, s, (ULONG)n, NULL, NULL);
}

DLLEXPORT int __cdecl __wine_dbg_header(int cls, struct wine_debug_channel *ch, const char *function)
{
    static const char *const names[] = { "fixme", "err", "warn", "trace" };
    /* The macros only look at the channel byte (all bits set until the
     * channel is initialised); the header decides, -1 = suppressed. */
    unsigned char flags = ch ? ch->flags : 0;
    if (ch && (flags & 0x80))
        flags = __wine_dbg_get_channel_flags(ch);
    if (cls < 0 || cls > 3 || !(flags & (1 << cls)))
        return -1;
    char buf[128];
    size_t n = 0;
    const char *parts[] = { "wine:", cls >= 0 && cls < 4 ? names[cls] : "dbg", ":",
                            ch ? ch->name : "", ":", function ? function : "", " " };
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
        for (const char *p = parts[i]; *p && n < sizeof(buf); p++)
            buf[n++] = *p;
    dbg_write(buf, n);
    return (int)n;
}

DLLEXPORT int __cdecl __wine_dbg_output(const char *str)
{
    size_t n = strlen(str);
    dbg_write(str, n);
    return (int)n;
}

/* Wine formats into a temporary buffer that must survive the call. */
DLLEXPORT const char *__cdecl __wine_dbg_strdup(const char *str)
{
    static char ring[4096];
    static volatile int pos_lock;
    static size_t pos;
    size_t n = strlen(str) + 1;
    if (n > 1024)
        return "(...)";
    lock(&pos_lock);
    if (pos + n > sizeof(ring))
        pos = 0;
    char *d = ring + pos;
    pos += n;
    unlock(&pos_lock);
    memcpy(d, str, n);
    return d;
}

/* ------------------------------------------------------------ critical sections
 *
 * RTL_CRITICAL_SECTION is 40 bytes; NovaOS uses LockCount as a futex word
 * with the Windows value for "free", -1 (statically initialised sections,
 * e.g. in Wine's DLLs, start that way): -1 free, 0 locked, 1 locked with
 * waiters. RecursionCount and OwningThread keep their Windows meaning. */

typedef struct {
    PVOID DebugInfo;
    volatile LONG LockCount;
    LONG RecursionCount;
    HANDLE OwningThread;
    HANDLE LockSemaphore;
    ULONG_PTR SpinCount;
} RTL_CRITICAL_SECTION;

/* Like Windows, a critical section gets a debug-info block (code such as
 * Wine's writes DebugInfo->Spare[0] to name its locks), unless
 * RTL_CRITICAL_SECTION_FLAG_NO_DEBUG_INFO asks for none: then it is -1. */
#define CS_NO_DEBUG_INFO 0x01000000
#define CS_DEBUG_SIZE    0x40

DLLEXPORT NTSTATUS NTAPI RtlInitializeCriticalSectionEx(RTL_CRITICAL_SECTION *cs, ULONG spin,
                                                        ULONG flags)
{
    memset(cs, 0, sizeof(*cs));
    cs->LockCount = -1;
    cs->SpinCount = spin & 0xFFFFFF;
    if (flags & CS_NO_DEBUG_INFO) {
        cs->DebugInfo = (PVOID)(LONG_PTR)-1;
    } else {
        uint64_t *d = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, CS_DEBUG_SIZE);
        if (d)
            d[1] = (uint64_t)cs;                     /* DebugInfo->CriticalSection */
        cs->DebugInfo = d;
    }
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    return RtlInitializeCriticalSectionEx(cs, 0, 0);
}

DLLEXPORT NTSTATUS NTAPI RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *cs,
                                                                  ULONG spin)
{
    return RtlInitializeCriticalSectionEx(cs, spin, 0);
}

DLLEXPORT NTSTATUS NTAPI RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    if (cs->DebugInfo && cs->DebugInfo != (PVOID)(LONG_PTR)-1)
        RtlFreeHeap(peb->ProcessHeap, 0, cs->DebugInfo);
    cs->DebugInfo = NULL;
    return STATUS_SUCCESS;
}

static HANDLE current_tid(void) { return nova_teb()->ClientId.UniqueThread; }

DLLEXPORT BOOLEAN NTAPI RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    HANDLE me = current_tid();
    if (cs->OwningThread == me) {
        cs->RecursionCount++;
        return 1;
    }
    LONG z = -1;
    if (!__atomic_compare_exchange_n(&cs->LockCount, &z, 0, false, __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED))
        return 0;
    cs->OwningThread = me;
    cs->RecursionCount = 1;
    return 1;
}

DLLEXPORT NTSTATUS NTAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    HANDLE me = current_tid();
    if (cs->OwningThread == me) {
        cs->RecursionCount++;
        return STATUS_SUCCESS;
    }
    LONG c = -1;
    if (!__atomic_compare_exchange_n(&cs->LockCount, &c, 0, false, __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED)) {
        if (c != 1)
            c = __atomic_exchange_n(&cs->LockCount, 1, __ATOMIC_ACQUIRE);
        while (c != -1) {
            sc(SYS_FUTEX, (int64_t)&cs->LockCount, FUTEX_WAIT, 1, 0);
            c = __atomic_exchange_n(&cs->LockCount, 1, __ATOMIC_ACQUIRE);
        }
    }
    cs->OwningThread = me;
    cs->RecursionCount = 1;
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    if (--cs->RecursionCount > 0)
        return STATUS_SUCCESS;
    cs->OwningThread = NULL;
    if (__atomic_exchange_n(&cs->LockCount, -1, __ATOMIC_RELEASE) == 1)
        sc(SYS_FUTEX, (int64_t)&cs->LockCount, FUTEX_WAKE, 1, 0);
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ SRW locks,
 * condition variables (Vista+; mingw's libstdc++ and winpthreads use them).
 *
 * Both are one pointer-sized word, zero = initial state, as on Windows.
 * SRW lock: the low 32 bits are the futex word (0 free, SRW_WRITER held
 * exclusively, else the number of readers), the high 32 bits count
 * sleeping threads. Readers may starve a writer (no fairness).
 * Condition variable: the low 32 bits are a wake sequence number. */

#define SRW_WRITER 0x80000000u

typedef struct { volatile uint32_t state, waiters; } nova_srw;
typedef struct { volatile uint32_t seq, pad; } nova_cv;

/* Futex wait with an NT timeout (NULL = forever, negative = relative 100ns
 * units; absolute times are treated as relative). -110 on timeout. */
static int64_t futex_wait_nt(volatile uint32_t *w, uint32_t v, const LARGE_INTEGER *timeout)
{
    int64_t ms = 0;
    if (timeout) {
        int64_t t = timeout->QuadPart < 0 ? -timeout->QuadPart : timeout->QuadPart;
        ms = (t + 9999) / 10000;
        if (ms == 0)
            return -110;
    }
    return sc(SYS_FUTEX, (int64_t)w, FUTEX_WAIT, v, ms);
}

DLLEXPORT void NTAPI RtlInitializeSRWLock(PVOID l) { *(volatile uint64_t *)l = 0; }

DLLEXPORT BOOLEAN NTAPI RtlTryAcquireSRWLockExclusive(PVOID l)
{
    uint32_t z = 0;
    return __atomic_compare_exchange_n(&((nova_srw *)l)->state, &z, SRW_WRITER, false,
                                       __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

DLLEXPORT BOOLEAN NTAPI RtlTryAcquireSRWLockShared(PVOID l)
{
    nova_srw *s = l;
    uint32_t v = __atomic_load_n(&s->state, __ATOMIC_SEQ_CST);
    while (!(v & SRW_WRITER))
        if (__atomic_compare_exchange_n(&s->state, &v, v + 1, false, __ATOMIC_SEQ_CST,
                                        __ATOMIC_SEQ_CST))
            return 1;
    return 0;
}

DLLEXPORT void NTAPI RtlAcquireSRWLockExclusive(PVOID l)
{
    nova_srw *s = l;
    while (!RtlTryAcquireSRWLockExclusive(l)) {
        __atomic_add_fetch(&s->waiters, 1, __ATOMIC_SEQ_CST);
        uint32_t v = __atomic_load_n(&s->state, __ATOMIC_SEQ_CST);
        if (v)
            sc(SYS_FUTEX, (int64_t)&s->state, FUTEX_WAIT, v, 0);
        __atomic_sub_fetch(&s->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

DLLEXPORT void NTAPI RtlAcquireSRWLockShared(PVOID l)
{
    nova_srw *s = l;
    while (!RtlTryAcquireSRWLockShared(l)) {
        __atomic_add_fetch(&s->waiters, 1, __ATOMIC_SEQ_CST);
        uint32_t v = __atomic_load_n(&s->state, __ATOMIC_SEQ_CST);
        if (v & SRW_WRITER)
            sc(SYS_FUTEX, (int64_t)&s->state, FUTEX_WAIT, v, 0);
        __atomic_sub_fetch(&s->waiters, 1, __ATOMIC_SEQ_CST);
    }
}

static void srw_wake(nova_srw *s)
{
    if (__atomic_load_n(&s->waiters, __ATOMIC_SEQ_CST))
        sc(SYS_FUTEX, (int64_t)&s->state, FUTEX_WAKE, 0x7FFFFFFF, 0);
}

DLLEXPORT void NTAPI RtlReleaseSRWLockExclusive(PVOID l)
{
    __atomic_store_n(&((nova_srw *)l)->state, 0, __ATOMIC_SEQ_CST);
    srw_wake(l);
}

DLLEXPORT void NTAPI RtlReleaseSRWLockShared(PVOID l)
{
    if (__atomic_sub_fetch(&((nova_srw *)l)->state, 1, __ATOMIC_SEQ_CST) == 0)
        srw_wake(l);
}

DLLEXPORT void NTAPI RtlInitializeConditionVariable(PVOID cv) { *(volatile uint64_t *)cv = 0; }

DLLEXPORT void NTAPI RtlWakeConditionVariable(PVOID cv)
{
    nova_cv *c = cv;
    __atomic_add_fetch(&c->seq, 1, __ATOMIC_SEQ_CST);
    sc(SYS_FUTEX, (int64_t)&c->seq, FUTEX_WAKE, 1, 0);
}

DLLEXPORT void NTAPI RtlWakeAllConditionVariable(PVOID cv)
{
    nova_cv *c = cv;
    __atomic_add_fetch(&c->seq, 1, __ATOMIC_SEQ_CST);
    sc(SYS_FUTEX, (int64_t)&c->seq, FUTEX_WAKE, 0x7FFFFFFF, 0);
}

/* The lock is released and taken again around the wait (a recursively
 * held critical section is fully released, as on Windows). */
DLLEXPORT NTSTATUS NTAPI RtlSleepConditionVariableCS(PVOID cv, RTL_CRITICAL_SECTION *cs,
                                                     const LARGE_INTEGER *timeout)
{
    nova_cv *c = cv;
    uint32_t seq = __atomic_load_n(&c->seq, __ATOMIC_SEQ_CST);
    LONG depth = cs->RecursionCount;
    cs->RecursionCount = 1;
    RtlLeaveCriticalSection(cs);
    int64_t r = futex_wait_nt(&c->seq, seq, timeout);
    RtlEnterCriticalSection(cs);
    cs->RecursionCount = depth;
    return r == -110 ? STATUS_TIMEOUT : STATUS_SUCCESS;
}

#define CONDITION_VARIABLE_LOCKMODE_SHARED 1

DLLEXPORT NTSTATUS NTAPI RtlSleepConditionVariableSRW(PVOID cv, PVOID srw,
                                                      const LARGE_INTEGER *timeout, ULONG flags)
{
    nova_cv *c = cv;
    uint32_t seq = __atomic_load_n(&c->seq, __ATOMIC_SEQ_CST);
    bool shared = flags & CONDITION_VARIABLE_LOCKMODE_SHARED;
    if (shared)
        RtlReleaseSRWLockShared(srw);
    else
        RtlReleaseSRWLockExclusive(srw);
    int64_t r = futex_wait_nt(&c->seq, seq, timeout);
    if (shared)
        RtlAcquireSRWLockShared(srw);
    else
        RtlAcquireSRWLockExclusive(srw);
    return r == -110 ? STATUS_TIMEOUT : STATUS_SUCCESS;
}

/* ------------------------------------------------------------ bitmaps */

typedef struct { ULONG SizeOfBitMap; ULONG *Buffer; } RTL_BITMAP;

DLLEXPORT void NTAPI RtlInitializeBitMap(RTL_BITMAP *b, ULONG *buf, ULONG bits)
{
    b->SizeOfBitMap = bits;
    b->Buffer = buf;
}

static int bit_get(const RTL_BITMAP *b, ULONG i) { return (b->Buffer[i / 32] >> (i % 32)) & 1; }

DLLEXPORT void NTAPI RtlSetBits(RTL_BITMAP *b, ULONG start, ULONG count)
{
    for (ULONG i = start; i < start + count && i < b->SizeOfBitMap; i++)
        b->Buffer[i / 32] |= 1u << (i % 32);
}

DLLEXPORT void NTAPI RtlClearBits(RTL_BITMAP *b, ULONG start, ULONG count)
{
    for (ULONG i = start; i < start + count && i < b->SizeOfBitMap; i++)
        b->Buffer[i / 32] &= ~(1u << (i % 32));
}

DLLEXPORT BOOLEAN NTAPI RtlAreBitsSet(const RTL_BITMAP *b, ULONG start, ULONG count)
{
    if (start + count > b->SizeOfBitMap || start + count < start)
        return 0;
    for (ULONG i = start; i < start + count; i++)
        if (!bit_get(b, i))
            return 0;
    return 1;
}

DLLEXPORT BOOLEAN NTAPI RtlAreBitsClear(const RTL_BITMAP *b, ULONG start, ULONG count)
{
    if (start + count > b->SizeOfBitMap || start + count < start)
        return 0;
    for (ULONG i = start; i < start + count; i++)
        if (bit_get(b, i))
            return 0;
    return 1;
}

/* ------------------------------------------------------------ time
 *
 * There is no RTC driver yet: the clock starts at 2026-01-01 00:00:00 UTC
 * at boot (the same convention as the mlibc port). System time is in
 * 100 ns units since 1601-01-01. */

#define SECS_1601_TO_1970 11644473600ull
#define NOVA_EPOCH_1970   1767225600ull              /* 2026-01-01 */

DLLEXPORT NTSTATUS NTAPI NtQuerySystemTime(LARGE_INTEGER *t)
{
    uint64_t ms = (uint64_t)sc(SYS_UPTIME, 0, 0, 0, 0);
    t->QuadPart = (int64_t)((SECS_1601_TO_1970 + NOVA_EPOCH_1970) * 10000000ull + ms * 10000ull);
    return STATUS_SUCCESS;
}

DLLEXPORT BOOLEAN NTAPI RtlTimeToSecondsSince1970(const LARGE_INTEGER *t, ULONG *secs)
{
    uint64_t s = (uint64_t)t->QuadPart / 10000000ull;
    if (s < SECS_1601_TO_1970 || s - SECS_1601_TO_1970 > 0xFFFFFFFFull)
        return 0;
    *secs = (ULONG)(s - SECS_1601_TO_1970);
    return 1;
}

DLLEXPORT void NTAPI RtlSecondsSince1970ToTime(ULONG secs, LARGE_INTEGER *t)
{
    t->QuadPart = (int64_t)((secs + SECS_1601_TO_1970) * 10000000ull);
}

/* ------------------------------------------------------------ misc */

DLLEXPORT NTSTATUS NTAPI LdrAddRefDll(ULONG flags, HMODULE module)
{
    (void)flags; (void)module;
    return STATUS_SUCCESS;                           /* DLLs are never unloaded */
}


/* The image that contains pc (msvcrt uses it to find its own module). */
PVOID nova_module_base(int i);
DLLEXPORT PVOID NTAPI RtlPcToFileHeader(PVOID pc, PVOID *base)
{
    *base = NULL;
    for (int i = 0;; i++) {
        BYTE *b = nova_module_base(i);
        if (!b)
            break;
        ULONG size = *(ULONG *)(b + *(ULONG *)(b + 0x3C) + 24 + 56);
        if ((BYTE *)pc >= b && (BYTE *)pc < b + size) {
            *base = b;
            break;
        }
    }
    return *base;
}

/* ------------------------------------------------------------ files
 *
 * File handles wrap NovaOS file descriptors. Paths: the NT form
 * "\??\C:\dir\file" or a DOS path "C:\dir\file" / "\dir\file" / "file"
 * (relative to the current directory, always C:\). Drive C: is the root
 * of the NovaOS VFS: C:\disk0\x.txt = /disk0/x.txt, C:\apps = /apps. */

typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService;
} OBJECT_ATTRIBUTES;

#define STATUS_END_OF_FILE           ((NTSTATUS)0xC0000011)
#define STATUS_ACCESS_DENIED         ((NTSTATUS)0xC0000022)
#define STATUS_OBJECT_NAME_INVALID   ((NTSTATUS)0xC0000033)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003A)
#define STATUS_DISK_FULL             ((NTSTATUS)0xC000007F)
#define STATUS_MEDIA_WRITE_PROTECTED ((NTSTATUS)0xC00000A2)
#define STATUS_FILE_IS_A_DIRECTORY   ((NTSTATUS)0xC00000BA)
#define STATUS_NOT_A_DIRECTORY       ((NTSTATUS)0xC0000103)
#define STATUS_DIRECTORY_NOT_EMPTY   ((NTSTATUS)0xC0000101)
#define STATUS_NOT_SUPPORTED         ((NTSTATUS)0xC00000BB)

#define FILE_SUPERSEDE    0
#define FILE_OPEN         1
#define FILE_CREATE       2
#define FILE_OPEN_IF      3
#define FILE_OVERWRITE    4
#define FILE_OVERWRITE_IF 5
#define FILE_DIRECTORY_FILE     0x01
#define FILE_NON_DIRECTORY_FILE 0x40
#define FILE_DELETE_ON_CLOSE    0x1000
#define GENERIC_READ   0x80000000u
#define GENERIC_WRITE  0x40000000u
#define FILE_READ_DATA   0x0001
#define FILE_WRITE_DATA  0x0002
#define FILE_APPEND_DATA 0x0004

struct nova_stat_k { uint64_t size; uint32_t is_dir, readonly; };
struct nova_dirent_k { char name[128]; uint64_t size; uint32_t is_dir; };

struct nova_file {
    int fd;                             /* -1 for an open directory */
    bool append, delete_on_close;
    char path[256];
};

static NTSTATUS file_status(int64_t r)
{
    switch (-r) {
    case 2:  return STATUS_OBJECT_NAME_NOT_FOUND;    /* ENOENT */
    case 13: return STATUS_ACCESS_DENIED;            /* EACCES */
    case 17: return STATUS_OBJECT_NAME_COLLISION;    /* EEXIST */
    case 20: return STATUS_NOT_A_DIRECTORY;          /* ENOTDIR */
    case 21: return STATUS_FILE_IS_A_DIRECTORY;      /* EISDIR */
    case 28: return STATUS_DISK_FULL;                /* ENOSPC */
    case 30: return STATUS_MEDIA_WRITE_PROTECTED;    /* EROFS */
    case 39: return STATUS_DIRECTORY_NOT_EMPTY;      /* ENOTEMPTY */
    default: return errno_status(r);
    }
}

/* Read/write errors: EACCES there means a range locked by another open. */
#define STATUS_FILE_LOCK_CONFLICT ((NTSTATUS)0xC0000054)
static NTSTATUS io_status(int64_t r)
{
    return r == -13 ? STATUS_FILE_LOCK_CONFLICT : file_status(r);
}

/* The current directory as a NovaOS path ("/" = C:\). */
static char cwd[256] = "/";
static volatile int cwd_lock;

/* Removes "." and ".." components of an absolute NovaOS path in place. */
static void normalize_path(char *p)
{
    char *out = p;
    const char *in = p;
    while (*in) {
        while (*in == '/')
            in++;
        const char *seg = in;
        while (*in && *in != '/')
            in++;
        size_t len = (size_t)(in - seg);
        if (!len || (len == 1 && seg[0] == '.'))
            continue;
        if (len == 2 && seg[0] == '.' && seg[1] == '.') {
            while (out > p && *--out != '/')
                ;
            continue;
        }
        *out++ = '/';
        for (size_t k = 0; k < len; k++)
            *out++ = seg[k];
    }
    if (out == p)
        *out++ = '/';
    *out = 0;
}

/* DOS or NT path (UTF-16) -> NovaOS path. Relative paths start at the
 * current directory; "." and ".." are resolved. */
DLLEXPORT NTSTATUS NTAPI NovaDosPathToNova(const uint16_t *w, ULONG wlen, char *out, ULONG size)
{
    ULONG i = 0, n = 0;
    if (wlen >= 4 && w[0] == '\\' && w[1] == '?' && w[2] == '?' && w[3] == '\\')
        i = 4;                                       /* \??\ */
    if (wlen - i >= 2 && w[i + 1] == ':') {
        if ((w[i] | 0x20) != 'c')
            return STATUS_OBJECT_PATH_NOT_FOUND;     /* only drive C: exists */
        i += 2;
    }
    if (i >= wlen || (w[i] != '\\' && w[i] != '/')) {   /* relative to the current dir */
        lock(&cwd_lock);
        for (const char *c = cwd; *c && n + 2 < size; c++)
            out[n++] = *c;
        unlock(&cwd_lock);
        if (out[n - 1] != '/')
            out[n++] = '/';
    }
    for (; i < wlen && w[i]; i++) {
        if (n + 2 >= size)
            return STATUS_OBJECT_NAME_INVALID;
        uint16_t c = w[i];
        if (c >= 0x80 || c < 0x20 || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|')
            return STATUS_OBJECT_NAME_INVALID;
        c = c == '\\' ? '/' : c;
        if (c == '/' && n && out[n - 1] == '/')
            continue;                                /* collapse "\\" */
        out[n++] = (char)c;
    }
    while (n > 1 && out[n - 1] == '/')
        n--;
    out[n] = 0;
    normalize_path(out);
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NovaSetCurrentDirectory(const uint16_t *w, ULONG wlen)
{
    char path[256];
    NTSTATUS st = NovaDosPathToNova(w, wlen, path, sizeof(path));
    if (st)
        return st;
    struct nova_stat_k ks;
    int64_t r = sc(SYS_STAT, (int64_t)path, (int64_t)&ks, 0, 0);
    if (r < 0)
        return file_status(r);
    if (!ks.is_dir)
        return STATUS_NOT_A_DIRECTORY;
    lock(&cwd_lock);
    memcpy(cwd, path, strlen(path) + 1);
    unlock(&cwd_lock);
    return STATUS_SUCCESS;
}

/* The current directory as "C:\dir" (no trailing backslash, except C:\). */
DLLEXPORT ULONG NTAPI NovaGetCurrentDirectory(uint16_t *buf, ULONG size)
{
    char c[256];
    lock(&cwd_lock);
    memcpy(c, cwd, strlen(cwd) + 1);
    unlock(&cwd_lock);
    ULONG n = (ULONG)strlen(c) + 2;                  /* "C:" + path */
    if (size < n + 1)
        return n + 1;
    buf[0] = 'C';
    buf[1] = ':';
    for (ULONG i = 0; c[i]; i++)
        buf[2 + i] = c[i] == '/' ? '\\' : (uint16_t)c[i];
    buf[n] = 0;
    return n;
}

static NTSTATUS oa_path(OBJECT_ATTRIBUTES *oa, char *out)
{
    if (!oa || !oa->ObjectName || oa->RootDirectory)
        return STATUS_OBJECT_NAME_INVALID;           /* relative-to-handle: not yet */
    return NovaDosPathToNova(oa->ObjectName->Buffer, oa->ObjectName->Length / 2, out, 256);
}

void nova_file_close(void *obj);
void nova_file_close(void *obj)
{
    struct nova_file *f = obj;
    if (f->fd >= 0)
        sc(SYS_CLOSE, f->fd, 0, 0, 0);
    if (f->delete_on_close)
        sc(SYS_UNLINK, (int64_t)f->path, 0, 0, 0);
    RtlFreeHeap(peb->ProcessHeap, 0, f);
}

DLLEXPORT NTSTATUS NTAPI NtCreateFile(HANDLE *out, ULONG access, OBJECT_ATTRIBUTES *oa,
                                      IO_STATUS_BLOCK *io, LARGE_INTEGER *alloc, ULONG attrs,
                                      ULONG share, ULONG disposition, ULONG options, PVOID ea,
                                      ULONG ealen)
{
    (void)alloc; (void)attrs; (void)share; (void)ea; (void)ealen;
    char path[256];
    NTSTATUS st = oa_path(oa, path);
    if (st)
        return io->u.Status = st;
    struct nova_stat_k ks;
    bool exists = sc(SYS_STAT, (int64_t)path, (int64_t)&ks, 0, 0) == 0;
    ULONG info = 1;                                  /* FILE_OPENED */

    if (options & FILE_DIRECTORY_FILE) {             /* open or create a directory */
        if (!exists) {
            if (disposition != FILE_CREATE && disposition != FILE_OPEN_IF)
                return io->u.Status = STATUS_OBJECT_NAME_NOT_FOUND;
            int64_t r = sc(SYS_MKDIR, (int64_t)path, 0, 0, 0);
            if (r < 0)
                return io->u.Status = file_status(r);
            info = 2;                                /* FILE_CREATED */
        } else if (!ks.is_dir) {
            return io->u.Status = STATUS_NOT_A_DIRECTORY;
        } else if (disposition == FILE_CREATE) {
            return io->u.Status = STATUS_OBJECT_NAME_COLLISION;
        }
    } else {
        if (exists && ks.is_dir) {
            if (options & FILE_NON_DIRECTORY_FILE)
                return io->u.Status = STATUS_FILE_IS_A_DIRECTORY;
        } else {
            if (exists && disposition == FILE_CREATE)
                return io->u.Status = STATUS_OBJECT_NAME_COLLISION;
            if (!exists && (disposition == FILE_OPEN || disposition == FILE_OVERWRITE))
                return io->u.Status = STATUS_OBJECT_NAME_NOT_FOUND;
        }
    }

    struct nova_file *f = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, sizeof(*f));
    if (!f)
        return io->u.Status = STATUS_NO_MEMORY;
    memcpy(f->path, path, strlen(path) + 1);
    f->fd = -1;
    f->delete_on_close = (options & FILE_DELETE_ON_CLOSE) != 0;
    if (!(exists && ks.is_dir) && !(options & FILE_DIRECTORY_FILE)) {
        bool rd = access & (GENERIC_READ | FILE_READ_DATA | 0x10000000u /* GENERIC_ALL */);
        bool wr = access & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA | 0x10000000u);
        int64_t flags = wr ? (rd ? 2 : 1) : 0;       /* O_RDWR / O_WRONLY / O_RDONLY */
        if (!exists)
            flags |= 0x40, info = 2;                 /* O_CREAT, FILE_CREATED */
        else if (disposition == FILE_SUPERSEDE || disposition == FILE_OVERWRITE ||
                 disposition == FILE_OVERWRITE_IF)
            flags |= 0x200, info = 3;                /* O_TRUNC, FILE_OVERWRITTEN */
        if (!exists && !wr)
            flags = (flags & ~3) | 1;                /* creating needs write access */
        f->append = (access & FILE_APPEND_DATA) && !(access & (FILE_WRITE_DATA | GENERIC_WRITE));
        int64_t fd = sc(SYS_OPEN, (int64_t)path, flags | (f->append ? 0x400 : 0), 0, 0);
        if (fd < 0) {
            RtlFreeHeap(peb->ProcessHeap, 0, f);
            return io->u.Status = file_status(fd);
        }
        f->fd = (int)fd;
    }
    HANDLE h = handle_new(H_FILE, f);
    if (!h) {
        nova_file_close(f);
        return io->u.Status = STATUS_INSUFFICIENT_RESOURCES;
    }
    *out = h;
    io->u.Status = STATUS_SUCCESS;
    io->Information = info;
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtOpenFile(HANDLE *out, ULONG access, OBJECT_ATTRIBUTES *oa,
                                    IO_STATUS_BLOCK *io, ULONG share, ULONG options)
{
    return NtCreateFile(out, access, oa, io, NULL, 0, share, FILE_OPEN, options, NULL, 0);
}

static struct nova_file *file_of(HANDLE h) { return handle_get(h, H_FILE); }

/* offset: NULL, or FILE_USE_FILE_POINTER_POSITION (-2), or an absolute offset. */
static NTSTATUS file_seek_to(struct nova_file *f, LARGE_INTEGER *offset)
{
    if (!offset || offset->QuadPart == -2)
        return STATUS_SUCCESS;
    if (offset->QuadPart == -1)                      /* FILE_WRITE_TO_END_OF_FILE */
        return sc(SYS_SEEK, f->fd, 0, 2, 0) < 0 ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
    return sc(SYS_SEEK, f->fd, offset->QuadPart, 0, 0) < 0 ? STATUS_INVALID_PARAMETER
                                                           : STATUS_SUCCESS;
}

/* Console input (the kernel's line discipline, fd 0). Like the Windows
 * console: in line mode Enter gives "\r\n" and a line starting with
 * Ctrl+Z (0x1A) reads as end of file; in raw mode Enter gives "\r".
 * Programs started with "run" (not the console's foreground) read end of
 * file at once. */
static char console_owed;            /* '\n' of a "\r\n" that did not fit */

static NTSTATUS console_read(void *buf, ULONG len, ULONG_PTR *got)
{
    char *out = buf;
    *got = 0;
    if (!len)
        return STATUS_SUCCESS;
    if (console_owed) {
        out[0] = console_owed;
        console_owed = 0;
        *got = 1;
        return STATUS_SUCCESS;
    }
    bool line = sc(SYS_CONSOLE, CONSOLE_GETMODE, 0, 0, 0) & 1;
    char tmp[512];
    ULONG want = len > 1 ? len - 1 : 1;          /* room for the '\r' of "\r\n" */
    if (want > sizeof(tmp))
        want = sizeof(tmp);
    int64_t r = sc(SYS_READ, 0, (int64_t)tmp, want, 0);
    if (r < 0)
        return STATUS_INVALID_HANDLE;
    if (r == 0 || (line && tmp[0] == 0x1A))
        return STATUS_END_OF_FILE;
    ULONG n = 0;
    for (int64_t i = 0; i < r; i++) {
        if (tmp[i] == '\n') {
            out[n++] = '\r';
            if (!line)
                continue;
            if (n < len)
                out[n++] = '\n';
            else
                console_owed = '\n';
        } else {
            out[n++] = tmp[i];
        }
    }
    *got = n;
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtReadFile(HANDLE h, HANDLE event, PVOID apc, PVOID apc_ctx,
                                    IO_STATUS_BLOCK *io, void *buf, ULONG len,
                                    LARGE_INTEGER *offset, PULONG key)
{
    (void)event; (void)apc; (void)apc_ctx; (void)key;
    io->Information = 0;
    if (h == NOVA_HANDLE_STDIN)
        return io->u.Status = console_read(buf, len, &io->Information);
    struct nova_file *f = file_of(h);
    if (!f)
        return io->u.Status = STATUS_INVALID_HANDLE;
    if (f->fd < 0)
        return io->u.Status = STATUS_FILE_IS_A_DIRECTORY;
    NTSTATUS st = file_seek_to(f, offset);
    if (st)
        return io->u.Status = st;
    int64_t r = sc(SYS_READ, f->fd, (int64_t)buf, len, 0);
    if (r < 0)
        return io->u.Status = io_status(r);
    io->Information = (ULONG_PTR)r;
    if (r == 0 && len)
        return io->u.Status = STATUS_END_OF_FILE;
    return io->u.Status = STATUS_SUCCESS;
}

static NTSTATUS file_write(HANDLE h, IO_STATUS_BLOCK *io, const void *buf, ULONG len,
                           LARGE_INTEGER *offset)
{
    io->Information = 0;
    struct nova_file *f = file_of(h);
    if (!f)
        return io->u.Status = STATUS_INVALID_HANDLE;
    if (f->fd < 0)
        return io->u.Status = STATUS_FILE_IS_A_DIRECTORY;
    NTSTATUS st = file_seek_to(f, offset);
    if (st)
        return io->u.Status = st;
    ULONG done = 0;
    while (done < len) {
        int64_t r = sc(SYS_WRITE, f->fd, (int64_t)((const char *)buf + done), len - done, 0);
        if (r < 0) {
            io->Information = done;
            return io->u.Status = io_status(r);
        }
        if (r == 0)
            break;
        done += (ULONG)r;
    }
    io->Information = done;
    return io->u.Status = done == len ? STATUS_SUCCESS : STATUS_DISK_FULL;
}

typedef struct {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime;
    ULONG FileAttributes;
} FILE_BASIC_INFORMATION;

typedef struct {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
} FILE_STANDARD_INFORMATION;

#define FILE_ATTRIBUTE_READONLY  0x01
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_ARCHIVE   0x20

static ULONG attributes_of(const struct nova_stat_k *ks)
{
    return (ks->is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE) |
           (ks->readonly ? FILE_ATTRIBUTE_READONLY : 0);
}

/* FAT32 times are not passed up by the VFS yet: every time is boot time. */
static void fill_basic(FILE_BASIC_INFORMATION *b, const struct nova_stat_k *ks)
{
    LARGE_INTEGER now;
    NtQuerySystemTime(&now);
    b->CreationTime = b->LastAccessTime = b->LastWriteTime = b->ChangeTime = now;
    b->FileAttributes = attributes_of(ks);
}

DLLEXPORT NTSTATUS NTAPI NtQueryAttributesFile(OBJECT_ATTRIBUTES *oa, FILE_BASIC_INFORMATION *b)
{
    char path[256];
    NTSTATUS st = oa_path(oa, path);
    if (st)
        return st;
    struct nova_stat_k ks;
    int64_t r = sc(SYS_STAT, (int64_t)path, (int64_t)&ks, 0, 0);
    if (r < 0)
        return file_status(r);
    fill_basic(b, &ks);
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtQueryInformationFile(HANDLE h, IO_STATUS_BLOCK *io, PVOID info,
                                                ULONG len, ULONG cls)
{
    io->Information = 0;
    struct nova_file *f = file_of(h);
    if (!f)
        return io->u.Status = STATUS_INVALID_HANDLE;
    struct nova_stat_k ks;
    int64_t r = sc(SYS_STAT, (int64_t)f->path, (int64_t)&ks, 0, 0);
    if (r < 0)
        return io->u.Status = file_status(r);
    switch (cls) {
    case 4: {                                        /* FileBasicInformation */
        if (len < sizeof(FILE_BASIC_INFORMATION))
            return io->u.Status = STATUS_INFO_LENGTH_MISMATCH;
        fill_basic(info, &ks);
        io->Information = sizeof(FILE_BASIC_INFORMATION);
        break;
    }
    case 5: {                                        /* FileStandardInformation */
        if (len < sizeof(FILE_STANDARD_INFORMATION))
            return io->u.Status = STATUS_INFO_LENGTH_MISMATCH;
        FILE_STANDARD_INFORMATION *si = info;
        memset(si, 0, sizeof(*si));
        si->EndOfFile.QuadPart = (int64_t)ks.size;
        si->AllocationSize.QuadPart = (int64_t)((ks.size + 4095) & ~4095ull);
        si->NumberOfLinks = 1;
        si->DeletePending = f->delete_on_close;
        si->Directory = ks.is_dir != 0;
        io->Information = sizeof(*si);
        break;
    }
    case 14: {                                       /* FilePositionInformation */
        if (len < 8)
            return io->u.Status = STATUS_INFO_LENGTH_MISMATCH;
        int64_t pos = f->fd >= 0 ? sc(SYS_SEEK, f->fd, 0, 1, 0) : 0;
        if (pos < 0)
            return io->u.Status = file_status(pos);
        ((LARGE_INTEGER *)info)->QuadPart = pos;
        io->Information = 8;
        break;
    }
    default:
        return io->u.Status = STATUS_NOT_IMPLEMENTED;
    }
    return io->u.Status = STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtSetInformationFile(HANDLE h, IO_STATUS_BLOCK *io, PVOID info,
                                              ULONG len, ULONG cls)
{
    io->Information = 0;
    struct nova_file *f = file_of(h);
    if (!f)
        return io->u.Status = STATUS_INVALID_HANDLE;
    switch (cls) {
    case 13:                                         /* FileDispositionInformation */
        if (len < 1)
            return io->u.Status = STATUS_INFO_LENGTH_MISMATCH;
        f->delete_on_close = *(BOOLEAN *)info != 0;
        return io->u.Status = STATUS_SUCCESS;
    case 14: {                                       /* FilePositionInformation */
        if (len < 8 || f->fd < 0)
            return io->u.Status = STATUS_INVALID_PARAMETER;
        int64_t r = sc(SYS_SEEK, f->fd, ((LARGE_INTEGER *)info)->QuadPart, 0, 0);
        return io->u.Status = r < 0 ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
    }
    case 19:                                         /* FileAllocationInformation */
        return io->u.Status = STATUS_SUCCESS;        /* FAT allocates on write */
    case 20: {                                       /* FileEndOfFileInformation */
        if (len < 8 || f->fd < 0 || ((LARGE_INTEGER *)info)->QuadPart < 0)
            return io->u.Status = STATUS_INVALID_PARAMETER;
        int64_t r = sc(SYS_FTRUNCATE, f->fd, ((LARGE_INTEGER *)info)->QuadPart, 0, 0);
        return io->u.Status = r < 0 ? file_status(r) : STATUS_SUCCESS;
    }
    default:
        return io->u.Status = STATUS_NOT_IMPLEMENTED;
    }
}

DLLEXPORT NTSTATUS NTAPI NtDeleteFile(OBJECT_ATTRIBUTES *oa)
{
    char path[256];
    NTSTATUS st = oa_path(oa, path);
    if (st)
        return st;
    int64_t r = sc(SYS_UNLINK, (int64_t)path, 0, 0, 0);
    return r < 0 ? file_status(r) : STATUS_SUCCESS;
}

/* Directory listing for kernel32's FindFirstFile (NovaOS-specific: the
 * NT NtQueryDirectoryFile interface is not implemented). */
DLLEXPORT NTSTATUS NTAPI NovaQueryDirectory(const char *path, ULONG index, char *name,
                                            ULONG name_size, uint64_t *size, BOOLEAN *is_dir)
{
    struct nova_dirent_k d;
    int64_t r = sc(SYS_READDIR, (int64_t)path, index, (int64_t)&d, 0);
    if (r < 0)
        return r == -2 ? STATUS_NO_MORE_ENTRIES : file_status(r);
    size_t n = strlen(d.name);
    if (n + 1 > name_size)
        return STATUS_OBJECT_NAME_INVALID;
    memcpy(name, d.name, n + 1);
    *size = d.size;
    *is_dir = d.is_dir != 0;
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NovaQueryAttributes(const char *path, ULONG *attrs, uint64_t *size)
{
    struct nova_stat_k ks;
    int64_t r = sc(SYS_STAT, (int64_t)path, (int64_t)&ks, 0, 0);
    if (r < 0)
        return file_status(r);
    *attrs = attributes_of(&ks);
    *size = ks.size;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ sections
 *
 * File mappings (CreateFileMapping / MapViewOfFile). NovaOS has no shared
 * file mappings in the kernel, so a view of a file is a private copy: it
 * is read from the file when mapped and written back by
 * FlushViewOfFile / UnmapViewOfFile (writable views). Two views of one
 * file, or a view and ReadFile/WriteFile, do not see each other's changes
 * until then. A section without a file (pagefile-backed) is one block of
 * memory that every view shares, as on Windows. */

#define SEC_PAGE_RW(p) ((p) == PAGE_READWRITE || (p) == PAGE_EXECUTE_READWRITE || \
                        (p) == PAGE_WRITECOPY || (p) == PAGE_EXECUTE_WRITECOPY)

struct nova_section {
    int fd;                              /* own descriptor of the file, or -1 */
    uint64_t size;
    ULONG protect;
    uint8_t *anon;                       /* memory of a pagefile-backed section */
    int views;
    bool closed;
};

#define MAX_VIEWS 64
static struct { uint8_t *base; SIZE_T size; struct nova_section *s; uint64_t offset; bool writable; } views[MAX_VIEWS];
static volatile int view_lock;

static void section_free_if_unused(struct nova_section *sec)
{
    if (!sec->closed || sec->views)
        return;
    if (sec->fd >= 0)
        sc(SYS_CLOSE, sec->fd, 0, 0, 0);
    if (sec->anon)
        vm_free(sec->anon);
    RtlFreeHeap(peb->ProcessHeap, 0, sec);
}

void nova_section_close(void *obj);
void nova_section_close(void *obj)
{
    struct nova_section *sec = obj;
    lock(&view_lock);
    sec->closed = true;
    section_free_if_unused(sec);
    unlock(&view_lock);
}

static int64_t fd_size(int fd)
{
    int64_t cur = sc(SYS_SEEK, fd, 0, 1, 0);
    int64_t end = sc(SYS_SEEK, fd, 0, 2, 0);
    if (cur >= 0)
        sc(SYS_SEEK, fd, cur, 0, 0);
    return end;
}

DLLEXPORT NTSTATUS NTAPI NtCreateSection(HANDLE *out, ULONG access, PVOID oa, LARGE_INTEGER *max_size,
                                         ULONG protect, ULONG attributes, HANDLE file)
{
    (void)access; (void)oa; (void)attributes;
    if (protect != PAGE_READONLY && protect != PAGE_EXECUTE_READ && !SEC_PAGE_RW(protect))
        return STATUS_INVALID_PAGE_PROTECTION;
    struct nova_section *sec = RtlAllocateHeap(peb->ProcessHeap, HEAP_ZERO_MEMORY, sizeof(*sec));
    if (!sec)
        return STATUS_NO_MEMORY;
    sec->fd = -1;
    sec->protect = protect;
    uint64_t want = max_size ? (uint64_t)max_size->QuadPart : 0;
    if (file) {
        struct nova_file *f = file_of(file);
        if (!f || f->fd < 0) {
            RtlFreeHeap(peb->ProcessHeap, 0, sec);
            return STATUS_INVALID_HANDLE;
        }
        bool rw = SEC_PAGE_RW(protect) && protect != PAGE_WRITECOPY && protect != PAGE_EXECUTE_WRITECOPY;
        int64_t fd = sc(SYS_OPEN, (int64_t)f->path, rw ? 2 : 0, 0, 0);
        if (fd < 0) {
            RtlFreeHeap(peb->ProcessHeap, 0, sec);
            return file_status(fd);
        }
        sec->fd = (int)fd;
        int64_t have = fd_size(sec->fd);
        if (!want)
            want = have > 0 ? (uint64_t)have : 0;
        if (!want) {                                  /* Windows: an empty file cannot be mapped */
            sc(SYS_CLOSE, sec->fd, 0, 0, 0);
            RtlFreeHeap(peb->ProcessHeap, 0, sec);
            return (NTSTATUS)0xC000011FL;            /* STATUS_MAPPED_FILE_SIZE_ZERO */
        }
        if (have >= 0 && want > (uint64_t)have) {
            if (!rw) {
                sc(SYS_CLOSE, sec->fd, 0, 0, 0);
                RtlFreeHeap(peb->ProcessHeap, 0, sec);
                return (NTSTATUS)0xC0000087L;        /* STATUS_SECTION_TOO_BIG */
            }
            static const uint8_t zeros[512];          /* the file grows to the section size */
            sc(SYS_SEEK, sec->fd, have, 0, 0);
            for (uint64_t left = want - (uint64_t)have; left;) {
                uint64_t k = left > sizeof(zeros) ? sizeof(zeros) : left;
                if (sc(SYS_WRITE, sec->fd, (int64_t)zeros, (int64_t)k, 0) != (int64_t)k)
                    break;
                left -= k;
            }
        }
    } else {
        if (!want) {
            RtlFreeHeap(peb->ProcessHeap, 0, sec);
            return STATUS_INVALID_PARAMETER;
        }
        sec->anon = vm_alloc(want);
        if (!sec->anon) {
            RtlFreeHeap(peb->ProcessHeap, 0, sec);
            return STATUS_NO_MEMORY;
        }
    }
    sec->size = want;
    *out = handle_new(H_SECTION, sec);
    if (!*out) {
        sec->closed = true;
        section_free_if_unused(sec);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

static void view_write_back(int i, uint64_t from, SIZE_T len)
{
    struct nova_section *s = views[i].s;
    if (!views[i].writable || s->fd < 0)
        return;
    if (from > views[i].size)
        return;
    if (from + len > views[i].size)
        len = views[i].size - from;
    uint64_t file_off = views[i].offset + from;
    if (file_off >= s->size)
        return;
    if (file_off + len > s->size)
        len = (SIZE_T)(s->size - file_off);
    sc(SYS_SEEK, s->fd, (int64_t)file_off, 0, 0);
    sc(SYS_WRITE, s->fd, (int64_t)(views[i].base + from), (int64_t)len, 0);
}

DLLEXPORT NTSTATUS NTAPI NtMapViewOfSection(HANDLE section, HANDLE process, PVOID *base, ULONG_PTR zero_bits,
                                            SIZE_T commit, LARGE_INTEGER *offset, SIZE_T *view_size,
                                            ULONG inherit, ULONG alloc_type, ULONG protect)
{
    (void)zero_bits; (void)commit; (void)inherit; (void)alloc_type;
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    struct nova_section *sec = handle_get(section, H_SECTION);
    if (!sec)
        return STATUS_INVALID_HANDLE;
    uint64_t off = offset ? (uint64_t)offset->QuadPart : 0;
    if (off & 0xFFFF)
        return (NTSTATUS)0xC0000220L;                /* STATUS_MAPPED_ALIGNMENT */
    if (off >= sec->size)
        return STATUS_INVALID_PARAMETER;
    SIZE_T len = view_size && *view_size ? *view_size : (SIZE_T)(sec->size - off);
    if (off + len > sec->size)
        return STATUS_INVALID_PARAMETER;
    if (*base)
        return STATUS_CONFLICTING_ADDRESSES;         /* MapViewOfFileEx at an address: no */
    bool writable = SEC_PAGE_RW(protect);
    uint8_t *p;
    if (sec->anon) {
        p = sec->anon + off;                          /* every view shares the memory */
    } else {
        p = vm_alloc(len);
        if (!p)
            return STATUS_NO_MEMORY;
        sc(SYS_SEEK, sec->fd, (int64_t)off, 0, 0);
        for (SIZE_T got = 0; got < len;) {
            int64_t r = sc(SYS_READ, sec->fd, (int64_t)(p + got), (int64_t)(len - got), 0);
            if (r <= 0)
                break;                                /* the rest stays zero */
            got += (SIZE_T)r;
        }
        if (!writable)
            sc(SYS_MPROTECT, (int64_t)p, (int64_t)((len + PAGE - 1) & ~(PAGE - 1)), PROT_R, 0);
    }
    lock(&view_lock);
    int i = 0;
    while (i < MAX_VIEWS && views[i].base)
        i++;
    if (i == MAX_VIEWS) {
        unlock(&view_lock);
        if (!sec->anon)
            vm_free(p);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    views[i].base = p;
    views[i].size = len;
    views[i].s = sec;
    views[i].offset = off;
    views[i].writable = writable && !sec->anon;
    sec->views++;
    unlock(&view_lock);
    *base = p;
    if (view_size)
        *view_size = len;
    return STATUS_SUCCESS;
}

static int view_index(const void *addr)
{
    for (int i = 0; i < MAX_VIEWS; i++)
        if (views[i].base && (const uint8_t *)addr >= views[i].base &&
            (const uint8_t *)addr < views[i].base + views[i].size)
            return i;
    return -1;
}

DLLEXPORT NTSTATUS NTAPI NtUnmapViewOfSection(HANDLE process, PVOID base)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    lock(&view_lock);
    int i = view_index(base);
    if (i < 0 || views[i].base != base) {
        unlock(&view_lock);
        return (NTSTATUS)0xC0000019L;                /* STATUS_NOT_MAPPED_VIEW */
    }
    view_write_back(i, 0, views[i].size);
    struct nova_section *sec = views[i].s;
    if (!sec->anon)
        vm_free(views[i].base);
    views[i].base = NULL;
    sec->views--;
    section_free_if_unused(sec);
    unlock(&view_lock);
    return STATUS_SUCCESS;
}

DLLEXPORT NTSTATUS NTAPI NtFlushVirtualMemory(HANDLE process, PVOID *base, SIZE_T *size,
                                              IO_STATUS_BLOCK *io)
{
    if (process != NtCurrentProcess())
        return STATUS_INVALID_HANDLE;
    lock(&view_lock);
    int i = view_index(*base);
    if (i < 0) {
        unlock(&view_lock);
        return (NTSTATUS)0xC0000019L;
    }
    uint64_t from = (uint64_t)((uint8_t *)*base - views[i].base);
    SIZE_T len = size && *size ? *size : views[i].size - from;
    view_write_back(i, from, len);
    unlock(&view_lock);
    if (io) {
        io->u.Status = STATUS_SUCCESS;
        io->Information = len;
    }
    return STATUS_SUCCESS;
}

/* Number of CPUs online (GetSystemInfo). */
/* Byte-range locks (SYS_LOCK, kernel semantics = Windows LockFileEx).
 * Synchronous only: event/APC arguments are ignored. */
DLLEXPORT NTSTATUS NTAPI NtLockFile(HANDLE h, HANDLE event, PVOID apc, PVOID apc_ctx,
                                    IO_STATUS_BLOCK *io, LARGE_INTEGER *offset,
                                    LARGE_INTEGER *length, ULONG key, BOOLEAN fail_immediately,
                                    BOOLEAN exclusive)
{
    (void)event; (void)apc; (void)apc_ctx; (void)key;
    struct nova_file *f = file_of(h);
    if (!f || f->fd < 0)
        return STATUS_INVALID_HANDLE;
    int64_t r = sc(SYS_LOCK, f->fd, offset->QuadPart, length->QuadPart,
                   (exclusive ? LOCK_EXCLUSIVE : 0) | (fail_immediately ? 0 : LOCK_WAIT));
    NTSTATUS st = r == 0 ? STATUS_SUCCESS : r == -11 ? (NTSTATUS)0xC0000055 /* LOCK_NOT_GRANTED */
                                                     : file_status(r);
    if (io) {
        io->u.Status = st;
        io->Information = 0;
    }
    return st;
}

DLLEXPORT NTSTATUS NTAPI NtUnlockFile(HANDLE h, IO_STATUS_BLOCK *io, LARGE_INTEGER *offset,
                                      LARGE_INTEGER *length, ULONG key)
{
    (void)key;
    struct nova_file *f = file_of(h);
    if (!f || f->fd < 0)
        return STATUS_INVALID_HANDLE;
    int64_t r = sc(SYS_LOCK, f->fd, offset->QuadPart, length->QuadPart, LOCK_UNLOCK);
    NTSTATUS st = r == 0 ? STATUS_SUCCESS : r == -2 ? (NTSTATUS)0xC000007E /* RANGE_NOT_LOCKED */
                                                    : file_status(r);
    if (io) {
        io->u.Status = st;
        io->Information = 0;
    }
    return st;
}

/* Console input control for kernel32 (SYS_CONSOLE: modes, key codes). */
DLLEXPORT int64_t NTAPI NovaConsole(ULONG op, ULONG arg, PVOID buf, ULONG n)
{
    return sc(SYS_CONSOLE, op, arg, (int64_t)buf, n);
}

DLLEXPORT ULONG NTAPI NovaCpuCount(void)
{
    int64_t n = sc(SYS_CPUCOUNT, 0, 0, 0, 0);
    return n > 0 ? (ULONG)n : 1;
}

/* MoveFile(Ex): a rename inside one file system (SYS_RENAME). Without
 * `replace`, an existing target is an error, as on Windows. */
DLLEXPORT NTSTATUS NTAPI NovaMoveFile(const uint16_t *from, ULONG from_len, const uint16_t *to,
                                      ULONG to_len, BOOLEAN replace)
{
    char a[256], b[256];
    NTSTATUS st = NovaDosPathToNova(from, from_len, a, sizeof(a));
    if (!st)
        st = NovaDosPathToNova(to, to_len, b, sizeof(b));
    if (st)
        return st;
    struct nova_stat_k ks;
    if (sc(SYS_STAT, (int64_t)a, (int64_t)&ks, 0, 0) < 0)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (!replace && sc(SYS_STAT, (int64_t)b, (int64_t)&ks, 0, 0) == 0)
        return STATUS_OBJECT_NAME_COLLISION;
    int64_t r = sc(SYS_RENAME, (int64_t)a, (int64_t)b, 0, 0);
    if (r == -18)
        return (NTSTATUS)0xC00000D4L;                /* STATUS_NOT_SAME_DEVICE */
    return r < 0 ? file_status(r) : STATUS_SUCCESS;
}
