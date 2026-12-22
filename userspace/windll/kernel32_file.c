/* kernel32.dll, part 3 (Phase 8.5e): files and directories on top of the
 * ntdll file functions. Drive C: is the root of the NovaOS VFS
 * (C:\disk0 = the FAT32 disk, C:\apps = the programs). */
#include "nt.h"

typedef uint16_t WCHAR;

typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService;
} OBJECT_ATTRIBUTES;

typedef struct {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime;
    ULONG FileAttributes;
} FILE_BASIC_INFORMATION;

typedef struct {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
} FILE_STANDARD_INFORMATION;

typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;

DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
DLLIMPORT ULONG NTAPI RtlGetLastWin32Error(void);
BOOL WINAPI CloseHandle(HANDLE);
DLLIMPORT ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);
DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT NTSTATUS NTAPI NtCreateFile(HANDLE *, ULONG, OBJECT_ATTRIBUTES *, IO_STATUS_BLOCK *,
                                      LARGE_INTEGER *, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
DLLIMPORT NTSTATUS NTAPI NtReadFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, void *, ULONG,
                                    LARGE_INTEGER *, PULONG);
DLLIMPORT NTSTATUS NTAPI NtQueryInformationFile(HANDLE, IO_STATUS_BLOCK *, PVOID, ULONG, ULONG);
DLLIMPORT NTSTATUS NTAPI NtSetInformationFile(HANDLE, IO_STATUS_BLOCK *, PVOID, ULONG, ULONG);
DLLIMPORT NTSTATUS NTAPI NtQueryAttributesFile(OBJECT_ATTRIBUTES *, FILE_BASIC_INFORMATION *);
DLLIMPORT NTSTATUS NTAPI NtDeleteFile(OBJECT_ATTRIBUTES *);
DLLIMPORT NTSTATUS NTAPI NovaDosPathToNova(const WCHAR *, ULONG, char *, ULONG);
DLLIMPORT NTSTATUS NTAPI NovaQueryDirectory(const char *, ULONG, char *, ULONG, uint64_t *, BOOLEAN *);
DLLIMPORT NTSTATUS NTAPI NovaQueryAttributes(const char *, ULONG *, uint64_t *);
DLLIMPORT void *memset(void *, int, size_t);
DLLIMPORT void *memcpy(void *, const void *, size_t);
DLLIMPORT size_t strlen(const char *);
int WINAPI MultiByteToWideChar(unsigned, DWORD, const char *, int, WCHAR *, int);
int WINAPI WideCharToMultiByte(unsigned, DWORD, const WCHAR *, int, char *, int, const char *, BOOL *);
void WINAPI GetSystemTimeAsFileTime(FILETIME *);

#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_FILE_EXISTS    80
#define ERROR_ALREADY_EXISTS 183
#define ERROR_NOT_SUPPORTED  50
#define ERROR_NO_MORE_FILES  18
#define ERROR_INSUFFICIENT_BUFFER 122
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035)
#define STATUS_END_OF_FILE ((NTSTATUS)0xC0000011)
#define FILE_ATTRIBUTE_DIRECTORY 0x10

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }
static void set_error(DWORD e) { RtlSetLastWin32Error(e); }

static BOOL fail_status(NTSTATUS s)
{
    set_error(RtlNtStatusToDosError(s));
    return 0;
}

