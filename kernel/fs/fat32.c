/* NovaOS — FAT32 file system driver (read + write).
 *
 * Supports long file names (read and create), files, directories, create,
 * grow, truncate (O_TRUNC), mkdir and unlink. All writes are write-through
 * (FAT, data and directory entry go to disk immediately), so closing a file
 * needs no I/O and a crash never leaves a half-cached file system behind.
 * Every FAT copy is updated. Writes are only possible on writable block
 * devices (see the AHCI safety policy).
 *
 * Limits: 512-byte sectors; no timestamps other than a fixed date; names are
 * ASCII (other UCS-2 characters read as '?').
 */
#include <nova/blockdev.h>
#include <nova/format.h>
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/string.h>
#include <nova/syscall.h>
#include <nova/vfs.h>

#define SECTOR 512u
#define FAT_EOC      0x0FFFFFF8u
#define FAT_EOC_MARK 0x0FFFFFFFu
#define FAT_MASK     0x0FFFFFFFu

#define ATTR_READONLY 0x01
#define ATTR_HIDDEN   0x02
#define ATTR_SYSTEM   0x04
#define ATTR_VOLUME   0x08
#define ATTR_DIR      0x10
#define ATTR_ARCHIVE  0x20
#define ATTR_LFN      0x0F

#define NAME_FREE   0xE5
#define FIXED_DATE  (((2026 - 1980) << 9) | (1 << 5) | 1)   /* 2026-01-01 */

struct fat_dirent {
    uint8_t  name[11];
    uint8_t  attr, ntres, crt_tenth;
    uint16_t crt_time, crt_date, acc_date, clus_hi, wrt_time, wrt_date, clus_lo;
    uint32_t size;
} __attribute__((packed));
_Static_assert(sizeof(struct fat_dirent) == 32, "dirent size");

struct fat_lfn {
    uint8_t  ord;
    uint16_t name1[5];
    uint8_t  attr, type, checksum;
    uint16_t name2[6];
    uint16_t cluster;
    uint16_t name3[2];
} __attribute__((packed));
_Static_assert(sizeof(struct fat_lfn) == 32, "lfn size");

struct fat {
    struct block_device *dev;
    uint32_t spc, reserved, nfats, fat_size, root, fsinfo;
    uint32_t data_start, clusters, cluster_bytes, entries_per_cluster;
    uint8_t  *fat_buf;          /* one cached FAT sector */
    uint32_t fat_buf_sector;    /* relative to the FAT start, or ~0 */
    uint8_t  *sec_buf;          /* scratch sector for directory entries */
    uint8_t  *clus_buf;         /* scratch cluster for file data */
    uint32_t alloc_hint;
    bool     fsinfo_done;
    struct fat_file *open_files;  /* rename moves their directory entry */
};

struct fat_file {
    uint32_t first, size;
    uint32_t dir, index;        /* location of the short entry */
    struct fat_file *next;      /* struct fat's open_files */
};

/* Result of a directory search. */
struct loc {
    bool root;
    uint32_t dir, index, first_slot;
    struct fat_dirent e;
};

static uint32_t first_cluster(const struct fat_dirent *e)
{
    return ((uint32_t)e->clus_hi << 16) | e->clus_lo;
}

static void set_first_cluster(struct fat_dirent *e, uint32_t c)
{
    e->clus_hi = (uint16_t)(c >> 16);
    e->clus_lo = (uint16_t)c;
}

static bool valid_cluster(struct fat *f, uint32_t c)
{
    return c >= 2 && c < f->clusters + 2;
}

static uint32_t cluster_lba(struct fat *f, uint32_t c)
{
    return f->data_start + (c - 2) * f->spc;
}

static int rd(struct fat *f, uint64_t lba, uint32_t n, void *buf)
{
    return blockdev_read(f->dev, lba, n, buf) ? -E_IO : 0;
}

static int wr(struct fat *f, uint64_t lba, uint32_t n, const void *buf)
{
    int r = blockdev_write(f->dev, lba, n, buf);
    return r == -2 ? -E_ROFS : r ? -E_IO : 0;
}

/* ------------------------------------------------------------ FAT table */

static int fat_load(struct fat *f, uint32_t rel)
{
    if (f->fat_buf_sector == rel)
        return 0;
    int r = rd(f, f->reserved + rel, 1, f->fat_buf);
    f->fat_buf_sector = r ? ~0u : rel;
    return r;
}

static int fat_get(struct fat *f, uint32_t c, uint32_t *out)
{
    int r = fat_load(f, c * 4 / SECTOR);
    if (!r)
        *out = *(uint32_t *)(f->fat_buf + c * 4 % SECTOR) & FAT_MASK;
    return r;
}

