/* winrun — runs Windows x64 PE executables on NovaOS (Phase 7.1, 8.5a).
 *
 *   run winrun <file.exe>      (the shell does this for "run <file.exe>")
 *
 * PE loader: maps the executable and, recursively, the DLLs it imports
 * (ntdll.dll, kernel32.dll, ... are real PE DLLs in /apps), applies base
 * relocations, resolves imports by name and by ordinal through each DLL's
 * export table (forwarders like kernel32!HeapAlloc -> NTDLL.RtlAllocateHeap
 * included), sets section permissions (W^X), calls DllMain of every DLL in
 * dependency order and finally the entry point (Microsoft x64 ABI).
 *
 * LoadLibraryA / GetModuleHandleA / GetProcAddress reach this loader
 * through ntdll (NovaLdrSetOps). user32.dll is still built in here: it needs
 * the NovaOS window API, which is ELF-side.
 *
 * 8.5b: ntdll is loaded first and builds the PEB/TEB (gs:); every image
 * is registered with ntdll (implicit TLS, DLL_THREAD_ATTACH/DETACH) and
 * its TLS callbacks run before DllMain / the entry point.
 *
 * Not supported (yet): SEH/unwinding, unloading DLLs, Unicode (W) APIs,
 * files, the registry.
 */
#include <nova.h>

#define WINAPI __attribute__((ms_abi))
typedef uint32_t DWORD;
typedef int32_t  BOOL;
typedef void    *HANDLE;
typedef int32_t  NTSTATUS;

#define STATUS_SUCCESS              0
#define STATUS_INVALID_HANDLE       ((NTSTATUS)0xC0000008)
#define STATUS_NO_MEMORY            ((NTSTATUS)0xC0000017)
#define STATUS_PROCEDURE_NOT_FOUND  ((NTSTATUS)0xC000007A)
#define STATUS_INVALID_IMAGE_FORMAT ((NTSTATUS)0xC000007B)
#define STATUS_DLL_NOT_FOUND        ((NTSTATUS)0xC0000135)
#define STATUS_DLL_INIT_FAILED      ((NTSTATUS)0xC0000142)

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

/* ------------------------------------------------------------ PE structures */

#define IMAGE_DOS_SIGNATURE 0x5A4D
#define IMAGE_NT_SIGNATURE  0x00004550
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x20B
#define IMAGE_FILE_RELOCS_STRIPPED 0x0001
#define IMAGE_FILE_DLL      0x2000
#define SCN_MEM_EXECUTE 0x20000000u
#define SCN_MEM_WRITE   0x80000000u
#define REL_BASED_ABSOLUTE 0
#define REL_BASED_DIR64    10
#define DIR_EXPORT 0
#define DIR_IMPORT 1
#define DIR_RELOC  5
#define DIR_TLS    9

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

struct tls_dir64 {
    uint64_t start, end, index, callbacks;   /* virtual addresses (relocated) */
    uint32_t zero_fill, characteristics;
} __attribute__((packed));

struct export_dir {
    uint32_t characteristics, timestamp;
    uint16_t major, minor;
    uint32_t name_rva, ordinal_base, nfuncs, nnames, funcs_rva, names_rva, ords_rva;
} __attribute__((packed));

/* ------------------------------------------------------------ modules */

struct builtin_export {
    const char *name;
    void *fn;
};

struct module {
    char name[64];                      /* lower case, e.g. "kernel32.dll" */
    uint8_t *base;                      /* NULL for a built-in module */
    uint32_t size;
    struct coff_header *coff;
    struct opt_header64 *opt;
    const struct builtin_export *builtin;
    size_t nbuiltin;
    bool is_dll, attached;
    int refs;
    struct module *next;
};

static const struct builtin_export user32_exports[] = {
    { "MessageBoxA", (void *)w_MessageBoxA },
};

