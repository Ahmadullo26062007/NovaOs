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
 * Kernel objects of this process (so far: threads). Handle values are
 * multiples of 4 from 0x2000 up, like on Windows they are small numbers;
 * the console handles 0x1000-0x1002 and the pseudo handles -1/-2 are
 * separate. */

#define MAX_HANDLES 256
#define HANDLE_BASE 0x2000u
enum { H_FREE, H_THREAD };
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

/* timeout: NULL = infinite, negative = relative (100 ns units). */
DLLEXPORT NTSTATUS NTAPI NtWaitForSingleObject(HANDLE h, BOOLEAN alertable, LARGE_INTEGER *timeout)
{
    (void)alertable;
    struct nova_thread *t = handle_get(h, H_THREAD);
    if (!t)
        return STATUS_INVALID_HANDLE;
    int64_t ms = -1;
    if (timeout) {
        if (timeout->QuadPart > 0)
            return STATUS_NOT_IMPLEMENTED;           /* absolute time: no RTC */
        ms = (-timeout->QuadPart + 9999) / 10000;
    }
    int64_t start = sc(SYS_UPTIME, 0, 0, 0, 0);
    while (!__atomic_load_n(&t->done, __ATOMIC_ACQUIRE)) {
        int64_t left = 0;                            /* 0 = no timeout */
        if (ms >= 0) {
            left = ms - (sc(SYS_UPTIME, 0, 0, 0, 0) - start);
            if (left <= 0)
                return STATUS_TIMEOUT;
        }
        sc(SYS_FUTEX, (int64_t)&t->done, FUTEX_WAIT, 0, left);
    }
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
    if (type == H_THREAD) {
        ((struct nova_thread *)obj)->closed = 1;
        reap_threads();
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
    if (h == NtCurrentThread()) {
        teb = nova_teb();
        tbi->ExitStatus = STATUS_PENDING;
    } else {
        struct nova_thread *t = handle_get(h, H_THREAD);
        if (!t)
            return STATUS_INVALID_HANDLE;
        teb = t->teb;
        tbi->ExitStatus = __atomic_load_n(&t->done, __ATOMIC_ACQUIRE) ? t->exit_status
                                                                      : STATUS_PENDING;
    }
    tbi->TebBaseAddress = teb;
    tbi->ClientId = teb->ClientId;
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

DLLEXPORT NTSTATUS NTAPI NtQueryInformationFile(HANDLE h, IO_STATUS_BLOCK *io, PVOID info,
                                                ULONG len, ULONG cls)
{
    (void)h; (void)info; (void)len; (void)cls;
    io->u.Status = STATUS_NOT_IMPLEMENTED;
    io->Information = 0;
    return STATUS_NOT_IMPLEMENTED;                   /* no files on handles yet */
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
