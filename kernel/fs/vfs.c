/* NovaOS — VFS: mount table, path handling, file objects. */
#include <nova/heap.h>
#include <nova/kprintf.h>
#include <nova/mutex.h>
#include <nova/sched.h>
#include <nova/spinlock.h>
#include <nova/string.h>
#include <nova/syscall.h>
#include <nova/vfs.h>

#define MAX_MOUNTS 16

static struct {
    char name[16];
    struct fs *fs;
} mounts[MAX_MOUNTS];
static size_t mount_count;
/* One lock for all file system operations (drivers are not reentrant). */
static mutex_t vfs_mutex = MUTEX_INIT;

bool vfs_mount(const char *name, struct fs *fs)
{
    if (mount_count >= MAX_MOUNTS || strlen(name) >= sizeof(mounts[0].name))
        return false;
    size_t i = mount_count++;
    memcpy(mounts[i].name, name, strlen(name) + 1);
    mounts[i].fs = fs;
    klog("vfs", "mounted %s on /%s%s", fs->type, name, fs->readonly ? " (read-only)" : "");
    return true;
}

size_t vfs_mount_count(void) { return mount_count; }

const char *vfs_mount_name(size_t i, struct fs **fs)
{
    if (i >= mount_count)
        return NULL;
    if (fs)
        *fs = mounts[i].fs;
    return mounts[i].name;
}

int vfs_normalize(const char *in, char *out, size_t size)
{
    if (!in || in[0] != '/')
        return -E_INVAL;
    if (strlen(in) >= VFS_PATH_MAX)
        return -E_NAMETOOLONG;
    size_t len = 0;
    out[len++] = '/';
    const char *p = in;
    while (*p) {
        while (*p == '/')
            p++;
        const char *start = p;
        while (*p && *p != '/')
            p++;
        size_t n = (size_t)(p - start);
        if (n == 0 || (n == 1 && start[0] == '.'))
            continue;
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            if (len > 1) {                       /* drop the last component */
                len--;
                while (len > 1 && out[len - 1] != '/')
                    len--;
            }
            continue;
        }
        if (n >= VFS_NAME_MAX)
            return -E_NAMETOOLONG;
        if (len + n + 2 > size)
            return -E_NAMETOOLONG;
        if (len > 1)
            out[len++] = '/';
        memcpy(out + len, start, n);
        len += n;
    }
    out[len] = '\0';
    return 0;
}

/* "/disk0/a/b" -> mount disk0, rest "a/b". rest = "" for the mount root;
 * returns NULL fs for "/" itself. */
static int resolve(const char *path, struct fs **fs, char *rest)
{
    char norm[VFS_PATH_MAX];
    int r = vfs_normalize(path, norm, sizeof(norm));
    if (r)
        return r;
    *fs = NULL;
    rest[0] = '\0';
    if (!strcmp(norm, "/"))
        return 0;
    const char *name = norm + 1;
    size_t n = 0;
    while (name[n] && name[n] != '/')
        n++;
    for (size_t i = 0; i < mount_count; i++) {
        if (strlen(mounts[i].name) == n && !memcmp(mounts[i].name, name, n)) {
            *fs = mounts[i].fs;
            const char *r2 = name[n] ? name + n + 1 : "";
            memcpy(rest, r2, strlen(r2) + 1);
            return 0;
        }
    }
    return -E_NOENT;
}

int vfs_open(const char *path, int flags, struct file **out)
{
    struct fs *fs;
    char rest[VFS_PATH_MAX];
    mutex_lock(&vfs_mutex);
    int r = resolve(path, &fs, rest);
    if (!r && !fs)
        r = -E_ISDIR;
    if (!r && fs->readonly && ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC))))
        r = -E_ROFS;
    void *h = NULL;
    if (!r)
        r = fs->ops->open(fs, rest, flags, &h);
    if (!r) {
        struct file *f = kcalloc(1, sizeof(*f));
        if (!f) {
            fs->ops->close(fs, h);
            r = -E_NOMEM;
        } else {
            f->fs = fs;
            f->handle = h;
            f->flags = flags;
            *out = f;
        }
    }
    mutex_unlock(&vfs_mutex);
    return r;
}

/* ------------------------------------------------------------ byte-range locks
 *
 * Windows semantics (LockFileEx): a lock belongs to one open file (struct
 * file); exclusive locks keep other opens from reading and writing the
 * range, shared locks keep everybody (the owner too) from writing it.
 * Kept in memory only, under a spinlock: vfs_close may run where the
 * vfs_mutex cannot be taken (process teardown). */
struct range_lock {
    struct file *owner;
    uint64_t start, end;                         /* [start, end), end saturates */
    bool exclusive;
    struct range_lock *next;
};

static spinlock_t locks_lock = SPINLOCK_INIT;
static struct range_lock *locks;
static volatile uint32_t locks_seq;              /* changes when a lock goes away */
#define LOCK_WAIT_KEY2 0x4c4f434bull             /* "LOCK" */