/* Marks the FSInfo hints "unknown" before the first change (always valid). */
static void fsinfo_invalidate(struct fat *f)
{
    if (f->fsinfo_done || !f->fsinfo || f->fsinfo >= f->reserved)
        return;
    f->fsinfo_done = true;
    uint8_t *s = f->sec_buf;
    if (rd(f, f->fsinfo, 1, s) || memcmp(s, "RRaA", 4) || memcmp(s + 484, "rrAa", 4))
        return;
    memset(s + 488, 0xFF, 8);                    /* free count, next free */
    wr(f, f->fsinfo, 1, s);
}

static int fat_set(struct fat *f, uint32_t c, uint32_t v)
{
    fsinfo_invalidate(f);
    uint32_t rel = c * 4 / SECTOR;
    int r = fat_load(f, rel);
    if (r)
        return r;
    uint32_t *p = (uint32_t *)(f->fat_buf + c * 4 % SECTOR);
    *p = (*p & ~FAT_MASK) | (v & FAT_MASK);
    for (uint32_t i = 0; i < f->nfats; i++)
        if ((r = wr(f, f->reserved + i * f->fat_size + rel, 1, f->fat_buf)))
            return r;
    return 0;
}

static int zero_cluster(struct fat *f, uint32_t c)
{
    memset(f->clus_buf, 0, f->cluster_bytes);
    return wr(f, cluster_lba(f, c), f->spc, f->clus_buf);
}

/* New zeroed cluster, linked after `prev` (0 = start of a new chain). */
static int alloc_cluster(struct fat *f, uint32_t prev, uint32_t *out)
{
    for (uint32_t n = 0; n < f->clusters; n++) {
        uint32_t c = 2 + (f->alloc_hint - 2 + n) % f->clusters;
        uint32_t v;
        int r = fat_get(f, c, &v);
        if (r)
            return r;
        if (v != 0)
            continue;
        if ((r = fat_set(f, c, FAT_EOC_MARK)) || (r = zero_cluster(f, c)))
            return r;
        if (prev && (r = fat_set(f, prev, c)))
            return r;
        f->alloc_hint = c + 1 < f->clusters + 2 ? c + 1 : 2;
        *out = c;
        return 0;
    }
    return -E_NOSPC;
}

static int free_chain(struct fat *f, uint32_t c)
{
    for (uint32_t guard = 0; valid_cluster(f, c) && guard <= f->clusters; guard++) {
        uint32_t next;
        int r = fat_get(f, c, &next);
        if (r || (r = fat_set(f, c, 0)))
            return r;
        if (next >= FAT_EOC)
            break;
        c = next;
    }
    return 0;
}

/* The `index`-th cluster of a chain; with `extend`, missing ones are
 * allocated. Returns 0 and *out, -E_NOENT past the end. */
static int chain_at(struct fat *f, uint32_t first, uint32_t index, bool extend,
                    uint32_t *out)
{
    uint32_t c = first;
    for (uint32_t i = 0; i < index; i++) {
        uint32_t next;
        int r = fat_get(f, c, &next);
        if (r)
            return r;
        if (next >= FAT_EOC || !valid_cluster(f, next)) {
            if (!extend)
                return -E_NOENT;
            if ((r = alloc_cluster(f, c, &next)))
                return r;
        }
        c = next;
    }
    *out = c;
    return 0;
}

/* ------------------------------------------------------------ dir entries */

static int entry_lba(struct fat *f, uint32_t dir, uint32_t index, bool extend,
                     uint64_t *lba, uint32_t *off)
{
    uint32_t c;
    int r = chain_at(f, dir, index / f->entries_per_cluster, extend, &c);
    if (r)
        return r;
    uint32_t in = index % f->entries_per_cluster;
    *lba = cluster_lba(f, c) + in * 32 / SECTOR;
    *off = in * 32 % SECTOR;
    return 0;
}

static int read_entry(struct fat *f, uint32_t dir, uint32_t index, void *out)
{
    uint64_t lba;
    uint32_t off;
    int r = entry_lba(f, dir, index, false, &lba, &off);
    if (!r && !(r = rd(f, lba, 1, f->sec_buf)))
        memcpy(out, f->sec_buf + off, 32);
    return r;
}

static int write_entry(struct fat *f, uint32_t dir, uint32_t index, const void *e)
{
    uint64_t lba;
    uint32_t off;
    int r = entry_lba(f, dir, index, true, &lba, &off);
    if (!r && !(r = rd(f, lba, 1, f->sec_buf))) {
        memcpy(f->sec_buf + off, e, 32);
        r = wr(f, lba, 1, f->sec_buf);
    }
    return r;
}

