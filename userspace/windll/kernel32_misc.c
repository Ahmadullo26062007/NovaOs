/* kernel32.dll, part 5 (Phase 9.5): what programs built with mingw-w64
 * need beyond the MSVC-style ones: VirtualQuery/VirtualProtect (mingw's
 * pseudo-relocation code), condition variables and SRW locks (libstdc++,
 * winpthreads), FormatMessage, Local/Global memory, GetThreadId. */
#include "nt.h"
#include <stdarg.h>

typedef uint16_t WCHAR;
typedef unsigned UINT;
DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
DLLIMPORT ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);
DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT PVOID NTAPI RtlReAllocateHeap(HANDLE, ULONG, PVOID, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT SIZE_T NTAPI RtlSizeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT NTSTATUS NTAPI NtQueryVirtualMemory(HANDLE, PVOID, ULONG, PVOID, SIZE_T, PSIZE_T);
DLLIMPORT NTSTATUS NTAPI NtProtectVirtualMemory(HANDLE, PVOID *, PSIZE_T, ULONG, ULONG *);
DLLIMPORT NTSTATUS NTAPI NtQueryInformationThread(HANDLE, ULONG, PVOID, ULONG, PULONG);
DLLIMPORT NTSTATUS NTAPI RtlSleepConditionVariableCS(PVOID, PVOID, const LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI RtlSleepConditionVariableSRW(PVOID, PVOID, const LARGE_INTEGER *, ULONG);
DLLIMPORT NTSTATUS NTAPI NtLockFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, LARGE_INTEGER *,
                                    LARGE_INTEGER *, ULONG, BOOLEAN, BOOLEAN);
DLLIMPORT NTSTATUS NTAPI NtUnlockFile(HANDLE, IO_STATUS_BLOCK *, LARGE_INTEGER *, LARGE_INTEGER *, ULONG);
DLLIMPORT size_t strlen(const char *);
DLLIMPORT void *memcpy(void *, const void *, size_t);

#define INFINITE 0xFFFFFFFF
#define ERROR_TIMEOUT 1460
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_MR_MID_NOT_FOUND 317

static BOOL status_ok(NTSTATUS s)
{
    if (NT_SUCCESS(s))
        return 1;
    RtlSetLastWin32Error(RtlNtStatusToDosError(s));
    return 0;
}

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }

/* ------------------------------------------------------------ memory */

SIZE_T WINAPI VirtualQuery(const void *addr, MEMORY_BASIC_INFORMATION *mbi, SIZE_T len)
{
    SIZE_T ret = 0;
    if (!status_ok(NtQueryVirtualMemory(NtCurrentProcess(), (PVOID)addr, 0, mbi, len, &ret)))
        return 0;
    return ret;
}

BOOL WINAPI VirtualProtect(PVOID addr, SIZE_T size, DWORD protect, DWORD *old)
{
    PVOID base = addr;
    SIZE_T len = size;
    ULONG o = 0;
    if (!status_ok(NtProtectVirtualMemory(NtCurrentProcess(), &base, &len, protect, &o)))
        return 0;
    if (old)
        *old = o;
    return 1;
}

/* Local and global memory: always fixed (LMEM_MOVEABLE handles are plain
 * pointers too, so LocalLock returns the pointer itself). */
#define LMEM_ZEROINIT 0x40

