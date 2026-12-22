/* mglock.exe — Phase 9.10: byte-range file locks (LockFile, LockFileEx,
 * UnlockFile(Ex)) with the Windows rules, on a file of the FAT disk:
 *   - exclusive and shared locks between two handles of one process,
 *   - ReadFile/WriteFile refused inside a range locked by another handle,
 *   - unlocking needs the exact range, closing a handle frees its locks,
 *   - a blocking LockFileEx waits until the range is free,
 *   - between processes: "mglock.exe hold" locks a byte and, once the main
 *     run has seen it taken (LOCK.GO appears), exits without unlocking;
 *     the main run's blocking lock is then granted.
 * Run "run mglock.exe hold" first, then "run mglock.exe". */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define PATH "C:\\disk0\\LOCK.DAT"
#define GO_PATH "C:\\disk0\\LOCK.GO"
#define HOLD_BYTE 0x7fff0000u

static int checks, failed;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok)
        failed++;
    printf("mglock: %s: %s\n", ok ? "ok" : "FAILED", what);
    fflush(stdout);
}

static HANDLE open_rw(void)
{
    return CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static OVERLAPPED at(DWORD off)
{
    OVERLAPPED o;
    memset(&o, 0, sizeof(o));
    o.Offset = off;
    return o;
}

static BOOL lock(HANDLE h, DWORD off, DWORD len, DWORD flags)
{
    OVERLAPPED o = at(off);
    return LockFileEx(h, flags, 0, len, 0, &o);
}

static BOOL unlock(HANDLE h, DWORD off, DWORD len)
{
    OVERLAPPED o = at(off);
    return UnlockFileEx(h, 0, len, 0, &o);
}

/* Fails as expected, with this error? */
static int refused(BOOL r, DWORD err)
{
    return !r && GetLastError() == err;
}

static BOOL read_at(HANDLE h, DWORD off, char *buf, DWORD n)
{
    OVERLAPPED o = at(off);
    DWORD got = 0;
    return ReadFile(h, buf, n, &got, &o) && got == n;
}

static BOOL write_at(HANDLE h, DWORD off, const char *buf, DWORD n)
{
    OVERLAPPED o = at(off);
    DWORD put = 0;
    return WriteFile(h, buf, n, &put, &o) && put == n;
}

#define EXCL (LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY)
#define SHARED LOCKFILE_FAIL_IMMEDIATELY

static HANDLE waiter_handle;
static volatile LONG waiter_done;

static DWORD WINAPI waiter(void *arg)
{
    (void)arg;
    if (lock(waiter_handle, 500, 1, LOCKFILE_EXCLUSIVE_LOCK)) {   /* blocks */
        InterlockedExchange(&waiter_done, 1);
        unlock(waiter_handle, 500, 1);
    } else {
        InterlockedExchange(&waiter_done, -1);
    }
    return 0;
}

int main(int argc, char **argv)
{
    char buf[64];
    setvbuf(stdout, NULL, _IOFBF, 4096);

    if (argc > 1 && !strcmp(argv[1], "hold")) {
        /* Another process: take a lock and end without unlocking it. */
        HANDLE h = open_rw();
        BOOL ok = h != INVALID_HANDLE_VALUE && lock(h, HOLD_BYTE, 1, EXCL);
        printf("mglock: holding byte %#x: %s\n", HOLD_BYTE, ok ? "yes" : "NO");
        fflush(stdout);
        /* Until the main run has seen the byte taken (it creates GO_PATH);
         * then a little longer, so its blocking lock really waits. */
        for (int i = 0; i < 1200 && GetFileAttributesA(GO_PATH) == INVALID_FILE_ATTRIBUTES; i++)
            Sleep(50);
        Sleep(500);
        printf("mglock: holder exits without unlocking\n");
        fflush(stdout);
        return 0;
    }

    HANDLE h1 = open_rw(), h2 = open_rw();
    check(h1 != INVALID_HANDLE_VALUE && h2 != INVALID_HANDLE_VALUE, "two handles on " PATH);
    char data[4096];
    for (int i = 0; i < 4096; i++)
        data[i] = (char)('a' + i % 26);
    check(write_at(h1, 0, data, sizeof(data)), "4096 bytes written");

    /* Between processes (the holder started before us). */
    DWORD t0 = GetTickCount();
    check(refused(lock(h1, HOLD_BYTE, 1, EXCL), ERROR_LOCK_VIOLATION),
          "byte locked by another process: refused");
    CloseHandle(CreateFileA(GO_PATH, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    BOOL got = lock(h1, HOLD_BYTE, 1, LOCKFILE_EXCLUSIVE_LOCK);
    DWORD waited = GetTickCount() - t0;
    printf("mglock: waited %lu ms for the other process\n", (unsigned long)waited);
    check(got && waited >= 300, "blocking lock granted when that process ended (its locks freed)");
    unlock(h1, HOLD_BYTE, 1);
    DeleteFileA(GO_PATH);

    /* Exclusive locks. */
    check(lock(h1, 0, 100, EXCL), "h1: exclusive lock on 0..99");
    check(refused(lock(h2, 50, 10, EXCL), ERROR_LOCK_VIOLATION), "h2: exclusive 50..59 refused");
    check(refused(lock(h2, 0, 10, SHARED), ERROR_LOCK_VIOLATION), "h2: shared 0..9 refused");
    check(refused(lock(h1, 10, 10, EXCL), ERROR_LOCK_VIOLATION),
          "h1: exclusive over its own lock refused");
    check(lock(h2, 100, 10, EXCL) && unlock(h2, 100, 10), "h2: adjacent range 100..109 is free");
    check(refused(read_at(h2, 0, buf, 10), ERROR_LOCK_VIOLATION), "h2: ReadFile in the range refused");
    check(refused(write_at(h2, 90, "xxxxxxxxxxxxxxxxxxxx", 20), ERROR_LOCK_VIOLATION),
          "h2: WriteFile overlapping the range refused");
    check(read_at(h2, 200, buf, 10) && !memcmp(buf, data + 200, 10), "h2: ReadFile outside the range");
    check(read_at(h1, 0, buf, 10) && write_at(h1, 0, "ABC", 3), "h1 (owner): read and write inside");
    check(refused(unlock(h2, 0, 100), ERROR_NOT_LOCKED), "h2 cannot unlock h1's range");
    check(refused(unlock(h1, 0, 50), ERROR_NOT_LOCKED), "unlock needs the exact range");
    check(unlock(h1, 0, 100) && read_at(h2, 0, buf, 3) && !memcmp(buf, "ABC", 3),
          "after unlocking, h2 reads h1's write");

    /* Shared locks. */
    check(lock(h1, 1000, 10, SHARED) && lock(h2, 1000, 10, SHARED), "two shared locks on 1000..1009");
    check(refused(write_at(h2, 1005, "z", 1), ERROR_LOCK_VIOLATION) &&
              refused(write_at(h1, 1005, "z", 1), ERROR_LOCK_VIOLATION),
          "shared range: nobody writes (owner too)");
    check(read_at(h1, 1000, buf, 10) && read_at(h2, 1000, buf, 10), "shared range: both read");
    check(refused(lock(h2, 1000, 1, EXCL), ERROR_LOCK_VIOLATION), "exclusive over shared refused");
    check(unlock(h1, 1000, 10) && unlock(h2, 1000, 10), "shared locks released");

    /* Beyond the end of the file (SQLite's lock bytes are at 1 GiB). */
    check(lock(h1, 0x40000000, 1, EXCL) && refused(lock(h2, 0x40000000, 1, SHARED), ERROR_LOCK_VIOLATION)
              && unlock(h1, 0x40000000, 1),
          "lock at 1 GiB, past the end of the file");

    /* LockFile / UnlockFile (exclusive, never waits). */
    check(LockFile(h1, 300, 0, 4, 0) && !LockFile(h2, 302, 0, 1, 0) && UnlockFile(h1, 300, 0, 4, 0),
          "LockFile / UnlockFile");

    /* A blocking LockFileEx waits for the range. */
    check(lock(h1, 500, 1, EXCL), "h1 locks byte 500");
    waiter_handle = h2;
    HANDLE t = CreateThread(NULL, 0, waiter, NULL, 0, NULL);
    Sleep(300);
    LONG before = waiter_done;
    unlock(h1, 500, 1);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    check(before == 0 && waiter_done == 1, "blocking LockFileEx waited, then got the lock");

    /* Closing a handle frees its locks. */
    HANDLE h3 = open_rw();
    check(lock(h3, 0, 10, EXCL) && refused(lock(h2, 0, 10, EXCL), ERROR_LOCK_VIOLATION),
          "h3 locks 0..9");
    CloseHandle(h3);
    check(lock(h2, 0, 10, EXCL) && unlock(h2, 0, 10), "after CloseHandle(h3) the range is free");

    CloseHandle(h1);
    CloseHandle(h2);
    if (failed)
        printf("mglock: %d of %d checks FAILED\n", failed, checks);
    else
        printf("mglock: all %d checks passed\n", checks);
    fflush(stdout);
    return failed != 0;
}