static uint8_t lfn_checksum(const uint8_t name[11])
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + name[i]);
    return sum;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static char upper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static bool name_eq(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

/* "README  TXT" (+ NT case bits) -> "README.TXT" / "readme.txt" */
static void short_to_string(const struct fat_dirent *e, char *out)
{
    size_t n = 0;
    for (int i = 0; i < 8 && e->name[i] != ' '; i++)
        out[n++] = (e->ntres & 0x08) ? lower((char)e->name[i]) : (char)e->name[i];
    if (e->name[0] == 0x05)
        out[0] = (char)0xE5;
    if (e->name[8] != ' ') {
        out[n++] = '.';
        for (int i = 8; i < 11 && e->name[i] != ' '; i++)
            out[n++] = (e->ntres & 0x10) ? lower((char)e->name[i]) : (char)e->name[i];
    }
    out[n] = '\0';
}

/* Next real entry at or after *idx (LFN assembled). 0, or -E_NOENT at end. */
struct found {
    struct fat_dirent e;
    char name[VFS_NAME_MAX];
    char short_name[13];
    uint32_t index, first_slot;
};

static int dir_next(struct fat *f, uint32_t dir, uint32_t *idx, struct found *out)
{
    uint16_t lfn[260];
    int lfn_count = 0;
    uint8_t lfn_sum = 0;
    uint32_t lfn_start = 0;

    for (;; (*idx)++) {
        uint8_t raw[32];
        int r = read_entry(f, dir, *idx, raw);
        if (r)
            return r;
        if (raw[0] == 0x00)
            return -E_NOENT;
        if (raw[0] == NAME_FREE) {
            lfn_count = 0;
            continue;
        }
        if ((raw[11] & 0x3F) == ATTR_LFN) {
            struct fat_lfn *l = (void *)raw;
            int ord = l->ord & 0x1F;
            if (l->ord & 0x40) {
                lfn_count = ord;
                lfn_sum = l->checksum;
                lfn_start = *idx;
                for (int i = 0; i < 260; i++)
                    lfn[i] = 0xFFFF;
            }
            if (ord >= 1 && ord <= 20 && lfn_count) {
                uint16_t *dst = lfn + (ord - 1) * 13;
                for (int i = 0; i < 5; i++) dst[i] = l->name1[i];
                for (int i = 0; i < 6; i++) dst[5 + i] = l->name2[i];
                for (int i = 0; i < 2; i++) dst[11 + i] = l->name3[i];
            }
            continue;
        }
        struct fat_dirent *e = (void *)raw;
        if (e->attr & ATTR_VOLUME) {
            lfn_count = 0;
            continue;
        }
        memcpy(&out->e, e, 32);
        short_to_string(e, out->short_name);
        out->index = *idx;
        out->first_slot = *idx;
        if (lfn_count && lfn_sum == lfn_checksum(e->name)) {
            size_t n = 0;
            for (int i = 0; i < lfn_count * 13 && lfn[i] && lfn[i] != 0xFFFF &&
                            n + 1 < sizeof(out->name); i++)
                out->name[n++] = lfn[i] < 0x80 ? (char)lfn[i] : '?';
            out->name[n] = '\0';
            out->first_slot = lfn_start;
        } else {
            memcpy(out->name, out->short_name, sizeof(out->short_name));
        }
        (*idx)++;
        return 0;
    }
}

static int dir_find(struct fat *f, uint32_t dir, const char *name, struct loc *out)
{
    struct found fd;
    uint32_t idx = 0;
    int r;
    while (!(r = dir_next(f, dir, &idx, &fd))) {
        if (name_eq(fd.name, name) || name_eq(fd.short_name, name)) {
            out->root = false;
            out->dir = dir;
            out->index = fd.index;
            out->first_slot = fd.first_slot;
            out->e = fd.e;
            return 0;
        }
    }
    return r;
}

/* Walks "a/b/c". With `parent`, stops at the last component and returns
 * its directory cluster in *parent_dir and the name in *leaf. */
static int lookup(struct fat *f, const char *path, struct loc *out,
                  uint32_t *parent_dir, const char **leaf)
{
    uint32_t dir = f->root;
    char comp[VFS_NAME_MAX];
    const char *p = path;
    if (!*p) {
        memset(out, 0, sizeof(*out));
        out->root = true;
        out->e.attr = ATTR_DIR;
        return 0;
    }
    for (;;) {
        const char *start = p;
        while (*p && *p != '/')
            p++;
        size_t n = (size_t)(p - start);
        memcpy(comp, start, n);
        comp[n] = '\0';
        bool last = !*p;
        if (last && parent_dir) {
            *parent_dir = dir;
            *leaf = start;
        }
        int r = dir_find(f, dir, comp, out);
        if (r || last)
            return r;
        if (!(out->e.attr & ATTR_DIR))
            return -E_NOTDIR;
        dir = first_cluster(&out->e);
        if (!dir)
            dir = f->root;                       /* ".." of a first-level dir */
        p++;
    }
}

/* ------------------------------------------------------------ create */

static int strchr_s(const char *s, char c);
static int strchr_s(const char *s, char c)
{
    for (; *s; s++)
        if (*s == c)
            return 1;
    return 0;
}

static bool short_char_ok(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr_s("$%'-_@~`!(){}^#&", c));
}