static size_t wlen(const WCHAR *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

static void oa_init(OBJECT_ATTRIBUTES *oa, UNICODE_STRING *us, const WCHAR *name)
{
    size_t n = wlen(name);
    us->Buffer = (uint16_t *)name;
    us->Length = (USHORT)(n * 2);
    us->MaximumLength = (USHORT)(n * 2 + 2);
    memset(oa, 0, sizeof(*oa));
    oa->Length = sizeof(*oa);
    oa->ObjectName = us;
}

/* ANSI -> UTF-16 into a caller buffer (MAX_PATH-sized). */
static const WCHAR *wide(const char *a, WCHAR *buf, int size)
{
    if (!a)
        return NULL;
    if (!MultiByteToWideChar(0, 0, a, -1, buf, size))
        return NULL;
    return buf;
}

/* ------------------------------------------------------------ open, read, write */

#define CREATE_NEW        1
#define CREATE_ALWAYS     2
#define OPEN_EXISTING     3
#define OPEN_ALWAYS       4
#define TRUNCATE_EXISTING 5
#define FILE_FLAG_DELETE_ON_CLOSE 0x04000000

static bool wide_ieq(const WCHAR *w, const char *a)
{
    for (; *a; w++, a++) {
        WCHAR c = *w >= 'a' && *w <= 'z' ? (WCHAR)(*w - 32) : *w;
        if (c != (WCHAR)*a)
            return 0;
    }
    return *w == 0;
}

HANDLE WINAPI CreateFileW(const WCHAR *name, DWORD access, DWORD share, PVOID sa, DWORD creation,
                          DWORD flags, HANDLE templ)
{
    (void)sa; (void)templ;
    static const ULONG disp[6] = { 0, 2 /* FILE_CREATE */, 5 /* OVERWRITE_IF */, 1 /* OPEN */,
                                   3 /* OPEN_IF */, 4 /* OVERWRITE */ };
    if (!name || creation < CREATE_NEW || creation > TRUNCATE_EXISTING) {
        set_error(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    /* The console devices (msvcrt's _getch/_cputs open them by name). */
    if (wide_ieq(name, "CONIN$"))
        return NOVA_HANDLE_STDIN;
    if (wide_ieq(name, "CONOUT$"))
        return NOVA_HANDLE_STDOUT;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING us;
    IO_STATUS_BLOCK io;
    HANDLE h;
    oa_init(&oa, &us, name);
    ULONG options = (flags & FILE_FLAG_DELETE_ON_CLOSE) ? 0x1000 : 0;
    NTSTATUS s = NtCreateFile(&h, access, &oa, &io, NULL, flags & 0xFFFF, share, disp[creation],
                              options, NULL, 0);
    if (!NT_SUCCESS(s)) {
        if (s == STATUS_OBJECT_NAME_COLLISION && creation == CREATE_NEW)
            set_error(ERROR_FILE_EXISTS);
        else
            fail_status(s);
        return INVALID_HANDLE_VALUE;
    }
    /* Windows: opening an existing file with CREATE_ALWAYS/OPEN_ALWAYS
     * succeeds and sets ERROR_ALREADY_EXISTS. */
    set_error((creation == CREATE_ALWAYS || creation == OPEN_ALWAYS) && io.Information != 2
                  ? ERROR_ALREADY_EXISTS : 0);
    return h;
}

HANDLE WINAPI CreateFileA(const char *name, DWORD access, DWORD share, PVOID sa, DWORD creation,
                          DWORD flags, HANDLE templ)
{
    WCHAR w[260];
    if (!wide(name, w, 260)) {
        set_error(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(w, access, share, sa, creation, flags, templ);
}

/* At the end of a file ReadFile succeeds with 0 bytes (Windows). */
/* NovaOS file handles are synchronous: an OVERLAPPED structure gives the
 * file offset (Offset/OffsetHigh) and receives the result, and the call
 * completes before it returns, like on Windows for a handle opened
 * without FILE_FLAG_OVERLAPPED. Its event, if any, is set. */
typedef struct {
    ULONG_PTR Internal, InternalHigh;
    DWORD Offset, OffsetHigh;
    HANDLE hEvent;
} OVERLAPPED;

DLLIMPORT NTSTATUS NTAPI NtSetEvent(HANDLE, LONG *);
DLLIMPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, const void *,
                                     ULONG, LARGE_INTEGER *, PULONG);

static LARGE_INTEGER *ov_offset(OVERLAPPED *ov, LARGE_INTEGER *at)
{
    if (!ov)
        return NULL;
    at->QuadPart = ((int64_t)ov->OffsetHigh << 32) | ov->Offset;
    return at;
}

static void ov_done(OVERLAPPED *ov, NTSTATUS s, ULONG_PTR n)
{
    if (!ov)
        return;
    ov->Internal = (ULONG_PTR)(LONG)s;
    ov->InternalHigh = n;
    if (ov->hEvent)
        NtSetEvent(ov->hEvent, NULL);
}

BOOL WINAPI ReadFile(HANDLE h, void *buf, DWORD n, DWORD *got, PVOID overlapped)
{
    IO_STATUS_BLOCK io = { 0 };
    LARGE_INTEGER at;
    NTSTATUS s = NtReadFile(h, NULL, NULL, NULL, &io, buf, n, ov_offset(overlapped, &at), NULL);
    if (got)
        *got = (DWORD)io.Information;
    ov_done(overlapped, s == STATUS_END_OF_FILE ? STATUS_SUCCESS : s, io.Information);
    if (s == STATUS_END_OF_FILE) {
        if (overlapped) {                            /* Windows: EOF at an offset is an error */
            set_error(38);                           /* ERROR_HANDLE_EOF */
            return 0;
        }
        return 1;
    }
    return NT_SUCCESS(s) ? 1 : fail_status(s);
}

/* WriteFile with an OVERLAPPED offset; the plain form is in kernel32.c. */
BOOL nova_write_overlapped(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID overlapped);
BOOL nova_write_overlapped(HANDLE h, const void *buf, DWORD n, DWORD *written, PVOID overlapped)
{
    IO_STATUS_BLOCK io = { 0 };
    LARGE_INTEGER at;
    NTSTATUS s = NtWriteFile(h, NULL, NULL, NULL, &io, buf, n, ov_offset(overlapped, &at), NULL);
    if (written)
        *written = (DWORD)io.Information;
    ov_done(overlapped, s, io.Information);
    return NT_SUCCESS(s) ? 1 : fail_status(s);
}

#define FILE_BEGIN   0
#define FILE_CURRENT 1
#define FILE_END     2

static BOOL file_size(HANDLE h, int64_t *size)
{
    IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION si;
    NTSTATUS s = NtQueryInformationFile(h, &io, &si, sizeof(si), 5);
    if (!NT_SUCCESS(s))
        return fail_status(s);
    *size = si.EndOfFile.QuadPart;
    return 1;
}

BOOL WINAPI SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, LARGE_INTEGER *out, DWORD method)
{
    IO_STATUS_BLOCK io;
    LARGE_INTEGER pos;
    int64_t base = 0;
    if (method == FILE_CURRENT) {
        NTSTATUS s = NtQueryInformationFile(h, &io, &pos, 8, 14);
        if (!NT_SUCCESS(s))
            return fail_status(s);
        base = pos.QuadPart;
    } else if (method == FILE_END) {
        if (!file_size(h, &base))
            return 0;
    } else if (method != FILE_BEGIN) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    pos.QuadPart = base + dist.QuadPart;
    if (pos.QuadPart < 0) {
        set_error(131);                              /* ERROR_NEGATIVE_SEEK */
        return 0;
    }
    NTSTATUS s = NtSetInformationFile(h, &io, &pos, 8, 14);
    if (!NT_SUCCESS(s))
        return fail_status(s);
    if (out)
        *out = pos;
    return 1;
}

DWORD WINAPI SetFilePointer(HANDLE h, LONG low, LONG *high, DWORD method)
{
    LARGE_INTEGER d, r;
    d.QuadPart = high ? ((int64_t)*high << 32) | (DWORD)low : (int64_t)low;
    if (!SetFilePointerEx(h, d, &r, method))
        return 0xFFFFFFFFu;                          /* INVALID_SET_FILE_POINTER */
    if (high)
        *high = (LONG)(r.QuadPart >> 32);
    set_error(0);
    return (DWORD)r.QuadPart;
}

BOOL WINAPI GetFileSizeEx(HANDLE h, LARGE_INTEGER *size)
{
    int64_t s;
    if (!file_size(h, &s))
        return 0;
    size->QuadPart = s;
    return 1;
}

DWORD WINAPI GetFileSize(HANDLE h, DWORD *high)
{
    int64_t s;
    if (!file_size(h, &s))
        return 0xFFFFFFFFu;
    if (high)
        *high = (DWORD)(s >> 32);
    return (DWORD)s;
}

BOOL WINAPI SetEndOfFile(HANDLE h)
{
    IO_STATUS_BLOCK io;
    LARGE_INTEGER pos;
    NTSTATUS s = NtQueryInformationFile(h, &io, &pos, 8, 14);
    if (NT_SUCCESS(s))
        s = NtSetInformationFile(h, &io, &pos, 8, 20);
    return NT_SUCCESS(s) ? 1 : fail_status(s);
}

/* ------------------------------------------------------------ names, attributes */

BOOL WINAPI DeleteFileW(const WCHAR *name)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING us;
    oa_init(&oa, &us, name);
    NTSTATUS s = NtDeleteFile(&oa);
    return NT_SUCCESS(s) ? 1 : fail_status(s);
}

BOOL WINAPI DeleteFileA(const char *name)
{
    WCHAR w[260];
    return wide(name, w, 260) ? DeleteFileW(w) : fail_status((NTSTATUS)0xC0000033);
}

BOOL WINAPI RemoveDirectoryW(const WCHAR *name) { return DeleteFileW(name); }
BOOL WINAPI RemoveDirectoryA(const char *name) { return DeleteFileA(name); }

BOOL WINAPI CreateDirectoryW(const WCHAR *name, PVOID sa)
{
    (void)sa;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING us;
    IO_STATUS_BLOCK io;
    HANDLE h;
    oa_init(&oa, &us, name);
    NTSTATUS s = NtCreateFile(&h, 0x100000 /* SYNCHRONIZE */, &oa, &io, NULL, 0, 3,
                              2 /* FILE_CREATE */, 1 /* FILE_DIRECTORY_FILE */, NULL, 0);
    if (!NT_SUCCESS(s))
        return fail_status(s);
    CloseHandle(h);
    return 1;
}

BOOL WINAPI CreateDirectoryA(const char *name, PVOID sa)
{
    WCHAR w[260];
    return wide(name, w, 260) ? CreateDirectoryW(w, sa) : fail_status((NTSTATUS)0xC0000033);
}

DWORD WINAPI GetFileAttributesW(const WCHAR *name)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING us;
    FILE_BASIC_INFORMATION b;
    oa_init(&oa, &us, name);
    NTSTATUS s = NtQueryAttributesFile(&oa, &b);
    if (!NT_SUCCESS(s)) {
        fail_status(s);
        return INVALID_FILE_ATTRIBUTES;
    }
    return b.FileAttributes;
}

DWORD WINAPI GetFileAttributesA(const char *name)
{
    WCHAR w[260];
    if (!wide(name, w, 260)) {
        set_error(ERROR_PATH_NOT_FOUND);
        return INVALID_FILE_ATTRIBUTES;
    }
    return GetFileAttributesW(w);
}

/* The VFS has no attribute bits to set; the file must exist. */
BOOL WINAPI SetFileAttributesW(const WCHAR *name, DWORD attrs)
{
    (void)attrs;
    return GetFileAttributesW(name) != INVALID_FILE_ATTRIBUTES;
}

BOOL WINAPI SetFileAttributesA(const char *name, DWORD attrs)
{
    (void)attrs;
    return GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES;
}

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA;

static BOOL attr_data(const WCHAR *name, WIN32_FILE_ATTRIBUTE_DATA *d)
{
    char path[256];
    ULONG attrs;
    uint64_t size;
    NTSTATUS s = NovaDosPathToNova(name, (ULONG)wlen(name), path, sizeof(path));
    if (NT_SUCCESS(s))
        s = NovaQueryAttributes(path, &attrs, &size);
    if (!NT_SUCCESS(s))
        return fail_status(s);
    d->dwFileAttributes = attrs;
    GetSystemTimeAsFileTime(&d->ftCreationTime);     /* no file times from the VFS yet */
    d->ftLastAccessTime = d->ftLastWriteTime = d->ftCreationTime;
    d->nFileSizeHigh = (DWORD)(size >> 32);
    d->nFileSizeLow = (DWORD)size;
    return 1;
}

BOOL WINAPI GetFileAttributesExW(const WCHAR *name, int level, WIN32_FILE_ATTRIBUTE_DATA *d)
{
    if (level != 0) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return attr_data(name, d);
}

BOOL WINAPI GetFileAttributesExA(const char *name, int level, WIN32_FILE_ATTRIBUTE_DATA *d)
{
    WCHAR w[260];
    if (!wide(name, w, 260))
        return fail_status((NTSTATUS)0xC0000033);
    return GetFileAttributesExW(w, level, d);
}

/* "x.txt" -> "C:\x.txt"; "\a\b" -> "C:\a\b"; "C:\a" unchanged. */
DWORD WINAPI GetCurrentDirectoryW(DWORD, WCHAR *);

/* "C:" + absolute path, relative names start at the current directory;
 * "." and ".." are resolved (wildcards are kept, like on Windows). */
DWORD WINAPI GetFullPathNameW(const WCHAR *name, DWORD size, WCHAR *buf, WCHAR **file_part)
{
    WCHAR tmp[520];
    size_t n = 0, i = 0, len = wlen(name);
    if (len >= 2 && name[1] == ':') {
        tmp[n++] = name[0] & ~0x20;
        tmp[n++] = ':';
        i = 2;
        if (i >= len || (name[i] != '\\' && name[i] != '/'))
            tmp[n++] = '\\';
    } else if (len && (name[0] == '\\' || name[0] == '/')) {
        tmp[n++] = 'C';
        tmp[n++] = ':';
    } else {
        n = GetCurrentDirectoryW(260, tmp);
        if (!n || n >= 260)
            return 0;
        if (tmp[n - 1] != '\\')
            tmp[n++] = '\\';
    }
    for (; i < len && n < 519; i++)
        tmp[n++] = name[i] == '/' ? '\\' : name[i];
    tmp[n] = 0;
    /* resolve "." and ".." after "C:" */
    WCHAR res[520];
    size_t r = 2;
    res[0] = tmp[0];
    res[1] = ':';
    for (size_t k = 2; k < n;) {
        while (k < n && tmp[k] == '\\')
            k++;
        size_t s0 = k;
        while (k < n && tmp[k] != '\\')
            k++;
        size_t sl = k - s0;
        bool last = k >= n;
        if (sl == 1 && tmp[s0] == '.') {
            if (last && r == 2) res[r++] = '\\';
            continue;
        }
        if (sl == 2 && tmp[s0] == '.' && tmp[s0 + 1] == '.') {
            while (r > 2 && res[--r] != '\\')
                ;
            if (last && r == 2) res[r++] = '\\';
            continue;
        }
        if (!sl) {
            if (r == 2 || last) res[r++] = '\\';     /* root or trailing backslash */
            continue;
        }
        res[r++] = '\\';
        for (size_t q = 0; q < sl && r < 519; q++)
            res[r++] = tmp[s0 + q];
    }
    if (r == 2)
        res[r++] = '\\';
    res[r] = 0;
    n = r;
    if (n + 1 > size)
        return (DWORD)n + 1;
    memcpy(buf, res, (n + 1) * 2);
    if (file_part) {
        *file_part = NULL;
        for (size_t k = 0; k < n; k++)
            if (buf[k] == '\\' && k + 1 < n)
                *file_part = buf + k + 1;
    }
    return (DWORD)n;
}

DWORD WINAPI GetFullPathNameA(const char *name, DWORD size, char *buf, char **file_part)
{
    WCHAR w[260], out[260], *fp = NULL;
    if (!wide(name, w, 260))
        return 0;
    DWORD n = GetFullPathNameW(w, 260, out, &fp);
    if (!n || n >= 260)
        return 0;
    if (n + 1 > size)
        return n + 1;
    WideCharToMultiByte(0, 0, out, (int)n + 1, buf, (int)size, NULL, NULL);
    if (file_part)
        *file_part = fp ? buf + (fp - out) : NULL;
    return n;
}

/* No rename in the VFS yet. */
DLLIMPORT NTSTATUS NTAPI NovaMoveFile(const WCHAR *, ULONG, const WCHAR *, ULONG, BOOLEAN);

#define MOVEFILE_REPLACE_EXISTING 0x1

/* A rename within one volume (all of NovaOS's writable files live on the
 * FAT disks; moving between two disks is ERROR_NOT_SAME_DEVICE, even with
 * MOVEFILE_COPY_ALLOWED). */
BOOL WINAPI MoveFileExW(const WCHAR *a, const WCHAR *b, DWORD flags)
{
    if (!a || !b)
        return fail_status(STATUS_INVALID_PARAMETER);
    NTSTATUS s = NovaMoveFile(a, (ULONG)wlen(a), b, (ULONG)wlen(b), (flags & MOVEFILE_REPLACE_EXISTING) != 0);
    return NT_SUCCESS(s) ? 1 : fail_status(s);
}

BOOL WINAPI MoveFileExA(const char *a, const char *b, DWORD flags)
{
    WCHAR wa[260], wb[260];
    if (!wide(a, wa, 260) || !wide(b, wb, 260))
        return fail_status((NTSTATUS)0xC0000033);
    return MoveFileExW(wa, wb, flags);
}

BOOL WINAPI MoveFileW(const WCHAR *a, const WCHAR *b) { return MoveFileExW(a, b, 0); }
BOOL WINAPI MoveFileA(const char *a, const char *b) { return MoveFileExA(a, b, 0); }

/* ------------------------------------------------------------ FindFirstFile */

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    WCHAR cFileName[260];
    WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW;

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[260];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA;

#define FIND_MAGIC 0x46494E44u                       /* "FIND" */
struct find {
    uint32_t magic;
    ULONG index;
    char dir[256];
    WCHAR pattern[128];
};

static WCHAR lowerw(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

/* Windows wildcard match (* and ?), case-insensitive; "*.*" matches all. */
static bool match(const WCHAR *p, const WCHAR *s)
{
    if (p[0] == '*' && p[1] == '.' && p[2] == '*' && !p[3])
        return true;
    if (!*p)
        return !*s;
    if (*p == '*')
        return match(p + 1, s) || (*s && match(p, s + 1));
    if (*s && (*p == '?' || lowerw(*p) == lowerw(*s)))
        return match(p + 1, s + 1);
    return false;
}

static bool find_next(struct find *f, WIN32_FIND_DATAW *d)
{
    for (;;) {
        char name[128];
        uint64_t size;
        BOOLEAN is_dir;
        NTSTATUS s = NovaQueryDirectory(f->dir, f->index, name, sizeof(name), &size, &is_dir);
        if (!NT_SUCCESS(s)) {
            set_error(s == (NTSTATUS)0x8000001A ? ERROR_NO_MORE_FILES : RtlNtStatusToDosError(s));
            return false;
        }
        f->index++;
        WCHAR wname[128];
        MultiByteToWideChar(0, 0, name, -1, wname, 128);
        if (!match(f->pattern, wname))
            continue;
        memset(d, 0, sizeof(*d));
        d->dwFileAttributes = is_dir ? FILE_ATTRIBUTE_DIRECTORY : 0x20;
        GetSystemTimeAsFileTime(&d->ftCreationTime);
        d->ftLastAccessTime = d->ftLastWriteTime = d->ftCreationTime;
        d->nFileSizeHigh = (DWORD)(size >> 32);
        d->nFileSizeLow = (DWORD)size;
        memcpy(d->cFileName, wname, (wlen(wname) + 1) * 2);
        return true;
    }
}

HANDLE WINAPI FindFirstFileW(const WCHAR *spec, WIN32_FIND_DATAW *d)
{
    size_t n = wlen(spec), slash = 0;
    bool has = false;
    for (size_t i = 0; i < n; i++)
        if (spec[i] == '\\' || spec[i] == '/')
            slash = i, has = true;
    struct find *f = RtlAllocateHeap(heap(), HEAP_ZERO_MEMORY, sizeof(*f));
    if (!f) {
        set_error(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    f->magic = FIND_MAGIC;
    const WCHAR *pat = has ? spec + slash + 1 : spec;
    size_t pl = wlen(pat);
    if (pl >= 128) {
        RtlFreeHeap(heap(), 0, f);
        set_error(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    memcpy(f->pattern, pat, (pl + 1) * 2);
    WCHAR dirw[260] = { '.', 0 };
    size_t dl = has ? (slash ? slash : 1) : 0;
    if (dl) {
        memcpy(dirw, spec, dl * 2);
        dirw[dl] = 0;
    }
    NTSTATUS s = NovaDosPathToNova(dirw, (ULONG)wlen(dirw), f->dir, sizeof(f->dir));
    if (!dl)
        f->dir[0] = '/', f->dir[1] = 0;              /* current directory C:\ */
    if (!NT_SUCCESS(s) || !find_next(f, d)) {
        if (!NT_SUCCESS(s))
            fail_status(s);
        else if (RtlGetLastWin32Error() == ERROR_NO_MORE_FILES)
            set_error(ERROR_FILE_NOT_FOUND);         /* nothing matched at all */
        RtlFreeHeap(heap(), 0, f);
        return INVALID_HANDLE_VALUE;
    }
    return f;
}

BOOL WINAPI FindNextFileW(HANDLE h, WIN32_FIND_DATAW *d)
{
    struct find *f = h;
    if (!f || h == INVALID_HANDLE_VALUE || f->magic != FIND_MAGIC) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    return find_next(f, d);
}

BOOL WINAPI FindClose(HANDLE h)
{
    struct find *f = h;
    if (!f || h == INVALID_HANDLE_VALUE || f->magic != FIND_MAGIC) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    f->magic = 0;
    return RtlFreeHeap(heap(), 0, f);
}

static void find_to_a(const WIN32_FIND_DATAW *w, WIN32_FIND_DATAA *a)
{
    memcpy(a, w, __builtin_offsetof(WIN32_FIND_DATAA, cFileName));
    WideCharToMultiByte(0, 0, w->cFileName, -1, a->cFileName, 260, NULL, NULL);
    a->cAlternateFileName[0] = 0;
}

HANDLE WINAPI FindFirstFileA(const char *spec, WIN32_FIND_DATAA *a)
{
    WCHAR w[260];
    WIN32_FIND_DATAW d;
    if (!wide(spec, w, 260)) {
        set_error(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = FindFirstFileW(w, &d);
    if (h != INVALID_HANDLE_VALUE)
        find_to_a(&d, a);
    return h;
}

BOOL WINAPI FindNextFileA(HANDLE h, WIN32_FIND_DATAA *a)
{
    WIN32_FIND_DATAW d;
    if (!FindNextFileW(h, &d))
        return 0;
    find_to_a(&d, a);
    return 1;
}

BOOL WINAPI LockFile(HANDLE h, DWORD a, DWORD b, DWORD c, DWORD d)
{
    (void)h; (void)a; (void)b; (void)c; (void)d;
    return 1;      /* no byte-range locks (see LockFileEx in kernel32_misc.c) */
}

BOOL WINAPI UnlockFile(HANDLE h, DWORD a, DWORD b, DWORD c, DWORD d)
{
    (void)h; (void)a; (void)b; (void)c; (void)d;
    return 1;
}
