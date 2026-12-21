/* winrun — runs Windows x64 PE executables on NovaOS (Phase 7.1).
 *
 *   run winrun <file.exe>      (the shell does this for "run <file.exe>")
 *
 * Loader: PE32+ only; sections are copied into memory from SYS_MAP,
 * base relocations (DIR64) applied, imports bound by name to the Win32 shim
 * functions below, section permissions set (W^X), then the entry point is
 * called with the Microsoft x64 calling convention.
 *
 * Not supported (yet): DLL loading, TLS callbacks, SEH/unwinding, the TEB
 * (gs:), Unicode (W) APIs, threads, files, the registry... An import that
 * is not implemented stops the program with a clear message.
 */
#include <nova.h>

#define WINAPI __attribute__((ms_abi))
typedef uint32_t DWORD;
typedef int32_t  BOOL;
typedef void    *HANDLE;

/* ------------------------------------------------------------ shim: kernel32 */

#define STD_INPUT_HANDLE  ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE  ((DWORD)-12)
#define HANDLE_STDOUT ((HANDLE)(uintptr_t)0x1001)
#define HANDLE_STDERR ((HANDLE)(uintptr_t)0x1002)
#define HANDLE_HEAP   ((HANDLE)(uintptr_t)0x2001)

static DWORD last_error;

static WINAPI HANDLE w_GetStdHandle(DWORD which)
{
    if (which == STD_OUTPUT_HANDLE)
        return HANDLE_STDOUT;
    if (which == STD_ERROR_HANDLE)
        return HANDLE_STDERR;
    return (HANDLE)(uintptr_t)-1;      /* INVALID_HANDLE_VALUE: no stdin yet */
}

static WINAPI BOOL w_WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *written,
                               void *overlapped)
{
    (void)overlapped;
    if (h != HANDLE_STDOUT && h != HANDLE_STDERR) {
        last_error = 6;                /* ERROR_INVALID_HANDLE */
        return 0;
    }
    long r = write(1, buf, n);
    if (written)
        *written = r > 0 ? (DWORD)r : 0;
    return r >= 0;
}

static WINAPI BOOL w_WriteConsoleA(HANDLE h, const void *buf, DWORD n, DWORD *written,
                                   void *reserved)
{
    return w_WriteFile(h, buf, n, written, reserved);
}

static WINAPI void w_ExitProcess(unsigned code)
{
    printf("winrun: ExitProcess(%u)\n", code);
    exit((int)code);
}

static WINAPI DWORD w_GetTickCount(void) { return (DWORD)uptime_ms(); }
static WINAPI uint64_t w_GetTickCount64(void) { return uptime_ms(); }
static WINAPI void w_Sleep(DWORD ms) { sleep_ms(ms); }
static WINAPI DWORD w_GetCurrentProcessId(void) { return (DWORD)getpid(); }
static WINAPI DWORD w_GetLastError(void) { return last_error; }
static WINAPI void w_SetLastError(DWORD e) { last_error = e; }
static WINAPI HANDLE w_GetProcessHeap(void) { return HANDLE_HEAP; }

static WINAPI void *w_HeapAlloc(HANDLE heap, DWORD flags, size_t bytes)
{
    (void)heap;
    void *p = malloc(bytes ? bytes : 1);
    if (p && (flags & 0x8))            /* HEAP_ZERO_MEMORY */
        memset(p, 0, bytes);
    return p;
}

static WINAPI BOOL w_HeapFree(HANDLE heap, DWORD flags, void *p)
{
    (void)heap; (void)flags;
    free(p);
    return 1;
}

static WINAPI void *w_VirtualAlloc(void *addr, size_t size, DWORD type, DWORD protect)
{
    (void)type; (void)protect;
    if (addr)
        return NULL;                   /* fixed addresses not supported */
    return nova_map(size);             /* zeroed, read/write */
}

static WINAPI BOOL w_VirtualFree(void *addr, size_t size, DWORD type)
{
    (void)addr; (void)size; (void)type;
    return 1;                          /* memory is returned at exit */
}

