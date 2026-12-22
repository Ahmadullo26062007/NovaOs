/* kernel32.dll, part 4 (Phase 9.4): resources of PE images.
 *
 * FindResource walks the image's resource directory (data directory 2):
 * type -> name -> language (the first language is used). HRSRC points at
 * the IMAGE_RESOURCE_DATA_ENTRY, HGLOBAL at the data itself (resources
 * are part of the mapped image and are never freed). */
#include "nt.h"

typedef uint16_t WCHAR;
DLLIMPORT void NTAPI RtlSetLastWin32Error(ULONG);
HMODULE WINAPI GetModuleHandleA(const char *);

struct res_dir {
    DWORD characteristics, timestamp;
    WORD major, minor, named, ids;
};
struct res_entry { DWORD name, offset; };
struct res_data { DWORD rva, size, codepage, reserved; };

#define ERROR_RESOURCE_DATA_NOT_FOUND 1812
#define ERROR_RESOURCE_TYPE_NOT_FOUND 1813
#define ERROR_RESOURCE_NAME_NOT_FOUND 1814

static BYTE *res_root(BYTE *base, DWORD *size)
{
    BYTE *nt = base + *(DWORD *)(base + 0x3C);
    BYTE *opt = nt + 24;
    if (*(DWORD *)(opt + 108) <= 2)                  /* NumberOfRvaAndSizes */
        return NULL;
    DWORD rva = *(DWORD *)(opt + 112 + 2 * 8), sz = *(DWORD *)(opt + 112 + 2 * 8 + 4);
    if (!rva || !sz)
        return NULL;
    *size = sz;
    return base + rva;
}

static WCHAR upper(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

/* An entry in dir matching id (< 0x10000) or a case-insensitive name. */
static struct res_entry *find_entry(BYTE *root, struct res_dir *dir, const WCHAR *name, ULONG_PTR id)
{
    struct res_entry *e = (struct res_entry *)(dir + 1);
    int n = dir->named + dir->ids;
    for (int i = 0; i < n; i++) {
        if (name) {
            if (!(e[i].name & 0x80000000u))
                continue;
            WORD *s = (WORD *)(root + (e[i].name & 0x7FFFFFFF));
            WORD len = s[0], k = 0;
            while (k < len && name[k] && upper(name[k]) == upper(s[1 + k]))
                k++;
            if (k == len && !name[k])
                return &e[i];
        } else if (!(e[i].name & 0x80000000u) && e[i].name == id) {
            return &e[i];
        }
    }
    return NULL;
}

static struct res_dir *subdir(BYTE *root, struct res_entry *e)
{
    return e && (e->offset & 0x80000000u) ? (struct res_dir *)(root + (e->offset & 0x7FFFFFFF)) : NULL;
}

static bool is_id(const void *p) { return ((ULONG_PTR)p >> 16) == 0; }

/* "#123" names an integer resource, like on Windows. */
static const WCHAR *parse_name(const WCHAR *n, ULONG_PTR *id)
{
    if (is_id(n)) {
        *id = (ULONG_PTR)n;
        return NULL;
    }
    if (n[0] == '#') {
        ULONG_PTR v = 0;
        for (const WCHAR *p = n + 1; *p >= '0' && *p <= '9'; p++)
            v = v * 10 + (*p - '0');
        *id = v;
        return NULL;
    }
    return n;
}

PVOID WINAPI FindResourceExW(HMODULE module, const WCHAR *type, const WCHAR *name, WORD lang)
{
    (void)lang;
    BYTE *base = module ? (BYTE *)module : (BYTE *)GetModuleHandleA(NULL);
    DWORD size;
    BYTE *root = base ? res_root(base, &size) : NULL;
    if (!root) {
        RtlSetLastWin32Error(ERROR_RESOURCE_DATA_NOT_FOUND);
        return NULL;
    }
    ULONG_PTR tid = 0, nid = 0;
    const WCHAR *tn = parse_name(type, &tid), *nn = parse_name(name, &nid);
    struct res_dir *d1 = subdir(root, find_entry(root, (struct res_dir *)root, tn, tid));
    if (!d1) {
        RtlSetLastWin32Error(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return NULL;
    }
    struct res_dir *d2 = subdir(root, find_entry(root, d1, nn, nid));
    if (!d2 || d2->named + d2->ids == 0) {
        RtlSetLastWin32Error(ERROR_RESOURCE_NAME_NOT_FOUND);
        return NULL;
    }
    struct res_entry *lang_e = (struct res_entry *)(d2 + 1);   /* first language */
    if (lang_e->offset & 0x80000000u) {
        RtlSetLastWin32Error(ERROR_RESOURCE_DATA_NOT_FOUND);
        return NULL;
    }
    return root + lang_e->offset;
}

PVOID WINAPI FindResourceW(HMODULE module, const WCHAR *name, const WCHAR *type)
{
    return FindResourceExW(module, type, name, 0);
}

/* ANSI names -> UTF-16 (ASCII only) in a small buffer. */
static const WCHAR *wname(const char *a, WCHAR *buf)
{
    if (is_id(a))
        return (const WCHAR *)a;
    int i = 0;
    for (; a[i] && i < 63; i++)
        buf[i] = (unsigned char)a[i];
    buf[i] = 0;
    return buf;
}

PVOID WINAPI FindResourceA(HMODULE module, const char *name, const char *type)
{
    WCHAR n[64], t[64];
    return FindResourceExW(module, wname(type, t), wname(name, n), 0);
}

PVOID WINAPI FindResourceExA(HMODULE module, const char *type, const char *name, WORD lang)
{
    WCHAR n[64], t[64];
    return FindResourceExW(module, wname(type, t), wname(name, n), lang);
}

PVOID WINAPI LoadResource(HMODULE module, PVOID res)
{
    BYTE *base = module ? (BYTE *)module : (BYTE *)GetModuleHandleA(NULL);
    struct res_data *d = res;
    return base && d ? base + d->rva : NULL;
}

PVOID WINAPI LockResource(PVOID data) { return data; }
BOOL WINAPI FreeResource(PVOID data) { (void)data; return 0; }

DWORD WINAPI SizeofResource(HMODULE module, PVOID res)
{
    (void)module;
    struct res_data *d = res;
    return d ? d->size : 0;
}