PVOID WINAPI LocalAlloc(UINT flags, SIZE_T bytes)
{
    PVOID p = RtlAllocateHeap(heap(), (flags & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0,
                              bytes ? bytes : 1);
    if (!p)
        RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
    return p;
}

PVOID WINAPI LocalFree(PVOID p)
{
    if (p && !RtlFreeHeap(heap(), 0, p)) {
        RtlSetLastWin32Error(ERROR_INVALID_HANDLE);
        return p;
    }
    return NULL;
}

PVOID WINAPI LocalReAlloc(PVOID p, SIZE_T bytes, UINT flags)
{
    PVOID n = RtlReAllocateHeap(heap(), (flags & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, p,
                                bytes ? bytes : 1);
    if (!n)
        RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
    return n;
}

SIZE_T WINAPI LocalSize(PVOID p) { return p ? RtlSizeHeap(heap(), 0, p) : 0; }
PVOID WINAPI LocalLock(PVOID p) { return p; }
BOOL WINAPI LocalUnlock(PVOID p) { (void)p; return 0; }

PVOID WINAPI GlobalAlloc(UINT flags, SIZE_T bytes) { return LocalAlloc(flags, bytes); }
PVOID WINAPI GlobalFree(PVOID p) { return LocalFree(p); }
PVOID WINAPI GlobalReAlloc(PVOID p, SIZE_T bytes, UINT flags) { return LocalReAlloc(p, bytes, flags); }
SIZE_T WINAPI GlobalSize(PVOID p) { return LocalSize(p); }
PVOID WINAPI GlobalLock(PVOID p) { return p; }
BOOL WINAPI GlobalUnlock(PVOID p) { (void)p; return 0; }

/* ------------------------------------------------------------ threads */

DWORD WINAPI GetThreadId(HANDLE h)
{
    THREAD_BASIC_INFORMATION tbi;
    if (!status_ok(NtQueryInformationThread(h, 0, &tbi, sizeof(tbi), NULL)))
        return 0;
    return (DWORD)(ULONG_PTR)tbi.ClientId.UniqueThread;
}

static const LARGE_INTEGER *ms_timeout(DWORD ms, LARGE_INTEGER *t)
{
    if (ms == INFINITE)
        return NULL;
    t->QuadPart = -(int64_t)ms * 10000;
    return t;
}

BOOL WINAPI SleepConditionVariableCS(PVOID cv, PVOID cs, DWORD ms)
{
    LARGE_INTEGER t;
    if (RtlSleepConditionVariableCS(cv, cs, ms_timeout(ms, &t)) == STATUS_TIMEOUT) {
        RtlSetLastWin32Error(ERROR_TIMEOUT);
        return 0;
    }
    return 1;
}

BOOL WINAPI SleepConditionVariableSRW(PVOID cv, PVOID srw, DWORD ms, ULONG flags)
{
    LARGE_INTEGER t;
    if (RtlSleepConditionVariableSRW(cv, srw, ms_timeout(ms, &t), flags) == STATUS_TIMEOUT) {
        RtlSetLastWin32Error(ERROR_TIMEOUT);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ code pages */

/* Every code page NovaOS knows (1252, 437, ASCII, Latin-1, UTF-8) is
 * single-byte or UTF-8: there are no DBCS lead bytes. */
BOOL WINAPI IsDBCSLeadByteEx(UINT cp, BYTE c) { (void)cp; (void)c; return 0; }
BOOL WINAPI IsDBCSLeadByte(BYTE c) { (void)c; return 0; }

/* ------------------------------------------------------------ FormatMessage */

#define FORMAT_MESSAGE_ALLOCATE_BUFFER 0x0100
#define FORMAT_MESSAGE_IGNORE_INSERTS  0x0200
#define FORMAT_MESSAGE_FROM_STRING     0x0400
#define FORMAT_MESSAGE_FROM_HMODULE    0x0800
#define FORMAT_MESSAGE_FROM_SYSTEM     0x1000
#define FORMAT_MESSAGE_ARGUMENT_ARRAY  0x2000
#define FORMAT_MESSAGE_MAX_WIDTH_MASK  0x00FF

static const struct { DWORD code; const char *text; } sys_messages[] = {
    { 0,    "The operation completed successfully.%r%n" },
    { 1,    "Incorrect function.%r%n" },
    { 2,    "The system cannot find the file specified.%r%n" },
    { 3,    "The system cannot find the path specified.%r%n" },
    { 5,    "Access is denied.%r%n" },
    { 6,    "The handle is invalid.%r%n" },
    { 8,    "Not enough memory resources are available to process this command.%r%n" },
    { 18,   "There are no more files.%r%n" },
    { 32,   "The process cannot access the file because it is being used by another process.%r%n" },
    { 80,   "The file exists.%r%n" },
    { 87,   "The parameter is incorrect.%r%n" },
    { 122,  "The data area passed to a system call is too small.%r%n" },
    { 126,  "The specified module could not be found.%r%n" },
    { 127,  "The specified procedure could not be found.%r%n" },
    { 145,  "The directory is not empty.%r%n" },
    { 183,  "Cannot create a file when that file already exists.%r%n" },
    { 193,  "%1 is not a valid Win32 application.%r%n" },
    { 487,  "Attempt to access invalid address.%r%n" },
    { 1460, "This operation returned because the timeout period expired.%r%n" },
    { 1812, "The specified image file did not contain a resource section.%r%n" },
    { 1813, "The specified resource type cannot be found in the image file.%r%n" },
    { 1814, "The specified resource name cannot be found in the image file.%r%n" },
};

struct outbuf { char *p; size_t n, cap; bool grow, overflow; };

static void put(struct outbuf *o, char c)
{
    if (o->n + 1 >= o->cap) {
        if (!o->grow) {
            o->overflow = 1;
            return;
        }
        size_t cap = o->cap ? o->cap * 2 : 128;
        char *p = o->p ? RtlReAllocateHeap(heap(), 0, o->p, cap) : RtlAllocateHeap(heap(), 0, cap);
        if (!p) {
            o->overflow = 1;
            return;
        }
        o->p = p;
        o->cap = cap;
    }
    o->p[o->n++] = c;
}

static void put_str(struct outbuf *o, const char *s)
{
    while (s && *s)
        put(o, *s++);
}

/* Inserts: %1..%99 take the n-th argument as a string (the "!fmt!" part,
 * if present, is honoured for the common d/u/x/s/S forms only). */
static void put_insert(struct outbuf *o, ULONG_PTR arg, const char *fmt, size_t flen, bool wide)
{
    char conv = flen ? fmt[flen - 1] : 's';
    if (conv == 's' || conv == 'S') {
        bool w = wide ? conv == 's' : conv == 'S';
        if (w) {
            for (const WCHAR *s = (const WCHAR *)arg; s && *s; s++)
                put(o, *s < 0x80 ? (char)*s : '?');
        } else {
            put_str(o, (const char *)arg);
        }
        return;
    }
    char tmp[24];
    int n = 0;
    uint64_t v = arg;
    bool neg = false;
    unsigned base = (conv == 'x' || conv == 'X') ? 16 : 10;
    if (conv == 'd' || conv == 'i') {
        int32_t sv = (int32_t)arg;
        neg = sv < 0;
        v = neg ? (uint64_t)(-(int64_t)sv) : (uint64_t)sv;
    } else if (!(flen >= 2 && fmt[flen - 2] == 'I')) {
        v = (uint32_t)arg;
    }
    do {
        unsigned d = v % base;
        tmp[n++] = (char)(d < 10 ? '0' + d : (conv == 'X' ? 'A' : 'a') + d - 10);
        v /= base;
    } while (v);
    if (neg)
        put(o, '-');
    while (n)
        put(o, tmp[--n]);
}

static DWORD format(DWORD flags, const char *src, va_list *va, bool wide, struct outbuf *o)
{
    const ULONG_PTR *array = (flags & FORMAT_MESSAGE_ARGUMENT_ARRAY) ? (const ULONG_PTR *)va : NULL;
    ULONG_PTR args[100];
    int have = 0;                                      /* va_list args fetched so far */
    for (const char *s = src; *s; s++) {
        if (*s != '%') {
            put(o, *s);
            continue;
        }
        s++;
        if (*s == 0)
            break;
        if (*s == '0')
            return 1;                                  /* %0: end, no newline */
        if (*s >= '1' && *s <= '9') {
            int n = *s - '0';
            if (s[1] >= '0' && s[1] <= '9')
                n = n * 10 + (*++s - '0');
            const char *fmt = "s";
            size_t flen = 1;
            if (s[1] == '!') {
                const char *e = s + 2;
                while (*e && *e != '!')
                    e++;
                fmt = s + 2;
                flen = (size_t)(e - fmt);
                s = *e ? e : e - 1;
            }
            if (flags & FORMAT_MESSAGE_IGNORE_INSERTS) {
                put(o, '%');
                char d[3] = { (char)('0' + n / 10), (char)('0' + n % 10), 0 };
                put_str(o, n >= 10 ? d : d + 1);
                continue;
            }
            if (!va)
                return 0;
            ULONG_PTR a;
            if (array) {
                a = array[n - 1];
            } else {
                while (have < n && have < 100)
                    args[have++] = va_arg(*va, ULONG_PTR);
                a = args[n - 1];
            }
            put_insert(o, a, fmt, flen, wide);
            continue;
        }
        switch (*s) {
        case 'n': put(o, '\r'); put(o, '\n'); break;
        case 'r': put(o, '\r'); break;
        case 't': put(o, '\t'); break;
        case 'b': put(o, ' '); break;
        default:  put(o, *s); break;                   /* %% %. %! */
        }
    }
    return 1;
}

static DWORD format_message(DWORD flags, const void *source, DWORD id, va_list *va, bool wide,
                            char **out)
{
    const char *src = NULL;
    char srcbuf[512];
    if (flags & FORMAT_MESSAGE_FROM_STRING) {
        if (wide) {
            const WCHAR *w = source;
            size_t i = 0;
            for (; w[i] && i + 1 < sizeof(srcbuf); i++)
                srcbuf[i] = w[i] < 0x80 ? (char)w[i] : '?';
            srcbuf[i] = 0;
            src = srcbuf;
        } else {
            src = source;
        }
    } else if (flags & FORMAT_MESSAGE_FROM_SYSTEM) {
        for (size_t i = 0; i < sizeof(sys_messages) / sizeof(sys_messages[0]); i++)
            if (sys_messages[i].code == id)
                src = sys_messages[i].text;
    }
    if (!src) {
        /* FROM_HMODULE (message tables) is not supported. */
        RtlSetLastWin32Error(ERROR_MR_MID_NOT_FOUND);
        return 0;
    }
    struct outbuf o = { 0 };
    o.grow = 1;
    if (!format(flags, src, va, wide, &o) || o.overflow) {
        RtlFreeHeap(heap(), 0, o.p);
        RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    put(&o, 0);
    *out = o.p;
    return (DWORD)(o.n - 1);
}

DWORD WINAPI FormatMessageA(DWORD flags, const void *source, DWORD id, DWORD lang, char *buf,
                            DWORD size, va_list *va)
{
    (void)lang;
    char *text = NULL;
    DWORD n = format_message(flags, source, id, va, false, &text);
    if (!n && !text)
        return 0;
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        char *p = LocalAlloc(0, n + 1 > size ? n + 1 : size);
        if (!p) {
            RtlFreeHeap(heap(), 0, text);
            return 0;
        }
        memcpy(p, text, n + 1);
        *(char **)buf = p;
    } else {
        if (n + 1 > size) {
            RtlFreeHeap(heap(), 0, text);
            RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(buf, text, n + 1);
    }
    RtlFreeHeap(heap(), 0, text);
    return n;
}

DWORD WINAPI FormatMessageW(DWORD flags, const void *source, DWORD id, DWORD lang, WCHAR *buf,
                            DWORD size, va_list *va)
{
    (void)lang;
    char *text = NULL;
    DWORD n = format_message(flags, source, id, va, true, &text);
    if (!n && !text)
        return 0;
    WCHAR *dst;
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        dst = LocalAlloc(0, (n + 1 > size ? n + 1 : size) * sizeof(WCHAR));
        if (!dst) {
            RtlFreeHeap(heap(), 0, text);
            return 0;
        }
        *(WCHAR **)buf = dst;
    } else {
        if (n + 1 > size) {
            RtlFreeHeap(heap(), 0, text);
            RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        dst = buf;
    }
    for (DWORD i = 0; i <= n; i++)
        dst[i] = (unsigned char)text[i];
    RtlFreeHeap(heap(), 0, text);
    return n;
}

/* ------------------------------------------------------------ waitable objects */

DLLIMPORT NTSTATUS NTAPI NtWaitForMultipleObjects(ULONG, const HANDLE *, ULONG, BOOLEAN,
                                                  LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI NtWaitForSingleObject(HANDLE, BOOLEAN, LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI NtCreateEvent(HANDLE *, ULONG, PVOID, ULONG, BOOLEAN);
DLLIMPORT NTSTATUS NTAPI NtSetEvent(HANDLE, LONG *);
DLLIMPORT NTSTATUS NTAPI NtResetEvent(HANDLE, LONG *);
DLLIMPORT NTSTATUS NTAPI NtCreateMutant(HANDLE *, ULONG, PVOID, BOOLEAN);
DLLIMPORT NTSTATUS NTAPI NtReleaseMutant(HANDLE, LONG *);
DLLIMPORT NTSTATUS NTAPI NtCreateSemaphore(HANDLE *, ULONG, PVOID, LONG, LONG);
DLLIMPORT NTSTATUS NTAPI NtReleaseSemaphore(HANDLE, ULONG, ULONG *);

#define WAIT_TIMEOUT 0x102
#define WAIT_FAILED  0xFFFFFFFF

static DWORD wait_result(NTSTATUS s)
{
    if (s == STATUS_TIMEOUT)
        return WAIT_TIMEOUT;
    if (s >= 0 && s < 64)
        return (DWORD)s;                             /* WAIT_OBJECT_0 + i */
    status_ok(s);
    return WAIT_FAILED;
}

DWORD WINAPI WaitForMultipleObjectsEx(DWORD n, const HANDLE *hs, BOOL all, DWORD ms, BOOL alertable)
{
    LARGE_INTEGER t;
    return wait_result(NtWaitForMultipleObjects(n, hs, !all, (BOOLEAN)alertable,
                                                (LARGE_INTEGER *)ms_timeout(ms, &t)));
}

DWORD WINAPI WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms)
{
    return WaitForMultipleObjectsEx(n, hs, all, ms, 0);
}

DWORD WINAPI WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable)
{
    LARGE_INTEGER t;
    return wait_result(NtWaitForSingleObject(h, (BOOLEAN)alertable,
                                             (LARGE_INTEGER *)ms_timeout(ms, &t)));
}

/* Object names are accepted but not shared (see ntdll): GetLastError is
 * ERROR_SUCCESS, never ERROR_ALREADY_EXISTS. */
static HANDLE created(NTSTATUS s, const HANDLE *h)
{
    if (!status_ok(s))
        return NULL;
    RtlSetLastWin32Error(ERROR_SUCCESS);
    return *h;
}

HANDLE WINAPI CreateEventW(PVOID sa, BOOL manual, BOOL initial, const WCHAR *name)
{
    (void)sa; (void)name;
    HANDLE h = NULL;
    return created(NtCreateEvent(&h, 0, NULL, manual ? 0 : 1, (BOOLEAN)initial), &h);
}

HANDLE WINAPI CreateEventA(PVOID sa, BOOL manual, BOOL initial, const char *name)
{
    (void)name;
    return CreateEventW(sa, manual, initial, NULL);
}

#define CREATE_EVENT_MANUAL_RESET   1
#define CREATE_EVENT_INITIAL_SET    2

HANDLE WINAPI CreateEventExW(PVOID sa, const WCHAR *name, DWORD flags, DWORD access)
{
    (void)access;
    return CreateEventW(sa, flags & CREATE_EVENT_MANUAL_RESET, (flags & CREATE_EVENT_INITIAL_SET) != 0,
                        name);
}

HANDLE WINAPI CreateEventExA(PVOID sa, const char *name, DWORD flags, DWORD access)
{
    (void)name;
    return CreateEventExW(sa, NULL, flags, access);
}

BOOL WINAPI SetEvent(HANDLE h) { return status_ok(NtSetEvent(h, NULL)); }
BOOL WINAPI ResetEvent(HANDLE h) { return status_ok(NtResetEvent(h, NULL)); }

HANDLE WINAPI CreateMutexW(PVOID sa, BOOL owned, const WCHAR *name)
{
    (void)sa; (void)name;
    HANDLE h = NULL;
    return created(NtCreateMutant(&h, 0, NULL, (BOOLEAN)owned), &h);
}

HANDLE WINAPI CreateMutexA(PVOID sa, BOOL owned, const char *name)
{
    (void)name;
    return CreateMutexW(sa, owned, NULL);
}

BOOL WINAPI ReleaseMutex(HANDLE h) { return status_ok(NtReleaseMutant(h, NULL)); }

HANDLE WINAPI CreateSemaphoreW(PVOID sa, LONG initial, LONG max, const WCHAR *name)
{
    (void)sa; (void)name;
    HANDLE h = NULL;
    return created(NtCreateSemaphore(&h, 0, NULL, initial, max), &h);
}

HANDLE WINAPI CreateSemaphoreA(PVOID sa, LONG initial, LONG max, const char *name)
{
    (void)name;
    return CreateSemaphoreW(sa, initial, max, NULL);
}

HANDLE WINAPI CreateSemaphoreExW(PVOID sa, LONG initial, LONG max, const WCHAR *name, DWORD flags,
                                 DWORD access)
{
    (void)flags; (void)access;
    return CreateSemaphoreW(sa, initial, max, name);
}

BOOL WINAPI ReleaseSemaphore(HANDLE h, LONG count, LONG *prev)
{
    return status_ok(NtReleaseSemaphore(h, (ULONG)count, (ULONG *)prev));
}

/* ------------------------------------------------------------ file mappings
 * (see the "sections" part of ntdll: a view of a file is a private copy
 * written back by FlushViewOfFile / UnmapViewOfFile). */

DLLIMPORT NTSTATUS NTAPI NtCreateSection(HANDLE *, ULONG, PVOID, LARGE_INTEGER *, ULONG, ULONG, HANDLE);
DLLIMPORT NTSTATUS NTAPI NtMapViewOfSection(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, LARGE_INTEGER *,
                                            SIZE_T *, ULONG, ULONG, ULONG);
DLLIMPORT NTSTATUS NTAPI NtUnmapViewOfSection(HANDLE, PVOID);
DLLIMPORT NTSTATUS NTAPI NtFlushVirtualMemory(HANDLE, PVOID *, SIZE_T *, IO_STATUS_BLOCK *);

#define FILE_MAP_WRITE 0x0002
#define FILE_MAP_ALL_ACCESS 0x000F001F
#define FILE_MAP_COPY  0x0001
#define INVALID_HANDLE_VALUE_ ((HANDLE)(LONG_PTR)-1)

HANDLE WINAPI CreateFileMappingW(HANDLE file, PVOID sa, DWORD protect, DWORD size_hi, DWORD size_lo,
                                 const WCHAR *name)
{
    (void)sa; (void)name;                    /* names: not shared (see sync objects) */
    LARGE_INTEGER size;
    size.QuadPart = ((int64_t)size_hi << 32) | size_lo;
    HANDLE h = NULL;
    NTSTATUS st = NtCreateSection(&h, 0, NULL, &size, protect & 0xFF, 0,
                                  file == INVALID_HANDLE_VALUE_ ? NULL : file);
    if (!status_ok(st))
        return NULL;
    RtlSetLastWin32Error(ERROR_SUCCESS);
    return h;
}

HANDLE WINAPI CreateFileMappingA(HANDLE file, PVOID sa, DWORD protect, DWORD size_hi, DWORD size_lo,
                                 const char *name)
{
    (void)name;
    return CreateFileMappingW(file, sa, protect, size_hi, size_lo, NULL);
}

PVOID WINAPI MapViewOfFileEx(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T bytes,
                             PVOID at)
{
    LARGE_INTEGER off;
    off.QuadPart = ((int64_t)off_hi << 32) | off_lo;
    PVOID base = at;
    SIZE_T size = bytes;
    ULONG prot = (access & (FILE_MAP_WRITE | FILE_MAP_COPY)) || access == FILE_MAP_ALL_ACCESS
                     ? PAGE_READWRITE : PAGE_READONLY;
    if (!status_ok(NtMapViewOfSection(map, NtCurrentProcess(), &base, 0, 0, &off, &size, 1, 0, prot)))
        return NULL;
    return base;
}

PVOID WINAPI MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T bytes)
{
    return MapViewOfFileEx(map, access, off_hi, off_lo, bytes, NULL);
}

BOOL WINAPI UnmapViewOfFile(const void *base)
{
    return status_ok(NtUnmapViewOfSection(NtCurrentProcess(), (PVOID)base));
}

BOOL WINAPI FlushViewOfFile(const void *base, SIZE_T bytes)
{
    PVOID b = (PVOID)base;
    SIZE_T n = bytes;
    IO_STATUS_BLOCK io;
    return status_ok(NtFlushVirtualMemory(NtCurrentProcess(), &b, &n, &io));
}

/* ------------------------------------------------------------ system information */

DLLIMPORT ULONG NTAPI NovaCpuCount(void);

typedef struct {
    WORD wProcessorArchitecture, wReserved;
    DWORD dwPageSize;
    PVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
    ULONG_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
    WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO;

void WINAPI GetSystemInfo(SYSTEM_INFO *si)
{
    int64_t n = NovaCpuCount();
    if (n < 1)
        n = 1;
    si->wProcessorArchitecture = 9;                  /* PROCESSOR_ARCHITECTURE_AMD64 */
    si->wReserved = 0;
    si->dwPageSize = 4096;
    si->lpMinimumApplicationAddress = (PVOID)0x10000;
    si->lpMaximumApplicationAddress = (PVOID)0x00007FFFFFFEFFFFull;
    si->dwActiveProcessorMask = n >= 64 ? ~(ULONG_PTR)0 : (((ULONG_PTR)1 << n) - 1);
    si->dwNumberOfProcessors = (DWORD)n;
    si->dwProcessorType = 8664;                      /* PROCESSOR_AMD_X8664 */
    si->dwAllocationGranularity = 65536;
    si->wProcessorLevel = 6;
    si->wProcessorRevision = 0;
}

void WINAPI GetNativeSystemInfo(SYSTEM_INFO *si) { GetSystemInfo(si); }

/* Sector size and space of drive C: (the NovaOS VFS reports no free-space
 * numbers yet: a fixed 1 GiB free is returned; sectors are 512 bytes). */
BOOL WINAPI GetDiskFreeSpaceW(const WCHAR *root, DWORD *spc, DWORD *bps, DWORD *free_clusters,
                              DWORD *total_clusters)
{
    (void)root;
    if (spc) *spc = 8;
    if (bps) *bps = 512;
    if (free_clusters) *free_clusters = 262144;
    if (total_clusters) *total_clusters = 524288;
    return 1;
}

BOOL WINAPI GetDiskFreeSpaceA(const char *root, DWORD *spc, DWORD *bps, DWORD *free_clusters,
                              DWORD *total_clusters)
{
    (void)root;
    return GetDiskFreeSpaceW(NULL, spc, bps, free_clusters, total_clusters);
}

/* ------------------------------------------------------------ files: misc */

/* Byte-range locks: kernel locks (SYS_LOCK) with the Windows rules. A lock
 * belongs to the handle that took it and goes away with UnlockFile(Ex) or
 * when the handle is closed (or the process ends). Exclusive locks keep
 * other handles from reading and writing the range, shared locks keep
 * everybody from writing it (ReadFile/WriteFile: ERROR_LOCK_VIOLATION). */
#define LOCKFILE_FAIL_IMMEDIATELY 1
#define LOCKFILE_EXCLUSIVE_LOCK   2

typedef struct {
    ULONG_PTR Internal, InternalHigh;
    DWORD Offset, OffsetHigh;
    HANDLE hEvent;
} OVERLAPPED_K;

static BOOL lock_result(NTSTATUS s)
{
    if (NT_SUCCESS(s))
        return 1;
    RtlSetLastWin32Error(RtlNtStatusToDosError(s));
    return 0;
}

static BOOL lock_range(HANDLE h, uint64_t off, uint64_t len, bool exclusive, bool wait)
{
    IO_STATUS_BLOCK io;
    LARGE_INTEGER o, l;
    o.QuadPart = (int64_t)off;
    l.QuadPart = (int64_t)len;
    return lock_result(NtLockFile(h, NULL, NULL, NULL, &io, &o, &l, 0, !wait, exclusive));
}

static BOOL unlock_range(HANDLE h, uint64_t off, uint64_t len)
{
    IO_STATUS_BLOCK io;
    LARGE_INTEGER o, l;
    o.QuadPart = (int64_t)off;
    l.QuadPart = (int64_t)len;
    return lock_result(NtUnlockFile(h, &io, &o, &l, 0));
}

BOOL WINAPI LockFileEx(HANDLE h, DWORD flags, DWORD reserved, DWORD lo, DWORD hi, PVOID ov)
{
    OVERLAPPED_K *o = ov;
    if (reserved || !o) {
        RtlSetLastWin32Error(87);                /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    BOOL ok = lock_range(h, ((uint64_t)o->OffsetHigh << 32) | o->Offset, ((uint64_t)hi << 32) | lo,
                         flags & LOCKFILE_EXCLUSIVE_LOCK, !(flags & LOCKFILE_FAIL_IMMEDIATELY));
    if (ok)
        o->Internal = 0;
    return ok;
}

BOOL WINAPI UnlockFileEx(HANDLE h, DWORD reserved, DWORD lo, DWORD hi, PVOID ov)
{
    OVERLAPPED_K *o = ov;
    if (reserved || !o) {
        RtlSetLastWin32Error(87);
        return 0;
    }
    return unlock_range(h, ((uint64_t)o->OffsetHigh << 32) | o->Offset, ((uint64_t)hi << 32) | lo);
}

/* LockFile: an exclusive lock that fails at once if the range is taken. */
BOOL WINAPI LockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi)
{
    return lock_range(h, ((uint64_t)off_hi << 32) | off_lo, ((uint64_t)len_hi << 32) | len_lo, 1, 0);
}

BOOL WINAPI UnlockFile(HANDLE h, DWORD off_lo, DWORD off_hi, DWORD len_lo, DWORD len_hi)
{
    return unlock_range(h, ((uint64_t)off_hi << 32) | off_lo, ((uint64_t)len_hi << 32) | len_lo);
}

/* The NovaOS VFS keeps no file times: setting them is accepted and has no
 * effect (GetFileTime-style queries report none). */
BOOL WINAPI SetFileTime(HANDLE h, const void *created, const void *accessed, const void *written)
{
    (void)h; (void)created; (void)accessed; (void)written;
    return 1;
}

BOOL WINAPI AreFileApisANSI(void) { return 1; }

/* ------------------------------------------------------------ debug output, console */

DLLIMPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, const void *,
                                     ULONG, LARGE_INTEGER *, PULONG);

/* No debugger: the text goes to the console (standard error). */
void WINAPI OutputDebugStringA(const char *s)
{
    if (!s)
        return;
    IO_STATUS_BLOCK io;
    NtWriteFile(NOVA_HANDLE_STDERR, NULL, NULL, NULL, &io, s, (ULONG)strlen(s), NULL, NULL);
}

void WINAPI OutputDebugStringW(const WCHAR *s)
{
    char a[512];
    int i = 0;
    for (; s && s[i] && i < 511; i++)
        a[i] = s[i] < 0x80 ? (char)s[i] : '?';
    a[i] = 0;
    OutputDebugStringA(a);
}

typedef struct { int16_t X, Y; } COORD;
typedef struct { int16_t Left, Top, Right, Bottom; } SMALL_RECT;
typedef struct {
    COORD dwSize, dwCursorPosition;
    WORD wAttributes;
    SMALL_RECT srWindow;
    COORD dwMaximumWindowSize;
} CONSOLE_SCREEN_BUFFER_INFO;

/* The NovaOS terminal: 80 columns as far as programs are concerned, no
 * cursor position reporting (always 0,0) and no colour attributes. */
BOOL WINAPI GetConsoleScreenBufferInfo(HANDLE h, CONSOLE_SCREEN_BUFFER_INFO *info)
{
    if (h != NOVA_HANDLE_STDOUT && h != NOVA_HANDLE_STDERR) {
        RtlSetLastWin32Error(ERROR_INVALID_HANDLE);
        return 0;
    }
    info->dwSize = (COORD){ 80, 25 };
    info->dwCursorPosition = (COORD){ 0, 0 };
    info->wAttributes = 0x07;
    info->srWindow = (SMALL_RECT){ 0, 0, 79, 24 };
    info->dwMaximumWindowSize = (COORD){ 80, 25 };
    return 1;
}

/* Colours are not supported by the terminal: accepted, no effect. */
BOOL WINAPI SetConsoleTextAttribute(HANDLE h, WORD attr)
{
    (void)attr;
    if (h != NOVA_HANDLE_STDOUT && h != NOVA_HANDLE_STDERR) {
        RtlSetLastWin32Error(ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}