/* Exact 8.3 name (one case per part) -> 11-byte short name + NT case bits. */
static bool make_short(const char *name, uint8_t out[11], uint8_t *ntres)
{
    const char *dot = NULL;
    for (const char *p = name; *p; p++)
        if (*p == '.') {
            if (dot)
                return false;
            dot = p;
        }
    size_t blen = dot ? (size_t)(dot - name) : strlen(name);
    size_t elen = dot ? strlen(dot + 1) : 0;
    if (blen == 0 || blen > 8 || elen > 3 || (dot && elen == 0))
        return false;
    memset(out, ' ', 11);
    *ntres = 0;
    for (int part = 0; part < 2; part++) {
        const char *s = part ? dot + 1 : name;
        size_t len = part ? elen : blen;
        bool has_lower = false, has_upper = false;
        for (size_t i = 0; i < len; i++) {
            if (s[i] >= 'a' && s[i] <= 'z') has_lower = true;
            if (s[i] >= 'A' && s[i] <= 'Z') has_upper = true;
            char u = upper(s[i]);
            if (!short_char_ok(u))
                return false;
            out[(part ? 8 : 0) + i] = (uint8_t)u;
        }
        if (has_lower && has_upper)
            return false;                        /* mixed case needs an LFN */
        if (has_lower)
            *ntres |= part ? 0x10 : 0x08;
    }
    return true;
}

/* Unique "BASE~N.EXT" alias for a long name. */
static int make_alias(struct fat *f, uint32_t dir, const char *name, uint8_t out[11])
{
    const char *dot = NULL;
    for (const char *p = name; *p; p++)
        if (*p == '.')
            dot = p;
    memset(out, ' ', 11);
    size_t n = 0;
    for (const char *p = name; *p && p != dot && n < 6; p++) {
        char u = upper(*p);
        if (short_char_ok(u))
            out[n++] = (uint8_t)u;
    }
    if (n == 0)
        out[n++] = '_';
    size_t e = 0;
    for (const char *p = dot ? dot + 1 : ""; *p && e < 3; p++) {
        char u = upper(*p);
        if (short_char_ok(u))
            out[8 + e++] = (uint8_t)u;
    }
    for (int k = 1; k < 10; k++) {
        out[n] = '~';
        out[n + 1] = (uint8_t)('0' + k);
        char probe[13];
        struct fat_dirent tmp;
        memcpy(tmp.name, out, 11);
        tmp.ntres = 0;
        short_to_string(&tmp, probe);
        struct loc l;
        int r = dir_find(f, dir, probe, &l);
        if (r == -E_NOENT)
            return 0;
        if (r)
            return r;
    }
    return -E_EXIST;
}

static bool valid_name(const char *name)
{
    size_t len = strlen(name);
    if (len == 0 || len > 255 || !strcmp(name, ".") || !strcmp(name, ".."))
        return false;
    for (const char *p = name; *p; p++)
        if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7F || strchr_s("\"*/:<>?\\|", *p))
            return false;
    return name[len - 1] != '.' && name[len - 1] != ' ';
}

/* Creates `name` in `dir`; fills *out with the new location. */
static int create_entry(struct fat *f, uint32_t dir, const char *name, uint8_t attr,
                        uint32_t cluster, struct loc *out)
{
    if (!valid_name(name))
        return -E_INVAL;
    struct fat_dirent e;
    memset(&e, 0, sizeof(e));
    bool lfn = !make_short(name, e.name, &e.ntres);
    int r;
    if (lfn && (r = make_alias(f, dir, name, e.name)))
        return r;
    e.attr = attr;
    e.crt_date = e.wrt_date = e.acc_date = FIXED_DATE;
    set_first_cluster(&e, cluster);

    size_t len = strlen(name);
    uint32_t lfn_slots = lfn ? (uint32_t)((len + 12) / 13) : 0;
    uint32_t need = lfn_slots + 1;

    /* Find `need` consecutive free slots (extending the directory). */
    uint32_t run = 0, start = 0;
    bool at_end = false;
    for (uint32_t i = 0;; i++) {
        uint8_t raw[32];
        if (!at_end) {
            r = read_entry(f, dir, i, raw);
            if (r == -E_NOENT)
                at_end = true;          /* beyond the chain: write_entry extends */
            else if (r)
                return r;
            else if (raw[0] == 0x00)
                at_end = true;
        }
        bool free_slot = at_end || raw[0] == NAME_FREE;
        if (!free_slot) {
            run = 0;
            continue;
        }
        if (run++ == 0)
            start = i;
        if (run == need)
            break;
        if (i > 65535)
            return -E_NOSPC;
    }

    uint8_t sum = lfn_checksum(e.name);
    for (uint32_t k = 0; k < lfn_slots; k++) {
        uint32_t ord = lfn_slots - k;               /* highest first */
        struct fat_lfn l;
        memset(&l, 0, sizeof(l));
        l.ord = (uint8_t)(ord | (k == 0 ? 0x40 : 0));
        l.attr = ATTR_LFN;
        l.checksum = sum;
        uint16_t chars[13];
        for (int c = 0; c < 13; c++) {
            size_t pos = (ord - 1) * 13 + (size_t)c;
            chars[c] = pos < len ? (uint8_t)name[pos] : pos == len ? 0x0000 : 0xFFFF;
        }
        for (int c = 0; c < 5; c++) l.name1[c] = chars[c];
        for (int c = 0; c < 6; c++) l.name2[c] = chars[5 + c];
        for (int c = 0; c < 2; c++) l.name3[c] = chars[11 + c];
        if ((r = write_entry(f, dir, start + k, &l)))
            return r;
    }
    if ((r = write_entry(f, dir, start + lfn_slots, &e)))
        return r;
    out->root = false;
    out->dir = dir;
    out->index = start + lfn_slots;
    out->first_slot = start;
    out->e = e;
    return 0;
}

