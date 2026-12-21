/* fstest — exercises the file system calls on /disk0 (FAT32). */
#include <nova.h>

static int failures;

static void check(int ok, const char *what)
{
    printf("fstest: %-46s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok)
        failures++;
}

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

int main(void)
{
    struct nova_stat st;
    if (stat("/disk0", &st) < 0) {
        printf("fstest: no /disk0 volume\n");
        return 1;
    }
    mkdir("/disk0/fstest");                              /* may already exist */
    check(stat("/disk0/fstest", &st) == 0 && st.is_dir, "mkdir /disk0/fstest");

    /* Write ~5 KB in two calls (spans several 512-byte clusters). */
    int fd = open("/disk0/fstest/Data File.bin", O_WRONLY | O_CREAT | O_TRUNC);
    check(fd >= 3, "create a file with a long name");
    static uint8_t buf[5000], back[5000];
    for (int i = 0; i < 5000; i++)
        buf[i] = (uint8_t)(i * 7 + 3);
    long w1 = write(fd, buf, 3000), w2 = write(fd, buf + 3000, 2000);
    check(w1 == 3000 && w2 == 2000, "write 5000 bytes");
    close(fd);

    check(stat("/disk0/fstest/data file.BIN", &st) == 0 && st.size == 5000,
          "stat (case-insensitive) size 5000");
    fd = open("/disk0/fstest/Data File.bin", O_RDONLY);
    long r = read(fd, back, sizeof(back));
    int same = r == 5000;
    for (int i = 0; same && i < 5000; i++)
        same = back[i] == buf[i];
    check(same, "read back identical");
    check(seek(fd, 4096, SEEK_SET) == 4096 && read(fd, back, 10) == 10 && back[0] == buf[4096],
          "seek + read");
    check(read(fd, back, 10) == 10 && read(fd, back, 2000) == 884, "short read at EOF");
    check(write(fd, "x", 1) == -E_BADF, "write to read-only fd refused");
    close(fd);

    /* Append. */
    fd = open("/disk0/fstest/log.txt", O_WRONLY | O_CREAT | O_TRUNC);
    write(fd, "line 1\n", 7);
    close(fd);
    fd = open("/disk0/fstest/log.txt", O_WRONLY | O_APPEND);
    write(fd, "line 2\n", 7);
    close(fd);
    check(stat("/disk0/fstest/log.txt", &st) == 0 && st.size == 14, "append");

    /* Directory listing. */
    struct nova_dirent d;
    int seen_data = 0, seen_log = 0, n = 0;
    while (readdir("/disk0/fstest", (size_t)n, &d) == 0) {
        seen_data |= streq(d.name, "Data File.bin") && d.size == 5000;
        seen_log |= streq(d.name, "log.txt");
        n++;
    }
    check(seen_data && seen_log, "readdir shows both files");

    /* Errors. */
    check(open("/disk0/fstest/missing", O_RDONLY) == -E_NOENT, "missing file -> ENOENT");
    check(open("/apps/hello", O_WRONLY) == -E_ROFS, "/apps is read-only");
    check(open("/disk0/fstest", O_RDONLY) == -E_ISDIR, "open a directory -> EISDIR");
    check(unlink("/disk0/fstest") == -E_NOTEMPTY, "rmdir non-empty -> ENOTEMPTY");
    check(open("/disk0/fstest/bad:name", O_WRONLY | O_CREAT) == -E_INVAL, "invalid name -> EINVAL");
    check(open((const char *)0xffffffff80001000ull, O_RDONLY) == -E_FAULT, "kernel path pointer -> EFAULT");

    /* Delete one file and recreate the directory content check. */
    check(unlink("/disk0/fstest/log.txt") == 0 && stat("/disk0/fstest/log.txt", &st) == -E_NOENT,
          "unlink");

    printf("fstest: %s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
    return failures;
}
