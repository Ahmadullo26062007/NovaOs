/* kernel32.dll, part 2 (Phase 8.5d): what a C runtime (Wine's msvcrt.dll)
 * needs from the system: command line, environment, code pages and
 * locale (one locale: en-US, code page 1252), startup info, file types,
 * time and date, version, console, heaps, critical sections.
 *
 * Code page 1252 is treated as Latin-1 (0x80-0x9F map 1:1), UTF-8 is
 * converted properly. There is no time zone database: local time = UTC. */
#include "nt.h"
#include <nova/syscall.h>

#define STATUS_END_OF_FILE ((NTSTATUS)0xC0000011)

DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
DLLIMPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLIMPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLIMPORT HANDLE NTAPI RtlCreateHeap(ULONG, PVOID, SIZE_T, SIZE_T, PVOID, PVOID);
DLLIMPORT PVOID NTAPI RtlDestroyHeap(HANDLE);
DLLIMPORT NTSTATUS NTAPI NtQuerySystemTime(LARGE_INTEGER *);
DLLIMPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *,
                                     const void *, ULONG, LARGE_INTEGER *, PULONG);
DLLIMPORT NTSTATUS NTAPI NovaLdrGetModuleName(HMODULE, char *, ULONG);
DLLIMPORT NTSTATUS NTAPI NtQueryInformationFile(HANDLE, IO_STATUS_BLOCK *, PVOID, ULONG, ULONG);
DLLIMPORT NTSTATUS NTAPI NtReadFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *, void *, ULONG,
                                    LARGE_INTEGER *, PULONG);
DLLIMPORT int64_t NTAPI NovaConsole(ULONG, ULONG, PVOID, ULONG);
DLLIMPORT NTSTATUS NTAPI RtlInitializeCriticalSectionEx(PVOID, ULONG, ULONG);
DLLIMPORT BOOLEAN NTAPI RtlTryEnterCriticalSection(PVOID);
DLLIMPORT void *memset(void *, int, size_t);
DLLIMPORT void *memcpy(void *, const void *, size_t);
DLLIMPORT size_t strlen(const char *);
HMODULE WINAPI GetModuleHandleA(const char *);
HMODULE WINAPI LoadLibraryA(const char *);
DWORD WINAPI TlsAlloc(void);
BOOL WINAPI TlsFree(DWORD);
PVOID WINAPI TlsGetValue(DWORD);
BOOL WINAPI TlsSetValue(DWORD, PVOID);

typedef uint16_t WCHAR;

static HANDLE heap(void) { return nova_teb()->ProcessEnvironmentBlock->ProcessHeap; }
static void set_error(DWORD e) { RtlSetLastWin32Error(e); }
DLLIMPORT ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);

#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_INVALID_FLAGS       1004
#define ERROR_ENVVAR_NOT_FOUND    203
#define ERROR_NO_UNICODE_TRANSLATION 1113
#define ERROR_PATH_NOT_FOUND      3

