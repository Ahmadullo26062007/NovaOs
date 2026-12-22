/* NovaOS — virtual file system.
 *
 * Absolute paths only. "/" lists the mount points; each mount ("/apps",
 * "/disk0", ...) is served by a file system driver through struct fs_ops,
 * which receives the path relative to the mount ("" = its root).
 * Errors are negative errno values (see nova/syscall.h).
 */
#ifndef NOVA_VFS_H
#define NOVA_VFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VFS_PATH_MAX  256
#define VFS_NAME_MAX  128

/* open flags (shared with userspace) */
#define O_RDONLY  0x0
#define O_WRONLY  0x1
#define O_RDWR    0x2
#define O_ACCMODE 0x3
#define O_CREAT   0x40
#define O_TRUNC   0x200
#define O_APPEND  0x400

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

struct vfs_dirent {
    char     name[VFS_NAME_MAX];
    uint64_t size;
    uint32_t is_dir;
};

struct vfs_stat {
    uint64_t size;
    uint32_t is_dir;
    uint32_t readonly;
};

struct fs;

struct fs_ops {
    int  (*open)(struct fs *fs, const char *path, int flags, void **handle);
    long (*read)(struct fs *fs, void *h, uint64_t off, void *buf, size_t n);
    long (*write)(struct fs *fs, void *h, uint64_t off, const void *buf, size_t n);
    uint64_t (*size)(struct fs *fs, void *h);
    void (*close)(struct fs *fs, void *h);
    int  (*readdir)(struct fs *fs, const char *path, size_t index, struct vfs_dirent *out);
    int  (*stat)(struct fs *fs, const char *path, struct vfs_stat *out);
    int  (*mkdir)(struct fs *fs, const char *path);
    int  (*unlink)(struct fs *fs, const char *path);
    int  (*rename)(struct fs *fs, const char *from, const char *to);   /* optional */
    int  (*truncate)(struct fs *fs, void *h, uint64_t size);           /* optional */
    /* optional: do two handles refer to the same file? (default: h1 == h2) */
    bool (*same)(struct fs *fs, void *h1, void *h2);
};

struct fs {
    const struct fs_ops *ops;
    void *priv;
    bool readonly;
    const char *type;            /* "fat32", "bootfs" */
};

struct file {
    struct fs *fs;
    void *handle;
    uint64_t pos;
    int flags;
};

bool vfs_mount(const char *name, struct fs *fs);    /* mounted at "/<name>" */
size_t vfs_mount_count(void);
const char *vfs_mount_name(size_t i, struct fs **fs);

int  vfs_open(const char *path, int flags, struct file **out);
long vfs_read(struct file *f, void *buf, size_t n);
long vfs_write(struct file *f, const void *buf, size_t n);
long vfs_seek(struct file *f, int64_t off, int whence);
void vfs_close(struct file *f);
/* Sets the file size (zeros are appended when it grows). */
int  vfs_truncate(struct file *f, uint64_t size);
int  vfs_readdir(const char *path, size_t index, struct vfs_dirent *out);
int  vfs_stat(const char *path, struct vfs_stat *out);
int  vfs_mkdir(const char *path);
int  vfs_unlink(const char *path);
/* Byte-range locks (Windows LockFileEx semantics, owned by the open file,
 * released by vfs_unlock or when it is closed). Exclusive: other opens can
 * neither read nor write the range; shared: nobody writes it. Reads and
 * writes that hit such a range fail with -E_ACCES.
 * vfs_lock: 0, -E_AGAIN (held by another open, no VFS_LOCK_WAIT), -E_INTR.
 * vfs_unlock: the exact range locked before by this open, else -E_NOENT. */
#define VFS_LOCK_EXCLUSIVE 1
#define VFS_LOCK_WAIT      2
int  vfs_lock(struct file *f, uint64_t start, uint64_t len, int flags);
int  vfs_unlock(struct file *f, uint64_t start, uint64_t len);
/* Both paths on the same file system (-E_XDEV otherwise). */
int  vfs_rename(const char *from, const char *to);

/* Normalises an absolute path ("//a/./b/../c" -> "/a/c"). 0 or -errno. */
int vfs_normalize(const char *in, char *out, size_t size);

/* File system drivers */
void bootfs_mount(void);
/* Mounts every FAT32 volume found on block devices as /disk0, /disk1... */
int fat32_mount_all(void);

#endif