static bool same_file(struct file *a, struct file *b)
{
    if (a == b)
        return true;
    if (a->fs != b->fs)
        return false;
    return a->fs->ops->same ? a->fs->ops->same(a->fs, a->handle, b->handle)
                            : a->handle == b->handle;
}

static uint64_t range_end(uint64_t start, uint64_t len)
{
    return start + len < start ? UINT64_MAX : start + len;
}

/* locks_lock held. Does the new lock (or I/O) conflict with a lock of
 * another open? I/O: write = true for writes. */
static bool lock_conflict(struct file *f, uint64_t start, uint64_t end, bool exclusive)
{
    if (start >= end)
        return false;                            /* zero-length: never conflicts */
    for (struct range_lock *l = locks; l; l = l->next) {
        if (l->start >= end || start >= l->end || !same_file(l->owner, f))
            continue;
        if (l->owner == f) {
            if (exclusive)
                return true;                     /* no exclusive over an own lock */
            continue;
        }
        if (exclusive || l->exclusive)
            return true;
    }
    return false;
}

/* locks_lock held: may f read (write = false) or write [start, end)? */
static bool io_blocked(struct file *f, uint64_t start, uint64_t end, bool write)
{
    for (struct range_lock *l = locks; l; l = l->next) {
        if (l->start >= end || start >= l->end || !same_file(l->owner, f))
            continue;
        if (l->owner == f ? (write && !l->exclusive) : (write || l->exclusive))
            return true;
    }
    return false;
}

static bool io_allowed(struct file *f, uint64_t pos, size_t n, bool write)
{
    if (!locks || !n)
        return true;
    uint64_t fl = spin_lock_irqsave(&locks_lock);
    bool ok = !io_blocked(f, pos, range_end(pos, n), write);
    spin_unlock_irqrestore(&locks_lock, fl);
    return ok;
}

int vfs_lock(struct file *f, uint64_t start, uint64_t len, int flags)
{
    struct range_lock *nl = kmalloc(sizeof(*nl));
    if (!nl)
        return -E_NOMEM;
    nl->owner = f;
    nl->start = start;
    nl->end = range_end(start, len);
    nl->exclusive = flags & VFS_LOCK_EXCLUSIVE;
    for (;;) {
        uint64_t fl = spin_lock_irqsave(&locks_lock);
        if (!lock_conflict(f, nl->start, nl->end, nl->exclusive)) {
            nl->next = locks;
            locks = nl;
            spin_unlock_irqrestore(&locks_lock, fl);
            return 0;
        }
        uint32_t seen = locks_seq;
        spin_unlock_irqrestore(&locks_lock, fl);
        if (!(flags & VFS_LOCK_WAIT)) {
            kfree(nl);
            return -E_AGAIN;
        }
        if (sched_kwait((uint64_t)&locks_seq, LOCK_WAIT_KEY2, &locks_seq, seen, 0) == -4) {
            kfree(nl);
            return -E_INTR;
        }
    }
}

static void locks_changed(void)
{
    sched_wake((uint64_t)&locks_seq, LOCK_WAIT_KEY2, 1 << 30);
}

int vfs_unlock(struct file *f, uint64_t start, uint64_t len)
{
    uint64_t end = range_end(start, len);
    struct range_lock *gone = NULL;
    uint64_t fl = spin_lock_irqsave(&locks_lock);
    for (struct range_lock **pp = &locks; *pp; pp = &(*pp)->next)
        if ((*pp)->owner == f && (*pp)->start == start && (*pp)->end == end) {
            gone = *pp;
            *pp = gone->next;
            locks_seq++;
            break;
        }
    spin_unlock_irqrestore(&locks_lock, fl);
    if (!gone)
        return -E_NOENT;                         /* not locked by this open */
    kfree(gone);
    locks_changed();
    return 0;
}

/* All locks of an open file go away when it is closed. */
static void unlock_all(struct file *f)
{
    struct range_lock *gone = NULL;
    uint64_t fl = spin_lock_irqsave(&locks_lock);
    for (struct range_lock **pp = &locks; *pp;) {
        struct range_lock *l = *pp;
        if (l->owner == f) {
            *pp = l->next;
            l->next = gone;
            gone = l;
        } else {
            pp = &l->next;
        }
    }
    if (gone)
        locks_seq++;
    spin_unlock_irqrestore(&locks_lock, fl);
    if (!gone)
        return;
    while (gone) {
        struct range_lock *n = gone->next;
        kfree(gone);
        gone = n;
    }
    locks_changed();
}

