/* NovaOS — /apps: the boot modules (programs) as a read-only directory. */
#include <nova/heap.h>
#include <nova/process.h>
#include <nova/string.h>
#include <nova/syscall.h>
#include <nova/vfs.h>

static int b_open(struct fs *fs, const char *path, int flags, void **h)
{
    (void)fs; (void)flags;
    if (!path[0])
        return -E_ISDIR;
    const struct boot_module *m = program_find(path);
    if (!m)
        return -E_NOENT;
    *h = (void *)m;
    return 0;
}

static long b_read(struct fs *fs, void *h, uint64_t off, void *buf, size_t n)
{
    (void)fs;
    const struct boot_module *m = h;
    if (off >= m->size)
        return 0;
    if (n > m->size - off)
        n = m->size - off;
    memcpy(buf, (const uint8_t *)m->data + off, n);
    return (long)n;
}

static long b_write(struct fs *fs, void *h, uint64_t off, const void *buf, size_t n)
{
    (void)fs; (void)h; (void)off; (void)buf; (void)n;
    return -E_ROFS;
}

static uint64_t b_size(struct fs *fs, void *h) { (void)fs; return ((const struct boot_module *)h)->size; }
static void b_close(struct fs *fs, void *h) { (void)fs; (void)h; }

static int b_readdir(struct fs *fs, const char *path, size_t index, struct vfs_dirent *out)
{
    (void)fs;
    if (path[0])
        return -E_NOTDIR;
    if (index >= program_count())
        return -E_NOENT;
    memset(out, 0, sizeof(*out));
    const char *name = program_name(index);
    memcpy(out->name, name, strlen(name) + 1);
    out->size = program_find(name)->size;
    return 0;
}

static int b_stat(struct fs *fs, const char *path, struct vfs_stat *out)
{
    (void)fs;
    memset(out, 0, sizeof(*out));
    out->readonly = 1;
    if (!path[0]) {
        out->is_dir = 1;
        return 0;
    }
    const struct boot_module *m = program_find(path);
    if (!m)
        return -E_NOENT;
    out->size = m->size;
    return 0;
}

static int b_ro(struct fs *fs, const char *path)
{
    (void)fs; (void)path;
    return -E_ROFS;
}

static const struct fs_ops ops = {
    .open = b_open, .read = b_read, .write = b_write, .size = b_size, .close = b_close,
    .readdir = b_readdir, .stat = b_stat, .mkdir = b_ro, .unlink = b_ro,
};

static struct fs bootfs = { .ops = &ops, .readonly = true, .type = "bootfs" };

void bootfs_mount(void)
{
    vfs_mount("apps", &bootfs);
}