/* ------------------------------------------------------------ fs_ops */

static int f_open(struct fs *fs, const char *path, int flags, void **h)
{
    struct fat *f = fs->priv;
    struct loc l;
    uint32_t parent = 0;
    const char *leaf = NULL;
    int r = lookup(f, path, &l, &parent, &leaf);
    if (r == -E_NOENT && (flags & O_CREAT) && leaf) {
        r = create_entry(f, parent, leaf, ATTR_ARCHIVE, 0, &l);
    } else if (!r && (flags & O_TRUNC) && !(l.e.attr & ATTR_DIR) && first_cluster(&l.e)) {
        if (!(r = free_chain(f, first_cluster(&l.e)))) {
            set_first_cluster(&l.e, 0);
            l.e.size = 0;
            r = write_entry(f, l.dir, l.index, &l.e);
        }
    }
    if (r)
        return r;
    if (l.e.attr & ATTR_DIR)
        return -E_ISDIR;
    if ((flags & O_ACCMODE) != O_RDONLY && (l.e.attr & ATTR_READONLY))
        return -E_ROFS;
    struct fat_file *ff = kcalloc(1, sizeof(*ff));
    if (!ff)
        return -E_NOMEM;
    ff->first = first_cluster(&l.e);
    ff->size = l.e.size;
    ff->dir = l.dir;
    ff->index = l.index;
    ff->next = f->open_files;
    f->open_files = ff;
    *h = ff;
    return 0;
}

static long f_read(struct fs *fs, void *h, uint64_t off, void *buf, size_t n)
{
    struct fat *f = fs->priv;
    struct fat_file *ff = h;
    if (off >= ff->size)
        return 0;
    if (n > ff->size - off)
        n = (size_t)(ff->size - off);
    size_t done = 0;
    while (done < n) {
        uint64_t pos = off + done;
        uint32_t c;
        int r = chain_at(f, ff->first, (uint32_t)(pos / f->cluster_bytes), false, &c);
        if (r)
            return done ? (long)done : -E_IO;
        if ((r = rd(f, cluster_lba(f, c), f->spc, f->clus_buf)))
            return done ? (long)done : r;
        uint32_t in = (uint32_t)(pos % f->cluster_bytes);
        size_t chunk = f->cluster_bytes - in;
        if (chunk > n - done)
            chunk = n - done;
        memcpy((uint8_t *)buf + done, f->clus_buf + in, chunk);
        done += chunk;
    }
    return (long)done;
}

/* Other handles of the same file see its new first cluster and size. */
static void sync_open(struct fat *f, struct fat_file *ff)
{
    for (struct fat_file *o = f->open_files; o; o = o->next)
        if (o != ff && o->dir == ff->dir && o->index == ff->index) {
            o->first = ff->first;
            o->size = ff->size;
        }
}

static int update_entry(struct fat *f, struct fat_file *ff)
{
    sync_open(f, ff);
    struct fat_dirent e;
    int r = read_entry(f, ff->dir, ff->index, &e);
    if (r)
        return r;
    e.size = ff->size;
    set_first_cluster(&e, ff->first);
    e.wrt_date = FIXED_DATE;
    e.attr |= ATTR_ARCHIVE;
    return write_entry(f, ff->dir, ff->index, &e);
}