long vfs_read(struct file *f, void *buf, size_t n)
{
    if ((f->flags & O_ACCMODE) == O_WRONLY)
        return -E_BADF;
    mutex_lock(&vfs_mutex);
    long r = io_allowed(f, f->pos, n, false) ? f->fs->ops->read(f->fs, f->handle, f->pos, buf, n)
                                             : -E_ACCES;
    if (r > 0)
        f->pos += (uint64_t)r;
    mutex_unlock(&vfs_mutex);
    return r;
}

long vfs_write(struct file *f, const void *buf, size_t n)
{
    if ((f->flags & O_ACCMODE) == O_RDONLY)
        return -E_BADF;
    mutex_lock(&vfs_mutex);
    if (f->flags & O_APPEND)
        f->pos = f->fs->ops->size(f->fs, f->handle);
    long r = io_allowed(f, f->pos, n, true) ? f->fs->ops->write(f->fs, f->handle, f->pos, buf, n)
                                            : -E_ACCES;
    if (r > 0)
        f->pos += (uint64_t)r;
    mutex_unlock(&vfs_mutex);
    return r;
}

int vfs_truncate(struct file *f, uint64_t size)
{
    if ((f->flags & O_ACCMODE) == O_RDONLY)
        return -E_BADF;
    mutex_lock(&vfs_mutex);
    int r = f->fs->readonly ? -E_ROFS
          : f->fs->ops->truncate ? f->fs->ops->truncate(f->fs, f->handle, size) : -E_NOSYS;
    mutex_unlock(&vfs_mutex);
    return r;
}

long vfs_seek(struct file *f, int64_t off, int whence)
{
    mutex_lock(&vfs_mutex);
    int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (int64_t)f->pos :
                   (int64_t)f->fs->ops->size(f->fs, f->handle);
    long r;
    if (whence > SEEK_END || base + off < 0) {
        r = -E_INVAL;
    } else {
        f->pos = (uint64_t)(base + off);
        r = (long)f->pos;
    }
    mutex_unlock(&vfs_mutex);
    return r;
}

/* Never does I/O (drivers write through), so it is safe anywhere. */
void vfs_close(struct file *f)
{
    if (!f)
        return;
    unlock_all(f);
    f->fs->ops->close(f->fs, f->handle);
    kfree(f);
}

int vfs_readdir(const char *path, size_t index, struct vfs_dirent *out)
{
    struct fs *fs;
    char rest[VFS_PATH_MAX];
    mutex_lock(&vfs_mutex);
    int r = resolve(path, &fs, rest);
    if (!r && !fs) {                             /* "/": the mount points */
        if (index < mount_count) {
            memset(out, 0, sizeof(*out));
            memcpy(out->name, mounts[index].name, strlen(mounts[index].name) + 1);
            out->is_dir = 1;
        } else {
            r = -E_NOENT;
        }
    } else if (!r) {
        r = fs->ops->readdir(fs, rest, index, out);
    }
    mutex_unlock(&vfs_mutex);
    return r;
}

int vfs_stat(const char *path, struct vfs_stat *out)
{
    struct fs *fs;
    char rest[VFS_PATH_MAX];
    mutex_lock(&vfs_mutex);
    int r = resolve(path, &fs, rest);
    if (!r && !fs) {
        memset(out, 0, sizeof(*out));
        out->is_dir = 1;
        out->readonly = 1;
    } else if (!r) {
        r = fs->ops->stat(fs, rest, out);
        if (!r && fs->readonly)
            out->readonly = 1;
    }
    mutex_unlock(&vfs_mutex);
    return r;
}

static int modify(const char *path, bool mk)
{
    struct fs *fs;
    char rest[VFS_PATH_MAX];
    mutex_lock(&vfs_mutex);
    int r = resolve(path, &fs, rest);
    if (!r && (!fs || !rest[0]))
        r = -E_EXIST;                            /* "/" or a mount root */
    if (!r && fs->readonly)
        r = -E_ROFS;
    if (!r)
        r = mk ? fs->ops->mkdir(fs, rest) : fs->ops->unlink(fs, rest);
    mutex_unlock(&vfs_mutex);
    return r;
}

int vfs_mkdir(const char *path) { return modify(path, true); }
int vfs_unlink(const char *path) { return modify(path, false); }

int vfs_rename(const char *from, const char *to)
{
    struct fs *fs1, *fs2;
    char r1[VFS_PATH_MAX], r2[VFS_PATH_MAX];
    mutex_lock(&vfs_mutex);
    int r = resolve(from, &fs1, r1);
    if (!r)
        r = resolve(to, &fs2, r2);
    if (!r && (!fs1 || !r1[0] || !fs2 || !r2[0]))
        r = -E_EXIST;                            /* "/" or a mount root */
    if (!r && fs1 != fs2)
        r = -E_XDEV;
    if (!r && fs1->readonly)
        r = -E_ROFS;
    if (!r)
        r = fs1->ops->rename ? fs1->ops->rename(fs1, r1, r2) : -E_NOSYS;
    mutex_unlock(&vfs_mutex);
    return r;
}