static size_t wlen(const WCHAR *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

/* Copies an ASCII string into a WCHAR or char buffer with the Win32
 * convention: returns chars written incl. NUL, or the size needed when
 * the buffer is too small (and sets ERROR_INSUFFICIENT_BUFFER). */
static int out_w(const char *s, WCHAR *buf, int len)
{
    int n = (int)strlen(s) + 1;
    if (!len)
        return n;
    if (n > len) {
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (int i = 0; i < n; i++)
        buf[i] = (unsigned char)s[i];
    return n;
}

static int out_a(const char *s, char *buf, int len)
{
    int n = (int)strlen(s) + 1;
    if (!len)
        return n;
    if (n > len) {
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(buf, s, (size_t)n);
    return n;
}

/* ------------------------------------------------------------ code pages */

#define CP_ACP 0
#define CP_OEMCP 1
#define CP_THREAD_ACP 3
#define CP_UTF8 65001


unsigned WINAPI GetACP(void) { return 1252; }
unsigned WINAPI GetOEMCP(void) { return 437; }
unsigned WINAPI GetConsoleCP(void) { return 437; }
unsigned WINAPI GetConsoleOutputCP(void) { return 437; }

BOOL WINAPI IsValidCodePage(unsigned cp)
{
    return cp == 1252 || cp == 437 || cp == 20127 || cp == 28591 || cp == CP_UTF8;
}

typedef struct { unsigned MaxCharSize; BYTE DefaultChar[2]; BYTE LeadByte[12]; } CPINFO;

BOOL WINAPI GetCPInfo(unsigned cp, CPINFO *info)
{
    if (cp == CP_ACP || cp == CP_OEMCP || cp == CP_THREAD_ACP)
        cp = 1252;
    if (!IsValidCodePage(cp)) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    memset(info, 0, sizeof(*info));
    info->MaxCharSize = cp == CP_UTF8 ? 4 : 1;
    info->DefaultChar[0] = '?';
    return 1;
}

static bool is_utf8(unsigned cp) { return cp == CP_UTF8; }

int WINAPI MultiByteToWideChar(unsigned cp, DWORD flags, const char *src, int srclen, WCHAR *dst,
                               int dstlen)
{
    (void)flags;
    if (!src || dstlen < 0) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (srclen < 0)
        srclen = (int)strlen(src) + 1;
    int n = 0;
    for (int i = 0; i < srclen;) {
        uint32_t c = (unsigned char)src[i++];
        if (is_utf8(cp) && c >= 0x80) {
            int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
            c &= (0x3F >> extra);
            if (!extra)
                c = 0xFFFD;
            for (; extra && i < srclen; extra--)
                c = (c << 6) | ((unsigned char)src[i++] & 0x3F);
        }
        int units = c > 0xFFFF ? 2 : 1;
        if (dstlen) {
            if (n + units > dstlen) {
                set_error(ERROR_INSUFFICIENT_BUFFER);
                return 0;
            }
            if (units == 2) {
                c -= 0x10000;
                dst[n] = (WCHAR)(0xD800 + (c >> 10));
                dst[n + 1] = (WCHAR)(0xDC00 + (c & 0x3FF));
            } else {
                dst[n] = (WCHAR)c;
            }
        }
        n += units;
    }
    return n;
}

int WINAPI WideCharToMultiByte(unsigned cp, DWORD flags, const WCHAR *src, int srclen, char *dst,
                               int dstlen, const char *defchar, BOOL *used_default)
{
    (void)flags;
    if (!src || dstlen < 0) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (srclen < 0)
        srclen = (int)wlen(src) + 1;
    if (used_default)
        *used_default = 0;
    int n = 0;
    for (int i = 0; i < srclen; i++) {
        uint32_t c = src[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < srclen && src[i + 1] >= 0xDC00 && src[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (src[++i] - 0xDC00);
        char b[4];
        int k = 0;
        if (is_utf8(cp)) {
            if (c < 0x80) {
                b[k++] = (char)c;
            } else if (c < 0x800) {
                b[k++] = (char)(0xC0 | (c >> 6));
                b[k++] = (char)(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                b[k++] = (char)(0xE0 | (c >> 12));
                b[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
                b[k++] = (char)(0x80 | (c & 0x3F));
            } else {
                b[k++] = (char)(0xF0 | (c >> 18));
                b[k++] = (char)(0x80 | ((c >> 12) & 0x3F));
                b[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
                b[k++] = (char)(0x80 | (c & 0x3F));
            }
        } else if (c < 0x100) {
            b[k++] = (char)c;
        } else {
            b[k++] = defchar ? *defchar : '?';
            if (used_default)
                *used_default = 1;
        }
        if (dstlen) {
            if (n + k > dstlen) {
                set_error(ERROR_INSUFFICIENT_BUFFER);
                return 0;
            }
            memcpy(dst + n, b, (size_t)k);
        }
        n += k;
    }
    return n;
}

/* ------------------------------------------------------------ character types */

#define C1_UPPER  0x001
#define C1_LOWER  0x002
#define C1_DIGIT  0x004
#define C1_SPACE  0x008
#define C1_PUNCT  0x010
#define C1_CNTRL  0x020
#define C1_BLANK  0x040
#define C1_XDIGIT 0x080
#define C1_ALPHA  0x100
#define C1_DEFINED 0x200

static WORD ctype1(uint32_t c)
{
    WORD t = C1_DEFINED;
    if (c < 0x20 || c == 0x7F)
        t |= C1_CNTRL;
    if (c == ' ' || (c >= 9 && c <= 13))
        t |= C1_SPACE;
    if (c == ' ' || c == '\t')
        t |= C1_BLANK;
    if (c >= '0' && c <= '9')
        t |= C1_DIGIT | C1_XDIGIT;
    if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))
        t |= C1_XDIGIT;
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        t |= C1_UPPER | C1_ALPHA;
    if ((c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7))
        t |= C1_LOWER | C1_ALPHA;
    if ((c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) || (c >= 0x5B && c <= 0x60) ||
        (c >= 0x7B && c <= 0x7E) || (c >= 0xA1 && c <= 0xBF) || c == 0xD7 || c == 0xF7)
        t |= C1_PUNCT;
    if (c == 0xA0)
        t |= C1_SPACE | C1_BLANK;
    return t;
}

BOOL WINAPI GetStringTypeW(DWORD type, const WCHAR *src, int len, WORD *out)
{
    if (len < 0)
        len = (int)wlen(src) + 1;
    for (int i = 0; i < len; i++)
        out[i] = type == 1 ? ctype1(src[i]) : 0;
    return 1;
}

BOOL WINAPI GetStringTypeExA(DWORD lcid, DWORD type, const char *src, int len, WORD *out)
{
    (void)lcid;
    if (len < 0)
        len = (int)strlen(src) + 1;
    for (int i = 0; i < len; i++)
        out[i] = type == 1 ? ctype1((unsigned char)src[i]) : 0;
    return 1;
}

BOOL WINAPI GetStringTypeA(DWORD lcid, DWORD type, const char *src, int len, WORD *out)
{
    return GetStringTypeExA(lcid, type, src, len, out);
}

static uint32_t to_lower(uint32_t c)
{
    return ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) ? c + 32 : c;
}

static uint32_t to_upper(uint32_t c)
{
    return ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) ? c - 32 : c;
}

#define LCMAP_LOWERCASE 0x100
#define LCMAP_UPPERCASE 0x200
#define LCMAP_SORTKEY   0x400

int WINAPI LCMapStringW(DWORD lcid, DWORD flags, const WCHAR *src, int srclen, WCHAR *dst, int dstlen)
{
    (void)lcid;
    if (srclen < 0)
        srclen = (int)wlen(src) + 1;
    if (flags & LCMAP_SORTKEY) {                     /* bytes: one per char + NUL */
        BYTE *d = (BYTE *)dst;
        int need = srclen + 1;
        if (!dstlen)
            return need;
        if (dstlen < need) {
            set_error(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        for (int i = 0; i < srclen; i++)
            d[i] = (BYTE)to_upper(src[i] & 0xFF);
        d[srclen] = 0;
        return need;
    }
    if (!dstlen)
        return srclen;
    if (dstlen < srclen) {
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (int i = 0; i < srclen; i++)
        dst[i] = (WCHAR)((flags & LCMAP_LOWERCASE) ? to_lower(src[i]) :
                         (flags & LCMAP_UPPERCASE) ? to_upper(src[i]) : src[i]);
    return srclen;
}

int WINAPI LCMapStringEx(const WCHAR *name, DWORD flags, const WCHAR *src, int srclen, WCHAR *dst,
                         int dstlen, PVOID ver, PVOID res, LONG_PTR param)
{
    (void)name; (void)ver; (void)res; (void)param;
    return LCMapStringW(0x409, flags, src, srclen, dst, dstlen);
}

int WINAPI LCMapStringA(DWORD lcid, DWORD flags, const char *src, int srclen, char *dst, int dstlen)
{
    (void)lcid;
    if (srclen < 0)
        srclen = (int)strlen(src) + 1;
    int need = srclen + ((flags & LCMAP_SORTKEY) ? 1 : 0);
    if (!dstlen)
        return need;
    if (dstlen < need) {
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (int i = 0; i < srclen; i++) {
        uint32_t c = (unsigned char)src[i];
        dst[i] = (char)((flags & LCMAP_LOWERCASE) ? to_lower(c) :
                        (flags & (LCMAP_UPPERCASE | LCMAP_SORTKEY)) ? to_upper(c) : c);
    }
    if (flags & LCMAP_SORTKEY)
        dst[srclen] = 0;
    return need;
}

#define NORM_IGNORECASE 1
static int compare_units(uint32_t a, uint32_t b, DWORD flags)
{
    if (flags & NORM_IGNORECASE) {
        a = to_lower(a);
        b = to_lower(b);
    }
    return a < b ? -1 : a > b ? 1 : 0;
}

int WINAPI CompareStringW(DWORD lcid, DWORD flags, const WCHAR *a, int la, const WCHAR *b, int lb)
{
    (void)lcid;
    if (la < 0)
        la = (int)wlen(a);
    if (lb < 0)
        lb = (int)wlen(b);
    for (int i = 0; i < la && i < lb; i++) {
        int r = compare_units(a[i], b[i], flags);
        if (r)
            return r < 0 ? 1 : 3;
    }
    return la < lb ? 1 : la > lb ? 3 : 2;            /* CSTR_LESS/EQUAL/GREATER */
}

int WINAPI CompareStringA(DWORD lcid, DWORD flags, const char *a, int la, const char *b, int lb)
{
    (void)lcid;
    if (la < 0)
        la = (int)strlen(a);
    if (lb < 0)
        lb = (int)strlen(b);
    for (int i = 0; i < la && i < lb; i++) {
        int r = compare_units((unsigned char)a[i], (unsigned char)b[i], flags);
        if (r)
            return r < 0 ? 1 : 3;
    }
    return la < lb ? 1 : la > lb ? 3 : 2;
}

/* ------------------------------------------------------------ locale (en-US only) */

#define LOCALE_RETURN_NUMBER 0x20000000
static const char *const day_names[7] = { "Monday", "Tuesday", "Wednesday", "Thursday",
                                          "Friday", "Saturday", "Sunday" };
static const char *const month_names[12] = { "January", "February", "March", "April", "May",
                                             "June", "July", "August", "September", "October",
                                             "November", "December" };
static char abbrev_buf[8];

static const char *locale_value(DWORD type, DWORD *number)
{
    switch (type) {
    case 0x0001: *number = 0x409; return "0409";                 /* LOCALE_ILANGUAGE */
    case 0x0003: return "ENU";                                   /* SABBREVLANGNAME */
    case 0x0007: return "United States";                         /* SCOUNTRY */
    case 0x000B: *number = 437; return "437";                    /* IDEFAULTCODEPAGE */
    case 0x000C: return ",";                                     /* SLIST */
    case 0x000E: return ".";                                     /* SDECIMAL */
    case 0x000F: return ",";                                     /* STHOUSAND */
    case 0x0010: return "3;0";                                   /* SGROUPING */
    case 0x0014: return "$";                                     /* SCURRENCY */
    case 0x0015: return "USD";                                   /* SINTLSYMBOL */
    case 0x0016: return ".";                                     /* SMONDECIMALSEP */
    case 0x0017: return ",";                                     /* SMONTHOUSANDSEP */
    case 0x0018: return "3;0";                                   /* SMONGROUPING */
    case 0x0019: *number = 2; return "2";                        /* ICURRDIGITS */
    case 0x001A: *number = 2; return "2";                        /* IINTLCURRDIGITS */
    case 0x001B: *number = 0; return "0";                        /* ICURRENCY */
    case 0x001C: *number = 0; return "0";                        /* INEGCURR */
    case 0x001F: return "M/d/yyyy";                              /* SSHORTDATE */
    case 0x0020: return "dddd, MMMM d, yyyy";                    /* SLONGDATE */
    case 0x0021: *number = 0; return "0";                        /* IDATE */
    case 0x0023: *number = 0; return "0";                        /* ITIME */
    case 0x0028: return "AM";                                    /* S1159 */
    case 0x0029: return "PM";                                    /* S2359 */
    case 0x0050: return "";                                      /* SPOSITIVESIGN */
    case 0x0051: return "-";                                     /* SNEGATIVESIGN */
    case 0x0059: return "en";                                    /* SISO639LANGNAME */
    case 0x005A: return "US";                                    /* SISO3166CTRYNAME */
    case 0x005C: return "en-US";                                 /* SNAME */
    case 0x1001: return "English";                               /* SENGLANGUAGE */
    case 0x1002: return "United States";                         /* SENGCOUNTRY */
    case 0x1003: return "h:mm:ss tt";                            /* STIMEFORMAT */
    case 0x1004: *number = 1252; return "1252";                  /* IDEFAULTANSICODEPAGE */
    case 0x1009: *number = 1; return "1";                        /* ICALENDARTYPE */
    case 0x100C: *number = 6; return "6";                        /* IFIRSTDAYOFWEEK */
    case 0x1014: return "$";                                     /* SNATIVECURRNAME? */
    }
    if (type >= 0x2A && type <= 0x30)                            /* SDAYNAME1..7 */
        return day_names[type - 0x2A];
    if (type >= 0x31 && type <= 0x37) {                          /* SABBREVDAYNAME1..7 */
        memcpy(abbrev_buf, day_names[type - 0x31], 3);
        abbrev_buf[3] = 0;
        return abbrev_buf;
    }
    if (type >= 0x38 && type <= 0x43)                            /* SMONTHNAME1..12 */
        return month_names[type - 0x38];
    if (type >= 0x44 && type <= 0x4F) {                          /* SABBREVMONTHNAME1..12 */
        memcpy(abbrev_buf, month_names[type - 0x44], 3);
        abbrev_buf[3] = 0;
        return abbrev_buf;
    }
    return NULL;
}

int WINAPI GetLocaleInfoW(DWORD lcid, DWORD type, WCHAR *buf, int len)
{
    (void)lcid;
    DWORD number = 0;
    const char *v = locale_value(type & 0xFFFF, &number);
    if (!v) {
        set_error(ERROR_INVALID_FLAGS);
        return 0;
    }
    if (type & LOCALE_RETURN_NUMBER) {
        if (!len)
            return 2;
        if (len < 2) {
            set_error(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(buf, &number, 4);
        return 2;
    }
    return out_w(v, buf, len);
}

int WINAPI GetLocaleInfoA(DWORD lcid, DWORD type, char *buf, int len)
{
    (void)lcid;
    DWORD number = 0;
    const char *v = locale_value(type & 0xFFFF, &number);
    if (!v) {
        set_error(ERROR_INVALID_FLAGS);
        return 0;
    }
    if (type & LOCALE_RETURN_NUMBER) {
        if (!len)
            return 4;
        if (len < 4) {
            set_error(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(buf, &number, 4);
        return 4;
    }
    return out_a(v, buf, len);
}

int WINAPI GetLocaleInfoEx(const WCHAR *name, DWORD type, WCHAR *buf, int len)
{
    (void)name;
    return GetLocaleInfoW(0x409, type, buf, len);
}

DWORD WINAPI GetUserDefaultLCID(void) { return 0x409; }
DWORD WINAPI GetSystemDefaultLCID(void) { return 0x409; }
DWORD WINAPI GetThreadLocale(void) { return 0x409; }
WORD WINAPI GetUserDefaultLangID(void) { return 0x409; }
WORD WINAPI GetSystemDefaultLangID(void) { return 0x409; }
BOOL WINAPI IsValidLocale(DWORD lcid, DWORD flags) { (void)flags; return lcid == 0x409 || lcid == 0x800 || lcid == 0x400 || lcid == 0x7F; }

static bool locale_name_ok(const WCHAR *n)
{
    static const char *const ok[] = { "", "en-US", "en", "!x-sys-default-locale" };
    if (!n)
        return true;
    for (size_t k = 0; k < sizeof(ok) / sizeof(ok[0]); k++) {
        size_t i = 0;
        while (ok[k][i] && to_lower(n[i]) == to_lower((unsigned char)ok[k][i]))
            i++;
        if (!ok[k][i] && !n[i])
            return true;
    }
    return false;
}

DWORD WINAPI LocaleNameToLCID(const WCHAR *name, DWORD flags)
{
    (void)flags;
    if (!locale_name_ok(name)) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return 0x409;
}

int WINAPI LCIDToLocaleName(DWORD lcid, WCHAR *buf, int len, DWORD flags)
{
    (void)flags;
    if (!IsValidLocale(lcid, 0)) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return out_w("en-US", buf, len);
}

BOOL WINAPI IsValidLocaleName(const WCHAR *name) { return locale_name_ok(name); }
int WINAPI GetUserDefaultLocaleName(WCHAR *buf, int len) { return out_w("en-US", buf, len); }
int WINAPI GetSystemDefaultLocaleName(WCHAR *buf, int len) { return out_w("en-US", buf, len); }

typedef BOOL (WINAPI *LOCALE_ENUMPROCEX)(WCHAR *, DWORD, LONG_PTR);
BOOL WINAPI EnumSystemLocalesEx(LOCALE_ENUMPROCEX proc, DWORD flags, LONG_PTR param, PVOID res)
{
    (void)res;
    WCHAR name[6] = { 'e', 'n', '-', 'U', 'S', 0 };
    proc(name, flags, param);
    return 1;
}

/* ------------------------------------------------------------ command line, environment */

static char *cmdline_a;

const WCHAR *WINAPI GetCommandLineW(void)
{
    static const WCHAR empty[1] = { 0 };
    RTL_USER_PROCESS_PARAMETERS *pp = nova_teb()->ProcessEnvironmentBlock->ProcessParameters;
    return pp && pp->CommandLine.Buffer ? pp->CommandLine.Buffer : empty;
}

const char *WINAPI GetCommandLineA(void)
{
    if (!cmdline_a) {
        const WCHAR *w = GetCommandLineW();
        int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
        char *a = RtlAllocateHeap(heap(), 0, (SIZE_T)n);
        if (a)
            WideCharToMultiByte(CP_ACP, 0, w, -1, a, n, NULL, NULL);
        cmdline_a = a ? a : (char *)"";
    }
    return cmdline_a;
}

#define MAX_ENV 64
static WCHAR *env[MAX_ENV];             /* "NAME=value" */
static int nenv = -1;
static volatile int env_lock;

static void elock(void)
{
    while (__atomic_exchange_n(&env_lock, 1, __ATOMIC_ACQUIRE))
        __builtin_ia32_pause();
}
static void eunlock(void) { __atomic_store_n(&env_lock, 0, __ATOMIC_RELEASE); }

static WCHAR *wdup_ascii(const char *s)
{
    size_t n = strlen(s);
    WCHAR *w = RtlAllocateHeap(heap(), 0, (n + 1) * 2);
    for (size_t i = 0; w && i <= n; i++)
        w[i] = (unsigned char)s[i];
    return w;
}

/* Must be called with env_lock held. */
static void env_init(void)
{
    if (nenv >= 0)
        return;
    static const char *const initial[] = {
        "PATH=C:\\apps;C:\\windows\\system32", "SystemRoot=C:\\windows",
        "windir=C:\\windows", "TEMP=C:\\temp", "TMP=C:\\temp", "OS=NovaOS",
        "USERNAME=nova", "COMPUTERNAME=NOVAOS",
    };
    nenv = 0;
    for (size_t i = 0; i < sizeof(initial) / sizeof(initial[0]); i++)
        if ((env[nenv] = wdup_ascii(initial[i])))
            nenv++;
}

/* Index of NAME in env (case-insensitive, like Windows), or -1. */
static int env_find(const WCHAR *name)
{
    for (int i = 0; i < nenv; i++) {
        int k = 0;
        while (name[k] && env[i][k] != '=' && to_lower(name[k]) == to_lower(env[i][k]))
            k++;
        if (!name[k] && env[i][k] == '=')
            return i;
    }
    return -1;
}

WCHAR *WINAPI GetEnvironmentStringsW(void)
{
    elock();
    env_init();
    size_t total = 1;
    for (int i = 0; i < nenv; i++)
        total += wlen(env[i]) + 1;
    WCHAR *block = RtlAllocateHeap(heap(), 0, total * 2), *p = block;
    for (int i = 0; block && i < nenv; i++) {
        size_t n = wlen(env[i]) + 1;
        memcpy(p, env[i], n * 2);
        p += n;
    }
    if (block)
        *p = 0;
    eunlock();
    return block;
}

char *WINAPI GetEnvironmentStringsA(void)
{
    WCHAR *w = GetEnvironmentStringsW();
    if (!w)
        return NULL;
    size_t n = 0;
    while (w[n] || w[n + 1])
        n++;
    n += 2;                                          /* both terminating NULs */
    char *a = RtlAllocateHeap(heap(), 0, n);
    if (a)
        WideCharToMultiByte(CP_ACP, 0, w, (int)n, a, (int)n, NULL, NULL);
    RtlFreeHeap(heap(), 0, w);
    return a;
}

BOOL WINAPI FreeEnvironmentStringsW(WCHAR *b) { return RtlFreeHeap(heap(), 0, b); }
BOOL WINAPI FreeEnvironmentStringsA(char *b) { return RtlFreeHeap(heap(), 0, b); }

DWORD WINAPI GetEnvironmentVariableW(const WCHAR *name, WCHAR *buf, DWORD size)
{
    elock();
    env_init();
    int i = env_find(name);
    if (i < 0) {
        eunlock();
        set_error(ERROR_ENVVAR_NOT_FOUND);
        return 0;
    }
    const WCHAR *v = env[i];
    while (*v != '=')
        v++;
    v++;
    DWORD n = (DWORD)wlen(v);
    if (n + 1 > size) {
        eunlock();
        return n + 1;                                /* size needed, incl. NUL */
    }
    memcpy(buf, v, (n + 1) * 2);
    eunlock();
    return n;
}

BOOL WINAPI SetEnvironmentVariableW(const WCHAR *name, const WCHAR *value)
{
    size_t ln = wlen(name), lv = value ? wlen(value) : 0;
    WCHAR *e = value ? RtlAllocateHeap(heap(), 0, (ln + lv + 2) * 2) : NULL;
    if (value && !e) {
        set_error(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    if (e) {
        memcpy(e, name, ln * 2);
        e[ln] = '=';
        memcpy(e + ln + 1, value, (lv + 1) * 2);
    }
    elock();
    env_init();
    int i = env_find(name);
    WCHAR *old = NULL;
    if (i >= 0) {
        old = env[i];
        if (e) {
            env[i] = e;
        } else {
            env[i] = env[--nenv];
        }
    } else if (e) {
        if (nenv >= MAX_ENV) {
            eunlock();
            RtlFreeHeap(heap(), 0, e);
            set_error(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        env[nenv++] = e;
    }
    eunlock();
    RtlFreeHeap(heap(), 0, old);
    return 1;
}

static WCHAR *to_wide(const char *a)
{
    if (!a)
        return NULL;
    int n = MultiByteToWideChar(CP_ACP, 0, a, -1, NULL, 0);
    WCHAR *w = RtlAllocateHeap(heap(), 0, (SIZE_T)n * 2);
    if (w)
        MultiByteToWideChar(CP_ACP, 0, a, -1, w, n);
    return w;
}

DWORD WINAPI GetEnvironmentVariableA(const char *name, char *buf, DWORD size)
{
    WCHAR *wn = to_wide(name), wv[1024];
    DWORD r = wn ? GetEnvironmentVariableW(wn, wv, 1024) : 0;
    RtlFreeHeap(heap(), 0, wn);
    if (!r || r >= 1024)
        return r;
    if (r + 1 > size)
        return r + 1;
    WideCharToMultiByte(CP_ACP, 0, wv, (int)r + 1, buf, (int)size, NULL, NULL);
    return r;
}

BOOL WINAPI SetEnvironmentVariableA(const char *name, const char *value)
{
    WCHAR *wn = to_wide(name), *wv = to_wide(value);
    BOOL r = wn && (!value || wv) ? SetEnvironmentVariableW(wn, wv) : 0;
    RtlFreeHeap(heap(), 0, wn);
    RtlFreeHeap(heap(), 0, wv);
    return r;
}

/* ------------------------------------------------------------ process / startup */

typedef struct {
    DWORD cb;
    PVOID lpReserved, lpDesktop, lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2;
    BYTE *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO;

void WINAPI GetStartupInfoA(STARTUPINFO *si)
{
    memset(si, 0, sizeof(*si));
    si->cb = sizeof(*si);
}

void WINAPI GetStartupInfoW(STARTUPINFO *si) { GetStartupInfoA(si); }

#define FILE_TYPE_UNKNOWN 0
#define FILE_TYPE_DISK    1
#define FILE_TYPE_CHAR    2

DWORD WINAPI GetFileType(HANDLE h)
{
    if (h == NOVA_HANDLE_STDIN || h == NOVA_HANDLE_STDOUT || h == NOVA_HANDLE_STDERR)
        return FILE_TYPE_CHAR;
    IO_STATUS_BLOCK io;
    BYTE info[24];
    if (NT_SUCCESS(NtQueryInformationFile(h, &io, info, sizeof(info), 5)))
        return FILE_TYPE_DISK;
    set_error(ERROR_INVALID_HANDLE);
    return FILE_TYPE_UNKNOWN;
}

BOOL WINAPI SetStdHandle(DWORD which, HANDLE h)
{
    (void)which; (void)h;
    return 1;                                        /* the console stays the console */
}

DWORD WINAPI GetModuleFileNameA(HMODULE m, char *buf, DWORD size)
{
    char name[128];
    if (!NT_SUCCESS(NovaLdrGetModuleName(m, name, sizeof(name)))) {
        set_error(ERROR_MOD_NOT_FOUND);
        return 0;
    }
    DWORD n = (DWORD)strlen(name);
    if (!size)
        return 0;
    if (n >= size) {                                 /* truncated, like Windows */
        memcpy(buf, name, size - 1);
        buf[size - 1] = 0;
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return size;
    }
    memcpy(buf, name, n + 1);
    return n;
}

DWORD WINAPI GetModuleFileNameW(HMODULE m, WCHAR *buf, DWORD size)
{
    char a[128];
    DWORD n = GetModuleFileNameA(m, a, sizeof(a));
    if (!n || !size)
        return 0;
    DWORD k = n < size ? n : size - 1;
    for (DWORD i = 0; i < k; i++)
        buf[i] = (unsigned char)a[i];
    buf[k] = 0;
    if (n >= size) {
        set_error(ERROR_INSUFFICIENT_BUFFER);
        return size;
    }
    return n;
}

static char *to_ascii(const WCHAR *w, char *buf, size_t size)
{
    size_t i = 0;
    for (; w[i] && i + 1 < size; i++)
        buf[i] = w[i] < 0x80 ? (char)w[i] : '?';
    buf[i] = 0;
    return buf;
}

HMODULE WINAPI GetModuleHandleW(const WCHAR *name)
{
    char a[128];
    return GetModuleHandleA(name ? to_ascii(name, a, sizeof(a)) : NULL);
}

HMODULE WINAPI LoadLibraryW(const WCHAR *name)
{
    char a[128];
    return LoadLibraryA(name ? to_ascii(name, a, sizeof(a)) : NULL);
}

HMODULE WINAPI LoadLibraryExA(const char *name, HANDLE file, DWORD flags)
{
    (void)file; (void)flags;
    return LoadLibraryA(name);
}

HMODULE WINAPI LoadLibraryExW(const WCHAR *name, HANDLE file, DWORD flags)
{
    (void)file; (void)flags;
    return LoadLibraryW(name);
}

/* ------------------------------------------------------------ version, CPU */

typedef struct {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
} OSVERSION_PREFIX;

/* NovaOS reports itself as Windows 10 (build 19045), like Wine's default. */
BOOL WINAPI GetVersionExW(OSVERSION_PREFIX *v)
{
    v->dwMajorVersion = 10;
    v->dwMinorVersion = 0;
    v->dwBuildNumber = 19045;
    v->dwPlatformId = 2;                             /* VER_PLATFORM_WIN32_NT */
    /* szCSDVersion (and the Ex fields) stay as the caller zeroed them. */
    return 1;
}

BOOL WINAPI GetVersionExA(OSVERSION_PREFIX *v) { return GetVersionExW(v); }
DWORD WINAPI GetVersion(void) { return (19045u << 16) | 10u; }

BOOL WINAPI IsProcessorFeaturePresent(DWORD f)
{
    switch (f) {
    case 2:   /* PF_COMPARE_EXCHANGE_DOUBLE */
    case 6:   /* PF_XMMI_INSTRUCTIONS_AVAILABLE (SSE) */
    case 8:   /* PF_RDTSC_INSTRUCTION_AVAILABLE */
    case 10:  /* PF_XMMI64_INSTRUCTIONS_AVAILABLE (SSE2) */
    case 12:  /* PF_NX_ENABLED */
    case 14:  /* PF_COMPARE_EXCHANGE128 */
        return 1;
    default:
        return 0;                                    /* incl. PF_FASTFAIL_AVAILABLE */
    }
}

static unsigned error_mode;
unsigned WINAPI SetErrorMode(unsigned mode)
{
    unsigned old = error_mode;
    error_mode = mode;
    return old;
}
unsigned WINAPI GetErrorMode(void) { return error_mode; }

BOOL WINAPI Beep(DWORD freq, DWORD ms) { (void)freq; (void)ms; return 1; }
void WINAPI DebugBreak(void) { __builtin_debugtrap(); }

/* ------------------------------------------------------------ time and date */

typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;

static uint64_t ft64(const FILETIME *f) { return ((uint64_t)f->dwHighDateTime << 32) | f->dwLowDateTime; }
static void ft_set(FILETIME *f, uint64_t v)
{
    f->dwLowDateTime = (DWORD)v;
    f->dwHighDateTime = (DWORD)(v >> 32);
}

void WINAPI GetSystemTimeAsFileTime(FILETIME *f)
{
    LARGE_INTEGER t;
    NtQuerySystemTime(&t);
    ft_set(f, (uint64_t)t.QuadPart);
}

void WINAPI GetSystemTimePreciseAsFileTime(FILETIME *f) { GetSystemTimeAsFileTime(f); }

/* Days since 1601-01-01 <-> civil date (proleptic Gregorian). */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468 + 134774;   /* 1970 -> 1601 offset */
}

BOOL WINAPI FileTimeToSystemTime(const FILETIME *f, SYSTEMTIME *st)
{
    uint64_t t = ft64(f);
    uint64_t ms = t / 10000;
    int64_t days = (int64_t)(ms / 86400000ull);
    uint64_t rem = ms % 86400000ull;
    int64_t z = days - 134774 + 719468;              /* civil_from_days */
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    st->wYear = (WORD)(y + (m <= 2));
    st->wMonth = (WORD)m;
    st->wDay = (WORD)d;
    st->wDayOfWeek = (WORD)((days + 1) % 7);         /* 1601-01-01 was a Monday */
    st->wHour = (WORD)(rem / 3600000);
    st->wMinute = (WORD)(rem / 60000 % 60);
    st->wSecond = (WORD)(rem / 1000 % 60);
    st->wMilliseconds = (WORD)(rem % 1000);
    return 1;
}

BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *st, FILETIME *f)
{
    if (st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31 || st->wHour > 23 ||
        st->wMinute > 59 || st->wSecond > 59 || st->wMilliseconds > 999) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int64_t days = days_from_civil(st->wYear, st->wMonth, st->wDay);
    uint64_t ms = (uint64_t)days * 86400000ull + st->wHour * 3600000ull + st->wMinute * 60000ull +
                  st->wSecond * 1000ull + st->wMilliseconds;
    ft_set(f, ms * 10000);
    return 1;
}

void WINAPI GetSystemTime(SYSTEMTIME *st)
{
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    FileTimeToSystemTime(&f, st);
}

void WINAPI GetLocalTime(SYSTEMTIME *st) { GetSystemTime(st); }   /* no time zones: UTC */

BOOL WINAPI FileTimeToLocalFileTime(const FILETIME *in, FILETIME *out) { *out = *in; return 1; }
BOOL WINAPI LocalFileTimeToFileTime(const FILETIME *in, FILETIME *out) { *out = *in; return 1; }

BOOL WINAPI SystemTimeToTzSpecificLocalTime(PVOID tz, const SYSTEMTIME *in, SYSTEMTIME *out)
{
    (void)tz;
    *out = *in;
    return 1;
}

BOOL WINAPI TzSpecificLocalTimeToSystemTime(PVOID tz, const SYSTEMTIME *in, SYSTEMTIME *out)
{
    (void)tz;
    *out = *in;
    return 1;
}

typedef struct {
    LONG Bias;
    WCHAR StandardName[32];
    SYSTEMTIME StandardDate;
    LONG StandardBias;
    WCHAR DaylightName[32];
    SYSTEMTIME DaylightDate;
    LONG DaylightBias;
} TIME_ZONE_INFORMATION;

DWORD WINAPI GetTimeZoneInformation(TIME_ZONE_INFORMATION *tz)
{
    memset(tz, 0, sizeof(*tz));
    tz->StandardName[0] = 'U';
    tz->StandardName[1] = 'T';
    tz->StandardName[2] = 'C';
    return 0;                                        /* TIME_ZONE_ID_UNKNOWN */
}

/* ------------------------------------------------------------ console */

static bool is_console(HANDLE h)
{
    return h == NOVA_HANDLE_STDIN || h == NOVA_HANDLE_STDOUT || h == NOVA_HANDLE_STDERR;
}

/* Input modes map to the kernel's line discipline: ENABLE_LINE_INPUT =
 * line editing, ENABLE_ECHO_INPUT = echo (only with line input, as on
 * Windows). Ctrl+C is always handled by the console (it ends the program).
 * Other flags are remembered and reported back but have no effect. */
#define ENABLE_PROCESSED_INPUT 0x1
#define ENABLE_LINE_INPUT      0x2
#define ENABLE_ECHO_INPUT      0x4
static DWORD in_extra;                           /* other input flags set by the program */
static DWORD out_mode = 0x3;                     /* processed output + wrap */

BOOL WINAPI GetConsoleMode(HANDLE h, DWORD *mode)
{
    if (!is_console(h)) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (h == NOVA_HANDLE_STDIN) {
        int64_t m = NovaConsole(CONSOLE_GETMODE, 0, NULL, 0);
        *mode = ENABLE_PROCESSED_INPUT | in_extra | (m & 1 ? ENABLE_LINE_INPUT : 0) |
                (m & 2 ? ENABLE_ECHO_INPUT : 0);
    } else {
        *mode = out_mode;
    }
    return 1;
}

BOOL WINAPI SetConsoleMode(HANDLE h, DWORD mode)
{
    if (!is_console(h)) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (h != NOVA_HANDLE_STDIN) {
        out_mode = mode;
        return 1;
    }
    if ((mode & ENABLE_ECHO_INPUT) && !(mode & ENABLE_LINE_INPUT)) {
        set_error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    in_extra = mode & ~(DWORD)(ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
    NovaConsole(CONSOLE_SETMODE,
                (mode & ENABLE_LINE_INPUT ? 1 : 0) | (mode & ENABLE_ECHO_INPUT ? 2 : 0), NULL, 0);
    return 1;
}

BOOL WINAPI SetConsoleCtrlHandler(PVOID handler, BOOL add) { (void)handler; (void)add; return 1; }

BOOL WINAPI WriteConsoleW(HANDLE h, const WCHAR *buf, DWORD n, DWORD *written, PVOID reserved)
{
    (void)reserved;
    char out[512];
    DWORD done = 0;
    while (done < n) {
        DWORD chunk = n - done > 120 ? 120 : n - done;
        int k = WideCharToMultiByte(CP_UTF8, 0, buf + done, (int)chunk, out, sizeof(out), NULL, NULL);
        IO_STATUS_BLOCK io;
        if (!NT_SUCCESS(NtWriteFile(h, NULL, NULL, NULL, &io, out, (ULONG)k, NULL, NULL))) {
            set_error(ERROR_INVALID_HANDLE);
            return 0;
        }
        done += chunk;
    }
    if (written)
        *written = n;
    return 1;
}

BOOL WINAPI FlushFileBuffers(HANDLE h) { (void)h; return 1; }

/* ------------------------------------------------------------ console input */

typedef struct {
    BOOL bKeyDown;
    WORD wRepeatCount, wVirtualKeyCode, wVirtualScanCode;
    union { WCHAR UnicodeChar; char AsciiChar; } uChar;
    DWORD dwControlKeyState;
} KEY_EVENT_RECORD;
typedef struct {
    WORD EventType;
    union { KEY_EVENT_RECORD KeyEvent; BYTE pad[16]; } Event;
} INPUT_RECORD;
#define KEY_EVENT 1
#define LEFT_ALT_PRESSED  0x02
#define LEFT_CTRL_PRESSED 0x08
#define SHIFT_PRESSED     0x10
#define ENHANCED_KEY      0x100

static bool is_stdin(HANDLE h)
{
    if (h == NOVA_HANDLE_STDIN)
        return 1;
    set_error(ERROR_INVALID_HANDLE);
    return 0;
}

/* Virtual-key code and scan code of a NovaOS key (US layout). */
static WORD key_vk(unsigned c, WORD *scan)
{
    static const char row1[] = "qwertyuiop", row2[] = "asdfghjkl", row3[] = "zxcvbnm";
    static const struct { unsigned char c; WORD vk, scan; } tab[] = {
        { '\n', 0x0D, 0x1C }, { '\b', 0x08, 0x0E }, { '\t', 0x09, 0x0F }, { 27, 0x1B, 0x01 },
        { ' ', 0x20, 0x39 }, { 0x80, 0x26, 0x48 }, { 0x81, 0x28, 0x50 }, { 0x82, 0x25, 0x4B },
        { 0x83, 0x27, 0x4D }, { 0x84, 0x24, 0x47 }, { 0x85, 0x23, 0x4F }, { 0x86, 0x2E, 0x53 },
        { 0x87, 0x21, 0x49 }, { 0x88, 0x22, 0x51 }, { 0x89, 0x2D, 0x52 },
        { ';', 0xBA, 0x27 }, { ':', 0xBA, 0x27 }, { '=', 0xBB, 0x0D }, { '+', 0xBB, 0x0D },
        { ',', 0xBC, 0x33 }, { '<', 0xBC, 0x33 }, { '-', 0xBD, 0x0C }, { '_', 0xBD, 0x0C },
        { '.', 0xBE, 0x34 }, { '>', 0xBE, 0x34 }, { '/', 0xBF, 0x35 }, { '?', 0xBF, 0x35 },
        { '`', 0xC0, 0x29 }, { '~', 0xC0, 0x29 }, { '[', 0xDB, 0x1A }, { '{', 0xDB, 0x1A },
        { '\\', 0xDC, 0x2B }, { '|', 0xDC, 0x2B }, { ']', 0xDD, 0x1B }, { '}', 0xDD, 0x1B },
        { '\'', 0xDE, 0x28 }, { '"', 0xDE, 0x28 },
        { '!', '1', 0x02 }, { '@', '2', 0x03 }, { '#', '3', 0x04 }, { '$', '4', 0x05 },
        { '%', '5', 0x06 }, { '^', '6', 0x07 }, { '&', '7', 0x08 }, { '*', '8', 0x09 },
        { '(', '9', 0x0A }, { ')', '0', 0x0B },
    };
    *scan = 0;
    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    if (c >= 'a' && c <= 'z') {
        for (int i = 0; row1[i]; i++)
            if (row1[i] == (char)c)
                *scan = (WORD)(0x10 + i);
        for (int i = 0; row2[i]; i++)
            if (row2[i] == (char)c)
                *scan = (WORD)(0x1E + i);
        for (int i = 0; row3[i]; i++)
            if (row3[i] == (char)c)
                *scan = (WORD)(0x2C + i);
        return (WORD)(c - 'a' + 'A');
    }
    if (c >= '1' && c <= '9') {
        *scan = (WORD)(0x02 + c - '1');
        return (WORD)c;
    }
    if (c == '0') {
        *scan = 0x0B;
        return '0';
    }
    if (c >= 0x90 && c < 0x9C) {                 /* F1..F12 */
        *scan = (WORD)(c < 0x9A ? 0x3B + c - 0x90 : 0x57 + c - 0x9A);
        return (WORD)(0x70 + c - 0x90);
    }
    for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
        if (tab[i].c == c) {
            *scan = tab[i].scan;
            return tab[i].vk;
        }
    return 0;
}

static bool strchr_k(const char *s, char c)
{
    for (; *s; s++)
        if (*s == c)
            return 1;
    return 0;
}

/* One key-down event (NovaOS reports key presses only, no releases). */
static void key_record(uint16_t key, INPUT_RECORD *r)
{
    unsigned c = key & 0xFF;
    memset(r, 0, sizeof(*r));
    r->EventType = KEY_EVENT;
    KEY_EVENT_RECORD *k = &r->Event.KeyEvent;
    k->bKeyDown = 1;
    k->wRepeatCount = 1;
    k->wVirtualKeyCode = key_vk(c, &k->wVirtualScanCode);
    WCHAR ch = 0;
    if (key & 0x200) {                           /* Ctrl+letter: control code */
        if ((c | 0x20) >= 'a' && (c | 0x20) <= 'z')
            ch = (WCHAR)((c | 0x20) - 'a' + 1);
    } else if (c == '\n') {
        ch = '\r';
    } else if (c < 0x80) {
        ch = (WCHAR)c;
    }
    k->uChar.UnicodeChar = ch;
    k->dwControlKeyState = (key & 0x100 ? SHIFT_PRESSED : 0) | (key & 0x200 ? LEFT_CTRL_PRESSED : 0) |
                           (key & 0x400 ? LEFT_ALT_PRESSED : 0) |
                           (c >= 0x80 && c < 0x90 ? ENHANCED_KEY : 0);
    /* Shift is implied by an upper-case letter or a shifted symbol. */
    if (!(key & 0x700) && ((c >= 'A' && c <= 'Z') || (c < 0x80 && c && strchr_k("~!@#$%^&*()_+{}|:\"<>?", (char)c))))
        k->dwControlKeyState |= SHIFT_PRESSED;
}

static BOOL read_input(HANDLE h, INPUT_RECORD *recs, DWORD n, DWORD *got, bool peek, bool ansi)
{
    if (!is_stdin(h))
        return 0;
    uint16_t keys[64];
    if (n > 64)
        n = 64;
    /* ReadConsoleInput waits for at least one event; Peek never waits. */
    int64_t r = n ? NovaConsole(CONSOLE_READKEYS, (peek ? CONSOLE_KEYS_PEEK : CONSOLE_KEYS_WAIT),
                                keys, n) : 0;
    if (r < 0) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    for (int64_t i = 0; i < r; i++) {
        key_record(keys[i], &recs[i]);
        if (ansi)
            recs[i].Event.KeyEvent.uChar.UnicodeChar &= 0xFF;
    }
    if (got)
        *got = (DWORD)r;
    return 1;
}

BOOL WINAPI ReadConsoleInputW(HANDLE h, INPUT_RECORD *r, DWORD n, DWORD *got)
{
    return read_input(h, r, n, got, 0, 0);
}

BOOL WINAPI ReadConsoleInputA(HANDLE h, INPUT_RECORD *r, DWORD n, DWORD *got)
{
    return read_input(h, r, n, got, 0, 1);
}

BOOL WINAPI PeekConsoleInputW(HANDLE h, INPUT_RECORD *r, DWORD n, DWORD *got)
{
    return read_input(h, r, n, got, 1, 0);
}

BOOL WINAPI PeekConsoleInputA(HANDLE h, INPUT_RECORD *r, DWORD n, DWORD *got)
{
    return read_input(h, r, n, got, 1, 1);
}

BOOL WINAPI GetNumberOfConsoleInputEvents(HANDLE h, DWORD *n)
{
    if (!is_stdin(h))
        return 0;
    int64_t r = NovaConsole(CONSOLE_PENDING, 0, NULL, 0);
    *n = r > 0 ? (DWORD)r : 0;
    return 1;
}

BOOL WINAPI FlushConsoleInputBuffer(HANDLE h)
{
    if (!is_stdin(h))
        return 0;
    NovaConsole(CONSOLE_FLUSH, 0, NULL, 0);
    return 1;
}

/* ReadConsole reads like ReadFile on the console handle (line or raw mode,
 * see ntdll's console_read); input is ASCII (US layout). */
BOOL WINAPI ReadConsoleA(HANDLE h, void *buf, DWORD n, DWORD *got, PVOID control)
{
    (void)control;
    if (!is_stdin(h))
        return 0;
    IO_STATUS_BLOCK io;
    NTSTATUS s = NtReadFile(h, NULL, NULL, NULL, &io, buf, n, NULL, NULL);
    if (got)
        *got = (DWORD)io.Information;
    if (s == STATUS_END_OF_FILE)
        return 1;                                /* 0 characters */
    if (!NT_SUCCESS(s)) {
        set_error(ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}

BOOL WINAPI ReadConsoleW(HANDLE h, WCHAR *buf, DWORD n, DWORD *got, PVOID control)
{
    char tmp[512];
    DWORD k = 0;
    if (n > sizeof(tmp))
        n = sizeof(tmp);
    if (!ReadConsoleA(h, tmp, n, &k, control))
        return 0;
    for (DWORD i = 0; i < k; i++)
        buf[i] = (WCHAR)(unsigned char)tmp[i];
    if (got)
        *got = k;
    return 1;
}

/* ------------------------------------------------------------ heaps, memory, misc */

HANDLE WINAPI HeapCreate(DWORD flags, SIZE_T initial, SIZE_T max)
{
    (void)initial; (void)max;
    HANDLE h = RtlCreateHeap(flags | HEAP_GROWABLE, NULL, 0, 0, NULL, NULL);
    if (!h)
        set_error(ERROR_NOT_ENOUGH_MEMORY);
    return h;
}

BOOL WINAPI HeapDestroy(HANDLE h) { return RtlDestroyHeap(h) == NULL; }
BOOL WINAPI HeapValidate(HANDLE h, DWORD flags, const void *p) { (void)h; (void)flags; (void)p; return 1; }
SIZE_T WINAPI HeapCompact(HANDLE h, DWORD flags) { (void)h; (void)flags; return 0; }
BOOL WINAPI HeapLock(HANDLE h) { (void)h; return 1; }
BOOL WINAPI HeapUnlock(HANDLE h) { (void)h; return 1; }

BOOL WINAPI HeapWalk(HANDLE h, PVOID entry)
{
    (void)h; (void)entry;
    set_error(259);                                  /* ERROR_NO_MORE_ITEMS */
    return 0;
}

BOOL WINAPI IsBadStringPtrA(const char *p, ULONG_PTR max);
BOOL WINAPI IsBadStringPtrA(const char *p, ULONG_PTR max) { (void)max; return p == NULL; }
BOOL WINAPI IsBadStringPtrW(const WCHAR *p, ULONG_PTR max) { (void)max; return p == NULL; }
BOOL WINAPI IsBadReadPtr(const void *p, ULONG_PTR n) { (void)n; return p == NULL; }
BOOL WINAPI IsBadWritePtr(void *p, ULONG_PTR n) { (void)n; return p == NULL; }

BOOL WINAPI InitializeCriticalSectionAndSpinCount(PVOID cs, DWORD spin)
{
    return NT_SUCCESS(RtlInitializeCriticalSectionEx(cs, spin, 0));
}

BOOL WINAPI InitializeCriticalSectionEx(PVOID cs, DWORD spin, DWORD flags)
{
    return NT_SUCCESS(RtlInitializeCriticalSectionEx(cs, spin, flags));
}

BOOL WINAPI TryEnterCriticalSection(PVOID cs) { return RtlTryEnterCriticalSection(cs) != 0; }

/* Fiber-local storage = thread-local storage while there are no fibers. */
typedef void (WINAPI *PFLS_CALLBACK)(PVOID);
DWORD WINAPI FlsAlloc(PFLS_CALLBACK cb) { (void)cb; return TlsAlloc(); }
BOOL WINAPI FlsFree(DWORD i) { return TlsFree(i); }
PVOID WINAPI FlsGetValue(DWORD i) { return TlsGetValue(i); }
BOOL WINAPI FlsSetValue(DWORD i, PVOID v) { return TlsSetValue(i, v); }

PVOID WINAPI EncodePointer(PVOID p) { return p; }
PVOID WINAPI DecodePointer(PVOID p) { return p; }

DLLIMPORT ULONG NTAPI NovaGetCurrentDirectory(WCHAR *, ULONG);
DLLIMPORT NTSTATUS NTAPI NovaSetCurrentDirectory(const WCHAR *, ULONG);

/* Like Windows: the length without the terminator, or the size needed. */
DWORD WINAPI GetCurrentDirectoryW(DWORD size, WCHAR *buf)
{
    WCHAR tmp[260];
    ULONG n = NovaGetCurrentDirectory(tmp, 260);
    if (n >= 260)
        return 0;
    if (!buf || size < n + 1)
        return n + 1;
    memcpy(buf, tmp, (n + 1) * sizeof(WCHAR));
    return n;
}

DWORD WINAPI GetCurrentDirectoryA(DWORD size, char *buf)
{
    WCHAR tmp[260];
    ULONG n = NovaGetCurrentDirectory(tmp, 260);
    if (n >= 260)
        return 0;
    if (!buf || size < n + 1)
        return n + 1;
    for (ULONG i = 0; i <= n; i++)
        buf[i] = (char)tmp[i];
    return n;
}

BOOL WINAPI SetCurrentDirectoryW(const WCHAR *path)
{
    ULONG n = 0;
    while (path && path[n])
        n++;
    NTSTATUS st = path ? NovaSetCurrentDirectory(path, n) : STATUS_INVALID_PARAMETER;
    if (NT_SUCCESS(st))
        return 1;
    set_error(RtlNtStatusToDosError(st));
    return 0;
}

BOOL WINAPI SetCurrentDirectoryA(const char *path)
{
    WCHAR w[260];
    int i = 0;
    for (; path && path[i] && i < 259; i++)
        w[i] = (unsigned char)path[i];
    w[i] = 0;
    return SetCurrentDirectoryW(w);
}

unsigned WINAPI GetSystemDirectoryA(char *buf, unsigned size) { int n = out_a("C:\\windows\\system32", buf, (int)size); return n ? (unsigned)n - 1 : 20; }
unsigned WINAPI GetWindowsDirectoryA(char *buf, unsigned size) { int n = out_a("C:\\windows", buf, (int)size); return n ? (unsigned)n - 1 : 11; }
DWORD WINAPI GetTempPathA(DWORD size, char *buf) { int n = out_a("C:\\temp\\", buf, (int)size); return n ? (DWORD)n - 1 : 9; }

DWORD WINAPI GetTempPathW(DWORD size, WCHAR *buf)
{
    static const char t[] = "C:\\temp\\";
    if (!buf || size < sizeof(t))
        return sizeof(t);
    for (unsigned i = 0; i < sizeof(t); i++)
        buf[i] = (unsigned char)t[i];
    return sizeof(t) - 1;
}

BOOL WINAPI VerifyConsoleIoHandle(HANDLE h) { return is_console(h); }