static long f_write(struct fs *fs, void *h, uint64_t off, const void *buf, size_t n)
{
    struct fat *f = fs->priv;
    struct fat_file *ff = h;
    if (off + n > 0xFFFFFFFFull)
        return -E_NOSPC;                         /* FAT32 file size limit */
    int r;
    if (!ff->first && n) {
        if ((r = alloc_cluster(f, 0, &ff->first)))
            return r;
        if ((r = update_entry(f, ff)))
            return r;
    }
    size_t done = 0;
    while (done < n) {
        uint64_t pos = off + done;
        uint32_t c;
        if ((r = chain_at(f, ff->first, (uint32_t)(pos / f->cluster_bytes), true, &c)))
            break;
        uint32_t in = (uint32_t)(pos % f->cluster_bytes);
        size_t chunk = f->cluster_bytes - in;
        if (chunk > n - done)
            chunk = n - done;
        if (chunk < f->cluster_bytes && (r = rd(f, cluster_lba(f, c), f->spc, f->clus_buf)))
            break;
        memcpy(f->clus_buf + in, (const uint8_t *)buf + done, chunk);
        if ((r = wr(f, cluster_lba(f, c), f->spc, f->clus_buf)))
            break;
        done += chunk;
    }
    if (off + done > ff->size)
        ff->size = (uint32_t)(off + done);
    int r2 = update_entry(f, ff);
    if (done)
        return (long)done;
    return r ? r : r2;
}

/* New file size: clusters past it are freed, or zeros are appended. */
static int f_truncate(struct fs *fs, void *h, uint64_t size)
{
    struct fat *f = fs->priv;
    struct fat_file *ff = h;
    if (size > 0xFFFFFFFFull)
        return -E_NOSPC;
    if (size > ff->size) {
        uint8_t *zeros = kcalloc(1, 4096);
        if (!zeros)
            return -E_NOMEM;
        int r = 0;
        while (ff->size < size) {
            uint64_t k = size - ff->size > 4096 ? 4096 : size - ff->size;
            long w = f_write(fs, h, ff->size, zeros, (size_t)k);
            if (w <= 0) {
                r = w ? (int)w : -E_IO;
                break;
            }
        }
        kfree(zeros);
        return r;
    }
    if (size == ff->size)
        return 0;
    uint32_t keep = (uint32_t)((size + f->cluster_bytes - 1) / f->cluster_bytes);
    int r;
    if (keep == 0) {
        if (ff->first && (r = free_chain(f, ff->first)))
            return r;
        ff->first = 0;
    } else {
        uint32_t last, next;
        if ((r = chain_at(f, ff->first, keep - 1, false, &last)) || (r = fat_get(f, last, &next)))
            return r;
        if (next < FAT_EOC && valid_cluster(f, next) && (r = free_chain(f, next)))
            return r;
        if ((r = fat_set(f, last, FAT_EOC_MARK)))
            return r;
    }
    ff->size = (uint32_t)size;
    return update_entry(f, ff);
}

static uint64_t f_size(struct fs *fs, void *h)
{
    (void)fs;
    return ((struct fat_file *)h)->size;
}

static void f_close(struct fs *fs, void *h)
{
    struct fat *f = fs->priv;
    for (struct fat_file **pp = &f->open_files; *pp; pp = &(*pp)->next)
        if (*pp == h) {
            *pp = ((struct fat_file *)h)->next;
            break;
        }
    kfree(h);
}

static int dir_cluster_of(struct fat *f, const char *path, uint32_t *dir)
{
    struct loc l;
    int r = lookup(f, path, &l, NULL, NULL);
    if (r)
        return r;
    if (!(l.e.attr & ATTR_DIR))
        return -E_NOTDIR;
    *dir = l.root ? f->root : first_cluster(&l.e);
    if (!*dir)
        *dir = f->root;
    return 0;
}

static int f_readdir(struct fs *fs, const char *path, size_t index, struct vfs_dirent *out)
{
    struct fat *f = fs->priv;
    uint32_t dir;
    int r = dir_cluster_of(f, path, &dir);
    if (r)
        return r;
    struct found fd;
    uint32_t idx = 0;
    size_t seen = 0;
    while (!(r = dir_next(f, dir, &idx, &fd))) {
        if (!strcmp(fd.name, ".") || !strcmp(fd.name, ".."))
            continue;
        if (seen++ == index) {
            memset(out, 0, sizeof(*out));
            memcpy(out->name, fd.name, strlen(fd.name) + 1);
            out->size = fd.e.size;
            out->is_dir = (fd.e.attr & ATTR_DIR) != 0;
            return 0;
        }
    }
    return r;
}

static int f_stat(struct fs *fs, const char *path, struct vfs_stat *out)
{
    struct fat *f = fs->priv;
    struct loc l;
    int r = lookup(f, path, &l, NULL, NULL);
    if (r)
        return r;
    memset(out, 0, sizeof(*out));
    out->size = l.e.size;
    out->is_dir = (l.e.attr & ATTR_DIR) != 0;
    out->readonly = (l.e.attr & ATTR_READONLY) != 0;
    return 0;
}