static WINAPI int w_lstrlenA(const char *s) { return s ? (int)strlen(s) : 0; }

/* ------------------------------------------------------------ shim: user32 */

#define IDOK 1

static WINAPI int w_MessageBoxA(HANDLE owner, const char *text, const char *caption,
                                unsigned type)
{
    (void)owner; (void)type;
    if (!caption)
        caption = "Message";
    if (!text)
        text = "";
    printf("winrun: MessageBoxA(\"%s\")\n", caption);

    nova_window win;
    const int W = 420, H = 170;
    if (nova_window_open(&win, W, H, caption) < 0)
        return IDOK;                   /* text mode: behave like "OK" */
    nova_clear(&win, NOVA_RGB(240, 240, 240));
    nova_fill_rect(&win, 0, H - 52, W, 52, NOVA_RGB(225, 225, 225));

    /* Word-wrap the text at ~48 characters per line. */
    int y = 22, col = 0;
    char line[64];
    for (const char *p = text;; p++) {
        if (*p == '\n' || *p == '\0' || col == 48) {
            line[col] = '\0';
            nova_draw_text(&win, 20, y, line, NOVA_RGB(20, 20, 20), 1);
            y += 20;
            col = 0;
            if (!*p || y > H - 70)
                break;
            if (*p == '\n')
                continue;
        }
        if (*p != '\r')
            line[col++] = *p;
    }

    const int bx = W - 110, by = H - 40, bw = 90, bh = 28;
    nova_fill_rect(&win, bx, by, bw, bh, NOVA_RGB(0, 103, 192));
    nova_draw_text(&win, bx + (bw - nova_text_width("OK", 1)) / 2, by + 6, "OK",
                   NOVA_RGB(255, 255, 255), 1);
    nova_window_present(&win);

    for (;;) {
        struct nova_event ev;
        while (nova_window_event(&win, &ev) == 1) {
            bool ok = ev.type == EV_CLOSE ||
                      (ev.type == EV_KEY && (ev.data == '\n' || ev.data == ' ')) ||
                      (ev.type == EV_MOUSE_DOWN && ev.x >= bx && ev.x < bx + bw &&
                       ev.y >= by && ev.y < by + bh);
            if (ok) {
                if (ev.type != EV_CLOSE)
                    nova_window_close(&win);
                printf("winrun: MessageBoxA -> IDOK\n");
                return IDOK;
            }
        }
        sleep_ms(10);
    }
}

/* ------------------------------------------------------------ export table */

struct export {
    const char *dll, *name;
    void *fn;
};

static const struct export exports[] = {
    { "kernel32.dll", "GetStdHandle", (void *)w_GetStdHandle },
    { "kernel32.dll", "WriteFile", (void *)w_WriteFile },
    { "kernel32.dll", "WriteConsoleA", (void *)w_WriteConsoleA },
    { "kernel32.dll", "ExitProcess", (void *)w_ExitProcess },
    { "kernel32.dll", "GetTickCount", (void *)w_GetTickCount },
    { "kernel32.dll", "GetTickCount64", (void *)w_GetTickCount64 },
    { "kernel32.dll", "Sleep", (void *)w_Sleep },
    { "kernel32.dll", "GetCurrentProcessId", (void *)w_GetCurrentProcessId },
    { "kernel32.dll", "GetLastError", (void *)w_GetLastError },
    { "kernel32.dll", "SetLastError", (void *)w_SetLastError },
    { "kernel32.dll", "GetProcessHeap", (void *)w_GetProcessHeap },
    { "kernel32.dll", "HeapAlloc", (void *)w_HeapAlloc },
    { "kernel32.dll", "HeapFree", (void *)w_HeapFree },
    { "kernel32.dll", "VirtualAlloc", (void *)w_VirtualAlloc },
    { "kernel32.dll", "VirtualFree", (void *)w_VirtualFree },
    { "kernel32.dll", "lstrlenA", (void *)w_lstrlenA },
    { "user32.dll", "MessageBoxA", (void *)w_MessageBoxA },
};

