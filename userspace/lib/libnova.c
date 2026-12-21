/* NovaOS SDK — system call wrappers and formatted output. */
#include <stdarg.h>
#include <nova.h>
#include <nova/format.h>      /* shared with the kernel: kernel/lib/format.c */

void exit(int code)
{
    nova_syscall(SYS_EXIT, code, 0, 0);
    for (;;)
        ;
}

long write(int fd, const void *buf, size_t len)
{
    return nova_syscall(SYS_WRITE, fd, (long)buf, (long)len);
}

int getpid(void) { return (int)nova_syscall(SYS_GETPID, 0, 0, 0); }
void yield(void) { nova_syscall(SYS_YIELD, 0, 0, 0); }
void sleep_ms(uint64_t ms) { nova_syscall(SYS_SLEEP, (long)ms, 0, 0); }
uint64_t uptime_ms(void) { return (uint64_t)nova_syscall(SYS_UPTIME, 0, 0, 0); }

int printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    write(1, buf, len);
    return n;
}

int puts(const char *s)
{
    write(1, s, strlen(s));
    write(1, "\n", 1);
    return 0;
}


long nova_file_read(const char *name, void *buf, size_t size)
{
    return nova_syscall(SYS_FILE_READ, (long)name, (long)buf, (long)size);
}

long nova_getarg(char *buf, size_t size)
{
    return nova_syscall(SYS_GETARG, (long)buf, (long)size, 0);
}

long nova_protect(void *addr, size_t len, int prot)
{
    return nova_syscall(SYS_PROTECT, (long)addr, (long)len, prot);
}

int open(const char *path, int flags) { return (int)nova_syscall(SYS_OPEN, (long)path, flags, 0); }
long read(int fd, void *buf, size_t len) { return nova_syscall(SYS_READ, fd, (long)buf, (long)len); }
int close(int fd) { return (int)nova_syscall(SYS_CLOSE, fd, 0, 0); }
long seek(int fd, long offset, int whence) { return nova_syscall(SYS_SEEK, fd, offset, whence); }
int readdir(const char *path, size_t index, struct nova_dirent *out)
{
    return (int)nova_syscall(SYS_READDIR, (long)path, (long)index, (long)out);
}
int stat(const char *path, struct nova_stat *out) { return (int)nova_syscall(SYS_STAT, (long)path, (long)out, 0); }
int mkdir(const char *path) { return (int)nova_syscall(SYS_MKDIR, (long)path, 0, 0); }
int unlink(const char *path) { return (int)nova_syscall(SYS_UNLINK, (long)path, 0, 0); }