static int f_mkdir(struct fs *fs, const char *path)
{
    struct fat *f = fs->priv;
    struct loc l;
    uint32_t parent;
    const char *leaf = NULL;
    int r = lookup(f, path, &l, &parent, &leaf);
    if (!r)
        return -E_EXIST;
    if (r != -E_NOENT || !leaf)
        return r;
    uint32_t c;
    if ((r = alloc_cluster(f, 0, &c)))
        return r;
    if ((r = create_entry(f, parent, leaf, ATTR_DIR, c, &l))) {
        free_chain(f, c);
        return r;
    }
    struct fat_dirent dot;
    memset(&dot, 0, sizeof(dot));
    memset(dot.name, ' ', 11);
    dot.name[0] = '.';
    dot.attr = ATTR_DIR;
    dot.crt_date = dot.wrt_date = dot.acc_date = FIXED_DATE;
    set_first_cluster(&dot, c);
    if ((r = write_entry(f, c, 0, &dot)))
        return r;
    dot.name[1] = '.';
    set_first_cluster(&dot, parent == f->root ? 0 : parent);
    return write_entry(f, c, 1, &dot);
}

static int f_unlink(struct fs *fs, const char *path)
{
    struct fat *f = fs->priv;
    struct loc l;
    int r = lookup(f, path, &l, NULL, NULL);
    if (r)
        return r;
    if (l.root)
        return -E_EXIST;
    uint32_t c = first_cluster(&l.e);
    if (l.e.attr & ATTR_DIR) {
        struct found fd;
        uint32_t idx = 0;
        while (!(r = dir_next(f, c, &idx, &fd)))
            if (strcmp(fd.name, ".") && strcmp(fd.name, ".."))
                return -E_NOTEMPTY;
        if (r != -E_NOENT)
            return r;
    }
    if (c && (r = free_chain(f, c)))
        return r;
    for (uint32_t i = l.first_slot; i <= l.index; i++) {
        uint8_t raw[32];
        if ((r = read_entry(f, l.dir, i, raw)))
            return r;
        raw[0] = NAME_FREE;
        if ((r = write_entry(f, l.dir, i, raw)))
            return r;
    }
    return 0;
}

/* Moves a file or directory to a new name / directory of the same volume.
 * An existing file at `to` is replaced (POSIX rename; Windows' MoveFileEx
 * checks MOVEFILE_REPLACE_EXISTING itself); a directory there is not.
 * The new entry is written before the old one is freed, so a failure
 * leaves the old name in place. Open files follow their entry. A rename
 * that only changes letter case is refused (FAT names are case-blind). */
static int f_rename(struct fs *fs, const char *from, const char *to)
{
    struct fat *f = fs->priv;
    struct loc src, dst;
    uint32_t parent = 0;
    const char *leaf = NULL;
    int r = lookup(f, from, &src, NULL, NULL);
    if (r)
        return r;
    if (src.root)
        return -E_INVAL;
    bool is_dir = (src.e.attr & ATTR_DIR) != 0;
    size_t fl = strlen(from);
    if (is_dir && strlen(to) > fl && !memcmp(to, from, fl) && to[fl] == '/')
        return -E_INVAL;                           /* into its own subtree */
    r = lookup(f, to, &dst, &parent, &leaf);
    if (!r) {
        if (dst.root || (dst.dir == src.dir && dst.index == src.index))
            return strcmp(from, to) ? -E_EXIST : 0;
        if (is_dir || (dst.e.attr & ATTR_DIR))
            return -E_EXIST;
        for (struct fat_file *o = f->open_files; o; o = o->next)
            if (o->dir == dst.dir && o->index == dst.index)
                return -E_EXIST;                   /* the file to replace is open */
        if ((r = f_unlink(fs, to)))
            return r;
        r = lookup(f, to, &dst, &parent, &leaf);
        if (r != -E_NOENT)
            return r ? r : -E_EXIST;
    } else if (r != -E_NOENT || !leaf) {
        return r;
    }
    uint32_t c = first_cluster(&src.e);
    struct loc nl;
    if ((r = create_entry(f, parent, leaf, src.e.attr, c, &nl)))
        return r;
    nl.e.size = src.e.size;
    nl.e.crt_tenth = src.e.crt_tenth;
    nl.e.crt_time = src.e.crt_time;
    nl.e.crt_date = src.e.crt_date;
    nl.e.wrt_time = src.e.wrt_time;
    nl.e.wrt_date = src.e.wrt_date;
    if ((r = write_entry(f, nl.dir, nl.index, &nl.e)))
        return r;
    for (uint32_t i = src.first_slot; i <= src.index; i++) {
        uint8_t raw[32];
        if ((r = read_entry(f, src.dir, i, raw)))
            return r;
        raw[0] = NAME_FREE;
        if ((r = write_entry(f, src.dir, i, raw)))
            return r;
    }
    if (is_dir && c && parent != src.dir) {        /* ".." points at the new parent */
        struct fat_dirent dotdot;
        if (!(r = read_entry(f, c, 1, &dotdot))) {
            set_first_cluster(&dotdot, parent == f->root ? 0 : parent);
            r = write_entry(f, c, 1, &dotdot);
        }
        if (r)
            return r;
    }
    for (struct fat_file *o = f->open_files; o; o = o->next)
        if (o->dir == src.dir && o->index == src.index) {
            o->dir = nl.dir;
            o->index = nl.index;
        }
    return 0;
}