int strcmp_s(const char *a, const char *b);

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static bool name_eq_nocase(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

static void *find_export(const char *dll, const char *name)
{
    for (size_t i = 0; i < sizeof(exports) / sizeof(exports[0]); i++)
        if (name_eq_nocase(exports[i].dll, dll) && !strcmp_s(exports[i].name, name))
            return exports[i].fn;
    return NULL;
}

/* ------------------------------------------------------------ PE loader */

#define IMAGE_DOS_SIGNATURE 0x5A4D
#define IMAGE_NT_SIGNATURE  0x00004550
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x20B
#define SCN_MEM_EXECUTE 0x20000000u
#define SCN_MEM_WRITE   0x80000000u
#define REL_BASED_ABSOLUTE 0
#define REL_BASED_DIR64    10

struct coff_header {
    uint16_t machine, sections;
    uint32_t timestamp, symtab, symbols;
    uint16_t opt_size, characteristics;
} __attribute__((packed));

struct data_dir { uint32_t rva, size; } __attribute__((packed));

struct opt_header64 {
    uint16_t magic;
    uint8_t  linker_major, linker_minor;
    uint32_t code_size, data_size, bss_size, entry_rva, code_base;
    uint64_t image_base;
    uint32_t section_align, file_align;
    uint16_t os_major, os_minor, img_major, img_minor, sub_major, sub_minor;
    uint32_t win32_version, image_size, headers_size, checksum;
    uint16_t subsystem, dll_characteristics;
    uint64_t stack_reserve, stack_commit, heap_reserve, heap_commit;
    uint32_t loader_flags, dir_count;
    struct data_dir dirs[16];
} __attribute__((packed));

struct section_header {
    char     name[8];
    uint32_t vsize, rva, raw_size, raw_ptr, reloc_ptr, lines_ptr;
    uint16_t relocs, lines;
    uint32_t characteristics;
} __attribute__((packed));

struct import_desc {
    uint32_t lookup_rva, timestamp, forwarder, name_rva, iat_rva;
} __attribute__((packed));

static int fail(const char *what)
{
    printf("winrun: %s\n", what);
    return 2;
}

int strcmp_s(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int main(void)
{
    char file[256];
    if (nova_getarg(file, sizeof(file)) <= 0)
        return fail("usage: run winrun <program.exe>");

    long size = nova_file_read(file, NULL, 0);
    if (size < 0) {
        printf("winrun: cannot open '%s' (%ld)\n", file, size);
        return 2;
    }
    uint8_t *raw = malloc((size_t)size);
    if (!raw || nova_file_read(file, raw, (size_t)size) != size)
        return fail("cannot read the file");

    /* ---- headers ---- */
    if (size < 0x40 || *(uint16_t *)raw != IMAGE_DOS_SIGNATURE)
        return fail("not an MZ executable");
    uint32_t pe_off = *(uint32_t *)(raw + 0x3C);
    if (pe_off > (uint32_t)size - 4 - sizeof(struct coff_header) - sizeof(struct opt_header64) ||
        *(uint32_t *)(raw + pe_off) != IMAGE_NT_SIGNATURE)
        return fail("no PE header");
    struct coff_header *coff = (void *)(raw + pe_off + 4);
    struct opt_header64 *opt = (void *)(coff + 1);
    if (coff->machine != IMAGE_FILE_MACHINE_AMD64 || opt->magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return fail("only x64 (PE32+) executables are supported");
    struct section_header *sec = (void *)((uint8_t *)opt + coff->opt_size);
    if ((uint8_t *)(sec + coff->sections) > raw + size || opt->image_size > (64u << 20) ||
        opt->section_align != 0x1000)
        return fail("unsupported image layout");

    /* ---- map and copy ---- */
    uint8_t *image = nova_map(opt->image_size);
    if (!image)
        return fail("out of memory");
    memcpy(image, raw, opt->headers_size < (uint32_t)size ? opt->headers_size : (uint32_t)size);
    for (unsigned i = 0; i < coff->sections; i++) {
        struct section_header *s = &sec[i];
        uint32_t n = s->raw_size < s->vsize || !s->vsize ? s->raw_size : s->vsize;
        if ((uint64_t)s->rva + (s->vsize > n ? s->vsize : n) > opt->image_size ||
            (uint64_t)s->raw_ptr + n > (uint64_t)size)
            return fail("section outside the image");
        memcpy(image + s->rva, raw + s->raw_ptr, n);
    }
    printf("winrun: %s: %u sections, image %u KiB at %p (preferred %#lx)\n", file,
           coff->sections, opt->image_size / 1024, (void *)image, opt->image_base);

    /* ---- base relocations ---- */
    int64_t delta = (int64_t)((uint64_t)image - opt->image_base);
    struct data_dir rel = opt->dir_count > 5 ? opt->dirs[5] : (struct data_dir){ 0, 0 };
    /* No relocation table is fine (nothing to fix up) unless the linker
     * marked the image as having had its relocations stripped. */
    if (delta && !rel.size && (coff->characteristics & 0x0001))
        return fail("image has no relocations (RELOCS_STRIPPED) and cannot be moved");
    unsigned applied = 0;
    for (uint32_t off = 0; off + 8 <= rel.size;) {
        uint32_t page = *(uint32_t *)(image + rel.rva + off);
        uint32_t block = *(uint32_t *)(image + rel.rva + off + 4);
        if (block < 8 || off + block > rel.size)
            return fail("bad relocation block");
        uint16_t *e = (uint16_t *)(image + rel.rva + off + 8);
        for (uint32_t i = 0; i < (block - 8) / 2; i++) {
            unsigned type = e[i] >> 12, at = e[i] & 0xFFF;
            if (type == REL_BASED_ABSOLUTE)
                continue;
            if (type != REL_BASED_DIR64 || (uint64_t)page + at + 8 > opt->image_size)
                return fail("unsupported relocation type");
            *(uint64_t *)(image + page + at) += (uint64_t)delta;
            applied++;
        }
        off += block;
    }

    /* ---- imports ---- */
    struct data_dir imp = opt->dir_count > 1 ? opt->dirs[1] : (struct data_dir){ 0, 0 };
    unsigned bound = 0;
    for (struct import_desc *d = (void *)(image + imp.rva); imp.size && d->name_rva; d++) {
        const char *dll = (const char *)(image + d->name_rva);
        uint64_t *lookup = (uint64_t *)(image + (d->lookup_rva ? d->lookup_rva : d->iat_rva));
        uint64_t *iat = (uint64_t *)(image + d->iat_rva);
        for (; *lookup; lookup++, iat++) {
            if (*lookup >> 63) {
                printf("winrun: import by ordinal from %s is not supported\n", dll);
                return 3;
            }
            const char *name = (const char *)(image + (uint32_t)*lookup + 2);
            void *fn = find_export(dll, name);
            if (!fn) {
                printf("winrun: unsupported import %s!%s\n", dll, name);
                return 3;
            }
            *iat = (uint64_t)fn;
            bound++;
        }
    }

    /* ---- permissions: code R-X, writable data RW, the rest read-only ---- */
    nova_protect(image, opt->headers_size, 0);
    for (unsigned i = 0; i < coff->sections; i++) {
        struct section_header *s = &sec[i];
        uint32_t len = s->vsize ? s->vsize : s->raw_size;
        int prot = (s->characteristics & SCN_MEM_EXECUTE) ? PROT_EXEC :
                   (s->characteristics & SCN_MEM_WRITE) ? PROT_WRITE : 0;
        if ((s->characteristics & SCN_MEM_EXECUTE) && (s->characteristics & SCN_MEM_WRITE))
            return fail("writable code section (W+X) refused");
        if (len && nova_protect(image + s->rva, len, prot) < 0)
            return fail("cannot set section permissions");
    }
    printf("winrun: %u relocations, %u imports bound; starting at RVA %#x\n", applied,
           bound, opt->entry_rva);

    int (WINAPI *entry)(void) = (int (WINAPI *)(void))(image + opt->entry_rva);
    int rc = entry();
    printf("winrun: entry returned %d\n", rc);
    return rc;
}