static struct module *modules, *exe;
static struct module *init_queue[64];   /* DLLs waiting for DllMain, deps first */
static int ninit;
static int load_depth;

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int strcmp_s(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

/* "C:\x\KERNEL32" -> "kernel32.dll" (lower case, no path, default .dll). */
static bool normalize(const char *in, char *out, size_t size)
{
    const char *s = in;
    for (const char *p = in; *p; p++)
        if (*p == '\\' || *p == '/')
            s = p + 1;
    size_t n = 0;
    bool dot = false;
    for (; *s; s++) {
        if (n + 1 >= size)
            return false;
        dot |= *s == '.';
        out[n++] = (char)lower(*s);
    }
    if (!dot) {
        if (n + 5 > size)
            return false;
        memcpy(out + n, ".dll", 4);
        n += 4;
    }
    out[n] = '\0';
    return n > 0;
}

/* API sets: virtual DLL names that Windows resolves to a host DLL through
 * its API-set schema. NovaOS maps the C runtime sets to ucrtbase.dll and
 * the core/extension sets to kernel32.dll. */
static bool starts(const char *s, const char *p)
{
    while (*p)
        if (*s++ != *p++)
            return false;
    return true;
}

static bool apiset_map(char *norm, size_t size)
{
    const char *host = starts(norm, "api-ms-win-crt-") ? "ucrtbase.dll" :
                       (starts(norm, "api-ms-win-core-") || starts(norm, "ext-ms-win-")) ? "kernel32.dll"
                                                                                       : NULL;
    if (!host || strlen(host) + 1 > size)
        return false;
    memcpy(norm, host, strlen(host) + 1);
    return true;
}

static bool normalize_dll(const char *in, char *out, size_t size)
{
    if (!normalize(in, out, size))
        return false;
    apiset_map(out, size);
    return true;
}

static struct module *find_module(const char *name)
{
    char norm[64];
    if (!normalize_dll(name, norm, sizeof(norm)))
        return NULL;
    for (struct module *m = modules; m; m = m->next)
        if (!strcmp_s(m->name, norm))
            return m;
    return NULL;
}

/* The HMODULE of a module: its base, or for a built-in one the descriptor. */
static void *module_handle(struct module *m) { return m->base ? (void *)m->base : (void *)m; }

static struct module *module_by_handle(void *h)
{
    for (struct module *m = modules; m; m = m->next)
        if (h && module_handle(m) == h)
            return m;
    return NULL;
}

static bool rva_ok(struct module *m, uint32_t rva, uint32_t len)
{
    return (uint64_t)rva + len <= m->size;
}

static struct section_header *sections_of(struct module *m)
{
    return (struct section_header *)((uint8_t *)m->opt + m->coff->opt_size);
}

/* Reads, validates and maps a PE32+ file, then applies base relocations. */
static NTSTATUS map_image(struct module *m, const char *file)
{
    long size = nova_file_read(file, NULL, 0);
    if (size < 0)
        return STATUS_DLL_NOT_FOUND;
    uint8_t *raw = malloc((size_t)size);
    if (!raw)
        return STATUS_NO_MEMORY;
    if (nova_file_read(file, raw, (size_t)size) != size) {
        free(raw);
        return STATUS_DLL_NOT_FOUND;
    }

    NTSTATUS st = STATUS_INVALID_IMAGE_FORMAT;
    const char *why = NULL;
    uint32_t pe_off = size >= 0x40 ? *(uint32_t *)(raw + 0x3C) : 0;
    if (size < 0x40 || *(uint16_t *)raw != IMAGE_DOS_SIGNATURE) {
        why = "not an MZ executable";
        goto out;
    }
    if (pe_off > (uint32_t)size - 4 - sizeof(struct coff_header) - sizeof(struct opt_header64) ||
        *(uint32_t *)(raw + pe_off) != IMAGE_NT_SIGNATURE) {
        why = "no PE header";
        goto out;
    }
    struct coff_header *coff = (void *)(raw + pe_off + 4);
    struct opt_header64 *opt = (void *)(coff + 1);
    if (coff->machine != IMAGE_FILE_MACHINE_AMD64 || opt->magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        why = "only x64 (PE32+) images are supported";
        goto out;
    }
    struct section_header *sec = (void *)((uint8_t *)opt + coff->opt_size);
    if ((uint8_t *)(sec + coff->sections) > raw + size || opt->image_size > (64u << 20) ||
        opt->section_align != 0x1000 || opt->headers_size > opt->image_size ||
        (uint8_t *)(sec + coff->sections) - raw > (long)opt->headers_size) {
        why = "unsupported image layout";
        goto out;
    }

    uint8_t *image = nova_map(opt->image_size);
    if (!image) {
        st = STATUS_NO_MEMORY;
        why = "out of memory";
        goto out;
    }
    memcpy(image, raw, opt->headers_size < (uint32_t)size ? opt->headers_size : (uint32_t)size);
    for (unsigned i = 0; i < coff->sections; i++) {
        struct section_header *s = &sec[i];
        uint32_t n = s->raw_size < s->vsize || !s->vsize ? s->raw_size : s->vsize;
        if ((uint64_t)s->rva + (s->vsize > n ? s->vsize : n) > opt->image_size ||
            (uint64_t)s->raw_ptr + n > (uint64_t)size) {
            why = "section outside the image";
            goto out;
        }
        memcpy(image + s->rva, raw + s->raw_ptr, n);
    }
    m->base = image;
    m->size = opt->image_size;
    m->coff = (void *)(image + pe_off + 4);
    m->opt = (void *)(m->coff + 1);
    m->is_dll = (coff->characteristics & IMAGE_FILE_DLL) != 0;
    opt = m->opt;

    /* Base relocations. No table is fine (nothing to fix up) unless the
     * linker marked the image as having had its relocations stripped. */
    int64_t delta = (int64_t)((uint64_t)image - opt->image_base);
    struct data_dir rel = opt->dir_count > DIR_RELOC ? opt->dirs[DIR_RELOC] : (struct data_dir){ 0, 0 };
    if (delta && !rel.size && (coff->characteristics & IMAGE_FILE_RELOCS_STRIPPED)) {
        why = "image has no relocations (RELOCS_STRIPPED) and cannot be moved";
        goto out;
    }
    if (rel.size && !rva_ok(m, rel.rva, rel.size)) {
        why = "bad relocation directory";
        goto out;
    }
    unsigned applied = 0;
    for (uint32_t off = 0; off + 8 <= rel.size;) {
        uint32_t page = *(uint32_t *)(image + rel.rva + off);
        uint32_t block = *(uint32_t *)(image + rel.rva + off + 4);
        if (block < 8 || off + block > rel.size) {
            why = "bad relocation block";
            goto out;
        }
        uint16_t *e = (uint16_t *)(image + rel.rva + off + 8);
        for (uint32_t i = 0; i < (block - 8) / 2; i++) {
            unsigned type = e[i] >> 12, at = e[i] & 0xFFF;
            if (type == REL_BASED_ABSOLUTE)
                continue;
            if (type != REL_BASED_DIR64 || (uint64_t)page + at + 8 > opt->image_size) {
                why = "unsupported relocation type";
                goto out;
            }
            *(uint64_t *)(image + page + at) += (uint64_t)delta;
            applied++;
        }
        off += block;
    }
    printf("winrun: %s: %u sections, image %u KiB at %p (preferred %#lx), %u relocations\n",
           m->name, coff->sections, opt->image_size / 1024, (void *)image, opt->image_base, applied);
    st = STATUS_SUCCESS;
out:
    if (why)
        printf("winrun: %s: %s\n", m->name, why);
    free(raw);
    return st;
}

static NTSTATUS load_module(const char *name, struct module **out);

/* Finds an export by name, or by ordinal when name == NULL; follows
 * forwarders ("NTDLL.RtlAllocateHeap", "X.#12") into other DLLs. */
static NTSTATUS resolve_export(struct module *m, const char *name, uint32_t ordinal, void **addr,
                               int depth)
{
    if (depth > 8)
        return STATUS_PROCEDURE_NOT_FOUND;
    if (m->builtin) {
        for (size_t i = 0; name && i < m->nbuiltin; i++)
            if (!strcmp_s(m->builtin[i].name, name)) {
                *addr = m->builtin[i].fn;
                return STATUS_SUCCESS;
            }
        return STATUS_PROCEDURE_NOT_FOUND;
    }
    struct data_dir dir = m->opt->dir_count > DIR_EXPORT ? m->opt->dirs[DIR_EXPORT]
                                                        : (struct data_dir){ 0, 0 };
    if (!dir.size || !rva_ok(m, dir.rva, sizeof(struct export_dir)))
        return STATUS_PROCEDURE_NOT_FOUND;
    struct export_dir *ed = (void *)(m->base + dir.rva);
    if (!rva_ok(m, ed->funcs_rva, ed->nfuncs * 4) || !rva_ok(m, ed->names_rva, ed->nnames * 4) ||
        !rva_ok(m, ed->ords_rva, ed->nnames * 2))
        return STATUS_INVALID_IMAGE_FORMAT;
    uint32_t *funcs = (void *)(m->base + ed->funcs_rva);
    uint32_t *names = (void *)(m->base + ed->names_rva);
    uint16_t *ords = (void *)(m->base + ed->ords_rva);

    uint32_t index = UINT32_MAX;
    if (name) {
        for (uint32_t i = 0; i < ed->nnames; i++)
            if (rva_ok(m, names[i], 1) && !strcmp_s((const char *)m->base + names[i], name)) {
                index = ords[i];
                break;
            }
    } else if (ordinal >= ed->ordinal_base) {
        index = ordinal - ed->ordinal_base;
    }
    if (index >= ed->nfuncs || !funcs[index] || !rva_ok(m, funcs[index], 1))
        return STATUS_PROCEDURE_NOT_FOUND;

    uint32_t rva = funcs[index];
    if (rva < dir.rva || rva >= dir.rva + dir.size) {
        *addr = m->base + rva;
        return STATUS_SUCCESS;
    }
    /* Forwarder string inside the export directory: "DLL.Function". */
    const char *fwd = (const char *)m->base + rva;
    const char *dot = NULL;
    for (const char *p = fwd; *p && p < (const char *)m->base + dir.rva + dir.size; p++)
        if (*p == '.')
            dot = p;
    if (!dot || dot == fwd || dot - fwd >= 60)
        return STATUS_INVALID_IMAGE_FORMAT;
    char dll[64];
    memcpy(dll, fwd, (size_t)(dot - fwd));
    dll[dot - fwd] = '\0';
    struct module *target;
    NTSTATUS st = load_module(dll, &target);
    if (st)
        return st;
    if (dot[1] == '#') {
        uint32_t ord = 0;
        for (const char *p = dot + 2; *p >= '0' && *p <= '9'; p++)
            ord = ord * 10 + (uint32_t)(*p - '0');
        return resolve_export(target, NULL, ord, addr, depth + 1);
    }
    return resolve_export(target, dot + 1, 0, addr, depth + 1);
}

/* ------------------------------------------------------------ import stubs
 *
 * An import the DLL does not export is bound to a stub (as Wine does):
 * the image loads, and only a call to the missing function stops the
 * process with its name. Each stub is
 *     mov rcx, <struct missing *> ; mov rax, missing_called ; jmp rax
 * in pages that are made read+execute (W^X) before any code runs. */

struct missing {
    const char *dll, *name;
    unsigned ordinal;
};

static WINAPI __attribute__((noreturn)) void missing_called(struct missing *m)
{
    if (m->name)
        printf("winrun: unsupported import %s!%s called (not implemented)\n", m->dll, m->name);
    else
        printf("winrun: unsupported import %s!#%u called (not implemented)\n", m->dll, m->ordinal);
    exit(3);
}

#define STUB_SIZE 32
static uint8_t *stub_page;               /* current page, still writable */
static unsigned stub_used;

static void *make_stub(const char *dll, const char *name, unsigned ordinal)
{
    struct missing *m = malloc(sizeof(*m));
    if (!m)
        return NULL;
    m->dll = dll;
    m->name = name;
    m->ordinal = ordinal;
    if (!stub_page || stub_used + STUB_SIZE > 4096) {
        stub_page = nova_map(4096);
        stub_used = 0;
        if (!stub_page)
            return NULL;
    }
    uint8_t *p = stub_page + stub_used;
    stub_used += STUB_SIZE;
    uint64_t a = (uint64_t)m, f = (uint64_t)missing_called;
    p[0] = 0x48; p[1] = 0xB9; memcpy(p + 2, &a, 8);          /* mov rcx, imm64 */
    p[10] = 0x48; p[11] = 0xB8; memcpy(p + 12, &f, 8);       /* mov rax, imm64 */
    p[20] = 0xFF; p[21] = 0xE0;                               /* jmp rax */
    return p;
}

/* Seals the current stub page (read+execute); later stubs use a new one. */
static void seal_stubs(void)
{
    if (stub_page && stub_used) {
        nova_protect(stub_page, 4096, PROT_EXEC);
        stub_page = NULL;
    }
}

static NTSTATUS bind_imports(struct module *m, unsigned *bound)
{
    unsigned stubs = 0;
    struct data_dir imp = m->opt->dir_count > DIR_IMPORT ? m->opt->dirs[DIR_IMPORT]
                                                        : (struct data_dir){ 0, 0 };
    *bound = 0;
    if (!imp.size)
        return STATUS_SUCCESS;
    for (struct import_desc *d = (void *)(m->base + imp.rva);; d++) {
        if (!rva_ok(m, (uint32_t)((uint8_t *)d - m->base), sizeof(*d)))
            return STATUS_INVALID_IMAGE_FORMAT;
        if (!d->name_rva)
            break;
        if (!rva_ok(m, d->name_rva, 1) || !rva_ok(m, d->iat_rva, 8))
            return STATUS_INVALID_IMAGE_FORMAT;
        const char *dll = (const char *)(m->base + d->name_rva);
        struct module *dep;
        NTSTATUS st = load_module(dll, &dep);
        if (st) {
            printf("winrun: %s needs %s, which could not be loaded\n", m->name, dll);
            return st;
        }
        uint32_t lrva = d->lookup_rva ? d->lookup_rva : d->iat_rva;
        for (uint32_t i = 0;; i++) {
            if (!rva_ok(m, lrva + i * 8, 8) || !rva_ok(m, d->iat_rva + i * 8, 8))
                return STATUS_INVALID_IMAGE_FORMAT;
            uint64_t entry = ((uint64_t *)(m->base + lrva))[i];
            uint64_t *iat = (uint64_t *)(m->base + d->iat_rva) + i;
            if (!entry)
                break;
            void *fn = NULL;
            if (entry >> 63) {
                st = resolve_export(dep, NULL, (uint32_t)(entry & 0xFFFF), &fn, 0);
                if (st) {
                    if (!(fn = make_stub(dll, NULL, (unsigned)(entry & 0xFFFF))))
                        return STATUS_NO_MEMORY;
                    stubs++;
                }
            } else {
                if (!rva_ok(m, (uint32_t)entry + 2, 1))
                    return STATUS_INVALID_IMAGE_FORMAT;
                const char *name = (const char *)(m->base + (uint32_t)entry + 2);
                st = resolve_export(dep, name, 0, &fn, 0);
                if (st) {
                    if (!(fn = make_stub(dll, name, 0)))
                        return STATUS_NO_MEMORY;
                    stubs++;
                }
            }
            *iat = (uint64_t)fn;
            (*bound)++;
        }
    }
    seal_stubs();
    if (stubs)
        printf("winrun: %s: %u imports not implemented (stubs: a call stops the program)\n",
               m->name, stubs);
    return STATUS_SUCCESS;
}

/* Section permissions: code R-X, writable data RW, the rest read-only. */
static NTSTATUS protect_image(struct module *m)
{
    nova_protect(m->base, m->opt->headers_size, 0);
    struct section_header *sec = sections_of(m);
    for (unsigned i = 0; i < m->coff->sections; i++) {
        struct section_header *s = &sec[i];
        uint32_t len = s->vsize ? s->vsize : s->raw_size;
        if ((s->characteristics & SCN_MEM_EXECUTE) && (s->characteristics & SCN_MEM_WRITE)) {
            printf("winrun: %s: writable code section (W+X) refused\n", m->name);
            return STATUS_INVALID_IMAGE_FORMAT;
        }
        int prot = (s->characteristics & SCN_MEM_EXECUTE) ? PROT_EXEC :
                   (s->characteristics & SCN_MEM_WRITE) ? PROT_WRITE : 0;
        if (len && nova_protect(m->base + s->rva, len, prot) < 0) {
            printf("winrun: %s: cannot set section permissions\n", m->name);
            return STATUS_INVALID_IMAGE_FORMAT;
        }
    }
    return STATUS_SUCCESS;
}

static void unlink_module(struct module *m)
{
    for (struct module **pp = &modules; *pp; pp = &(*pp)->next)
        if (*pp == m) {
            *pp = m->next;
            return;
        }
}

static void init_ntdll(struct module *ntdll);
static NTSTATUS register_image(struct module *m, void *dll_main);
static void tls_callbacks(struct module *m, DWORD reason);

/* Loads a DLL and its dependencies (or finds it already loaded). DllMain
 * is not called here: run_dll_mains() does that, dependencies first. */
static NTSTATUS load_module(const char *name, struct module **out)
{
    struct module *m = find_module(name);
    if (m) {
        m->refs++;
        *out = m;
        return STATUS_SUCCESS;
    }
    if (load_depth > 16)
        return STATUS_DLL_NOT_FOUND;
    m = malloc(sizeof(*m));
    if (!m)
        return STATUS_NO_MEMORY;
    memset(m, 0, sizeof(*m));
    if (!normalize_dll(name, m->name, sizeof(m->name)))
        return STATUS_DLL_NOT_FOUND;
    m->refs = 1;

    if (nova_file_read(m->name, NULL, 0) < 0) {
        if (!strcmp_s(m->name, "user32.dll")) {
            m->builtin = user32_exports;
            m->nbuiltin = sizeof(user32_exports) / sizeof(user32_exports[0]);
            m->is_dll = m->attached = true;
            m->next = modules;
            modules = m;
            printf("winrun: %s: built in (NovaOS window API)\n", m->name);
            *out = m;
            return STATUS_SUCCESS;
        }
        printf("winrun: cannot find %s\n", m->name);
        return STATUS_DLL_NOT_FOUND;
    }

    NTSTATUS st = map_image(m, m->name);
    if (!st && !m->is_dll) {
        printf("winrun: %s is not a DLL\n", m->name);
        st = STATUS_INVALID_IMAGE_FORMAT;
    }
    if (st)
        return st;
    /* In the list before its imports are bound, so cycles terminate. */
    m->next = modules;
    modules = m;
    unsigned bound;
    load_depth++;
    st = bind_imports(m, &bound);
    load_depth--;
    if (!st)
        st = protect_image(m);
    if (st) {
        unlink_module(m);                 /* its pages stay mapped until exit */
        return st;
    }
    if (ninit < (int)(sizeof(init_queue) / sizeof(init_queue[0])))
        init_queue[ninit++] = m;
    printf("winrun: loaded %s, %u imports bound\n", m->name, bound);
    if (!strcmp_s(m->name, "ntdll.dll"))
        init_ntdll(m);
    *out = m;
    return STATUS_SUCCESS;
}

/* Calls DllMain(PROCESS_ATTACH) of every DLL loaded since the last call,
 * in load-completion order (a DLL's imports complete before it does). */
static NTSTATUS run_dll_mains(bool static_load)
{
    NTSTATUS result = STATUS_SUCCESS;
    for (int i = 0; i < ninit; i++) {
        struct module *m = init_queue[i];
        if (m->attached)
            continue;
        m->attached = true;
        BOOL (WINAPI *dll_main)(void *, DWORD, void *) = m->opt->entry_rva ?
            (BOOL (WINAPI *)(void *, DWORD, void *))(m->base + m->opt->entry_rva) : NULL;
        if (register_image(m, (void *)dll_main)) {
            result = STATUS_DLL_INIT_FAILED;
            continue;
        }
        tls_callbacks(m, 1);
        if (!dll_main)
            continue;
        BOOL ok = dll_main(m->base, 1, static_load ? (void *)1 : NULL);
        printf("winrun: DllMain(%s, PROCESS_ATTACH) -> %d\n", m->name, ok);
        if (!ok)
            result = STATUS_DLL_INIT_FAILED;
    }
    ninit = 0;
    return result;
}

/* ------------------------------------------------------------ loader API for ntdll */

struct nova_ldr_ops {
    NTSTATUS (WINAPI *load_dll)(const char *name, void **module);
    NTSTATUS (WINAPI *get_dll_handle)(const char *name, void **module);
    NTSTATUS (WINAPI *get_proc)(void *module, const char *name, uint32_t ordinal, void **address);
    NTSTATUS (WINAPI *unload_dll)(void *module);
    NTSTATUS (WINAPI *get_module_name)(void *module, char *buf, uint32_t size);
};

static WINAPI NTSTATUS ldr_load_dll(const char *name, void **module)
{
    struct module *m;
    NTSTATUS st = load_module(name, &m);
    if (st)
        return st;
    st = run_dll_mains(false);
    if (st)
        return st;
    *module = module_handle(m);
    return STATUS_SUCCESS;
}

static WINAPI NTSTATUS ldr_get_dll_handle(const char *name, void **module)
{
    struct module *m = name ? find_module(name) : exe;
    if (!m)
        return STATUS_DLL_NOT_FOUND;
    *module = module_handle(m);
    return STATUS_SUCCESS;
}

static WINAPI NTSTATUS ldr_get_proc(void *module, const char *name, uint32_t ordinal, void **address)
{
    struct module *m = module_by_handle(module);
    if (!m)
        return STATUS_INVALID_HANDLE;
    NTSTATUS st = resolve_export(m, name, ordinal, address, 0);
    if (!st)
        st = run_dll_mains(false);        /* a forwarder may have loaded a DLL */
    return st;
}

/* DLLs are never unmapped yet; only the reference count drops. */
static WINAPI NTSTATUS ldr_unload_dll(void *module)
{
    struct module *m = module_by_handle(module);
    if (!m || !m->is_dll)
        return STATUS_INVALID_HANDLE;
    if (m->refs > 0)
        m->refs--;
    return STATUS_SUCCESS;
}

/* Windows programs see their files under C:\apps (the NovaOS /apps). */
static WINAPI NTSTATUS ldr_get_module_name(void *module, char *buf, uint32_t size)
{
    struct module *m = module ? module_by_handle(module) : exe;
    if (!m)
        return STATUS_INVALID_HANDLE;
    snprintf(buf, size, "C:\\apps\\%s", m->name);
    return STATUS_SUCCESS;
}

static const struct nova_ldr_ops ldr_ops = {
    ldr_load_dll, ldr_get_dll_handle, ldr_get_proc, ldr_unload_dll, ldr_get_module_name,
};
static char exe_path[96];

/* ntdll exports used by the loader. */
static NTSTATUS (WINAPI *ntdll_register)(void *base, void *dll_main, const void *tls_dir);

/* Called as soon as ntdll is mapped: it builds the PEB, the process heap
 * and the main thread's TEB (GS base), and learns the loader entry points. */
static void init_ntdll(struct module *ntdll)
{
    void *init, *reg;
    if (resolve_export(ntdll, "NovaProcessInit", 0, &init, 0) ||
        resolve_export(ntdll, "NovaLdrRegisterModule", 0, &reg, 0)) {
        printf("winrun: ntdll.dll lacks NovaProcessInit / NovaLdrRegisterModule\n");
        return;
    }
    snprintf(exe_path, sizeof(exe_path), "C:\\apps\\%s", exe ? exe->name : "?");
    NTSTATUS st = ((NTSTATUS (WINAPI *)(const struct nova_ldr_ops *, void *, const char *,
                                        const char *))init)(
        &ldr_ops, exe ? exe->base : NULL, exe_path, exe_path);
    if (st) {
        printf("winrun: NovaProcessInit failed (%#x)\n", (unsigned)st);
        return;
    }
    ntdll_register = (NTSTATUS (WINAPI *)(void *, void *, const void *))reg;
    printf("winrun: PEB, TEB and process heap ready (gs:0x30 = TEB)\n");
}

/* The image's TLS directory (implicit __declspec(thread) data), if valid. */
static const struct tls_dir64 *tls_dir_of(struct module *m)
{
    if (!m->base || m->opt->dir_count <= DIR_TLS || !m->opt->dirs[DIR_TLS].size)
        return NULL;
    struct data_dir d = m->opt->dirs[DIR_TLS];
    if (d.size < sizeof(struct tls_dir64) || !rva_ok(m, d.rva, sizeof(struct tls_dir64)))
        return NULL;
    const struct tls_dir64 *t = (const void *)(m->base + d.rva);
    uint64_t lo = (uint64_t)m->base, hi = lo + m->size;
    bool ok = t->start >= lo && t->start <= t->end && t->end <= hi &&
              t->index >= lo && t->index + 4 <= hi &&
              (!t->callbacks || (t->callbacks >= lo && t->callbacks + 8 <= hi));
    if (!ok) {
        printf("winrun: %s: bad TLS directory ignored\n", m->name);
        return NULL;
    }
    return t;
}

static NTSTATUS register_image(struct module *m, void *dll_main)
{
    const struct tls_dir64 *tls = tls_dir_of(m);
    if (!ntdll_register)
        return tls ? STATUS_DLL_INIT_FAILED : STATUS_SUCCESS;
    NTSTATUS st = ntdll_register(m->base, dll_main, tls);
    if (st)
        printf("winrun: %s: registration with ntdll failed (%#x)\n", m->name, (unsigned)st);
    else if (tls)
        printf("winrun: %s: implicit TLS, %lu bytes, index %u\n", m->name,
               (unsigned long)(tls->end - tls->start + tls->zero_fill), *(uint32_t *)tls->index);
    return st;
}

static void tls_callbacks(struct module *m, DWORD reason)
{
    const struct tls_dir64 *tls = tls_dir_of(m);
    if (!tls || !tls->callbacks)
        return;
    uint64_t hi = (uint64_t)m->base + m->size;
    for (uint64_t *cb = (uint64_t *)tls->callbacks; (uint64_t)(cb + 1) <= hi && *cb; cb++) {
        ((void (WINAPI *)(void *, DWORD, void *))*cb)(m->base, reason, NULL);
        printf("winrun: %s: TLS callback %#lx (reason %u) done\n", m->name,
               (unsigned long)(*cb - (uint64_t)m->base), reason);
    }
}

/* ------------------------------------------------------------ main */

static int fail(const char *what)
{
    printf("winrun: %s\n", what);
    return 2;
}

int main(void)
{
    char file[256];
    if (nova_getarg(file, sizeof(file)) <= 0)
        return fail("usage: run winrun <program.exe>");
    if (nova_file_read(file, NULL, 0) < 0) {
        printf("winrun: cannot open '%s'\n", file);
        return 2;
    }

    exe = malloc(sizeof(*exe));
    if (!exe)
        return fail("out of memory");
    memset(exe, 0, sizeof(*exe));
    if (!normalize(file, exe->name, sizeof(exe->name)))
        return fail("bad file name");
    exe->refs = 1;
    if (map_image(exe, file))
        return 2;
    if (exe->is_dll)
        return fail("this is a DLL, not a program");
    exe->next = modules;
    modules = exe;

    /* ntdll is in every Windows process, imported or not: it owns the
     * PEB/TEB (gs:), the heap and thread creation. */
    struct module *ntdll;
    if (load_module("ntdll.dll", &ntdll) || !ntdll_register)
        return fail("cannot initialise ntdll.dll");

    unsigned bound;
    NTSTATUS st = bind_imports(exe, &bound);
    if (st)
        return 3;
    if (protect_image(exe))
        return 2;
    printf("winrun: %u imports bound; starting at RVA %#x\n", bound, exe->opt->entry_rva);
    if (run_dll_mains(true)) {
        printf("winrun: a DLL failed to initialise\n");
        return 3;
    }
    if (register_image(exe, NULL))
        return 3;
    tls_callbacks(exe, 1);

    int (WINAPI *entry)(void) = (int (WINAPI *)(void))(exe->base + exe->opt->entry_rva);
    int rc = entry();
    printf("winrun: entry returned %d\n", rc);
    return rc;
}