/* Same directory entry = same file (rename moves every open handle). */
static bool f_same(struct fs *fs, void *h1, void *h2)
{
    (void)fs;
    struct fat_file *a = h1, *b = h2;
    return a->dir == b->dir && a->index == b->index;
}

static const struct fs_ops fat_ops = {
    .open = f_open, .read = f_read, .write = f_write, .size = f_size, .close = f_close,
    .readdir = f_readdir, .stat = f_stat, .mkdir = f_mkdir, .unlink = f_unlink,
    .rename = f_rename, .truncate = f_truncate, .same = f_same,
};

/* ------------------------------------------------------------ mount */

static struct fs *try_mount(struct block_device *dev)
{
    if (dev->sector_size != SECTOR)
        return NULL;
    uint8_t *b = kmalloc(SECTOR);
    if (!b)
        return NULL;
    struct fs *fs = NULL;
    if (blockdev_read(dev, 0, 1, b))
        goto out;
    uint16_t bps = (uint16_t)(b[11] | (b[12] << 8));
    uint8_t spc = b[13];
    uint16_t reserved = (uint16_t)(b[14] | (b[15] << 8));
    uint8_t nfats = b[16];
    uint16_t root_entries = (uint16_t)(b[17] | (b[18] << 8));
    uint16_t fat16_size = (uint16_t)(b[22] | (b[23] << 8));
    uint32_t total16 = (uint32_t)(b[19] | (b[20] << 8));
    uint32_t total32, fat32_size, root, fsinfo = 0;
    memcpy(&total32, b + 32, 4);
    memcpy(&fat32_size, b + 36, 4);
    memcpy(&root, b + 44, 4);
    fsinfo = (uint32_t)(b[48] | (b[49] << 8));
    uint32_t total = total16 ? total16 : total32;

    if ((b[0] != 0xEB && b[0] != 0xE9) || bps != SECTOR || !spc || (spc & (spc - 1)) ||
        !reserved || !nfats || nfats > 2 || root_entries || fat16_size || !fat32_size ||
        root < 2 || b[510] != 0x55 || b[511] != 0xAA || total > dev->sector_count)
        goto out;

    struct fat *f = kcalloc(1, sizeof(*f));
    fs = kcalloc(1, sizeof(*fs));
    if (!f || !fs) {
        kfree(f);
        kfree(fs);
        fs = NULL;
        goto out;
    }
    f->dev = dev;
    f->spc = spc;
    f->reserved = reserved;
    f->nfats = nfats;
    f->fat_size = fat32_size;
    f->root = root;
    f->fsinfo = fsinfo;
    f->data_start = reserved + nfats * fat32_size;
    f->clusters = (total - f->data_start) / spc;
    uint32_t fat_entries = fat32_size * (SECTOR / 4);
    if (f->clusters + 2 > fat_entries)
        f->clusters = fat_entries - 2;
    f->cluster_bytes = spc * SECTOR;
    f->entries_per_cluster = f->cluster_bytes / 32;
    f->fat_buf = kmalloc(SECTOR);
    f->sec_buf = kmalloc(SECTOR);
    f->clus_buf = kmalloc(f->cluster_bytes);
    f->fat_buf_sector = ~0u;
    f->alloc_hint = 2;
    fs->ops = &fat_ops;
    fs->priv = f;
    fs->readonly = !dev->writable;
    fs->type = "fat32";
    klog("fat32", "%s: %u clusters of %u bytes, root cluster %u, %u FAT(s)", dev->name,
         f->clusters, f->cluster_bytes, root, nfats);
out:
    kfree(b);
    return fs;
}

int fat32_mount_all(void)
{
    int n = 0;
    size_t count = blockdev_count();
    for (size_t i = 0; i < count; i++) {
        struct fs *fs = try_mount(blockdev_get(i));
        if (!fs)
            continue;
        char name[16];
        snprintf(name, sizeof(name), "disk%d", n);
        if (vfs_mount(name, fs))
            n++;
    }
    return n;
}
