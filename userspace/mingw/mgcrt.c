/* mgcrt.exe — Phase 9.5: an ordinary C program built with the mingw-w64
 * GCC toolchain (x86_64-w64-mingw32-gcc, default options): mingw's own
 * CRT start-up code, Wine's msvcrt.dll, kernel32 threads and locks.
 * Nothing here knows about NovaOS. Run as "mgcrt.exe alpha 42". */
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int checks, failed;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok)
        failed++;
    printf("mgcrt: %s: %s\n", ok ? "ok" : "FAILED", what);
    fflush(stdout);
}

/* A data import without __declspec(dllimport): GNU ld resolves it with
 * "pseudo relocations" that mingw's start-up code applies at run time
 * (VirtualQuery + VirtualProtect on .rdata/.data). */
extern int sys_nerr_var __asm__("_sys_nerr");     /* <stdlib.h> declares it dllimport */
static int *sys_nerr_ptr = &sys_nerr_var;

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

/* ---------------------------------------------------------------- threads */

static CRITICAL_SECTION lock;
static long counter;

static unsigned __stdcall adder(void *arg)
{
    int n = (int)(INT_PTR)arg;
    for (int i = 0; i < n; i++) {
        EnterCriticalSection(&lock);
        counter++;
        LeaveCriticalSection(&lock);
    }
    return 7;
}

/* A bounded queue with two condition variables (producer/consumer). */
#define QSIZE 4
static CRITICAL_SECTION qlock;
static CONDITION_VARIABLE not_empty, not_full;
static int queue[QSIZE], qhead, qcount;
static long consumed_sum;

static DWORD WINAPI producer(void *arg)
{
    (void)arg;
    for (int i = 1; i <= 200; i++) {
        EnterCriticalSection(&qlock);
        while (qcount == QSIZE)
            SleepConditionVariableCS(&not_full, &qlock, INFINITE);
        queue[(qhead + qcount++) % QSIZE] = i;
        WakeConditionVariable(&not_empty);
        LeaveCriticalSection(&qlock);
    }
    return 0;
}

static DWORD WINAPI consumer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 100; i++) {
        EnterCriticalSection(&qlock);
        while (qcount == 0)
            SleepConditionVariableCS(&not_empty, &qlock, INFINITE);
        consumed_sum += queue[qhead];
        qhead = (qhead + 1) % QSIZE;
        qcount--;
        WakeConditionVariable(&not_full);
        LeaveCriticalSection(&qlock);
    }
    return 0;
}

static SRWLOCK srw = SRWLOCK_INIT;
static long table[8];
static volatile LONG bad_reads;

static DWORD WINAPI srw_writer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 2000; i++) {
        AcquireSRWLockExclusive(&srw);
        for (int k = 0; k < 8; k++)
            table[k]++;
        ReleaseSRWLockExclusive(&srw);
    }
    return 0;
}

static DWORD WINAPI srw_reader(void *arg)
{
    (void)arg;
    for (int i = 0; i < 2000; i++) {
        AcquireSRWLockShared(&srw);
        for (int k = 1; k < 8; k++)
            if (table[k] != table[0])
                InterlockedIncrement(&bad_reads);
        ReleaseSRWLockShared(&srw);
    }
    return 0;
}

static void test_threads(void)
{
    InitializeCriticalSection(&lock);
    HANDLE t[4];
    for (int i = 0; i < 4; i++)
        t[i] = (HANDLE)_beginthreadex(NULL, 0, adder, (void *)(INT_PTR)25000, 0, NULL);
    WaitForMultipleObjects(4, t, TRUE, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(t[0], &code);
    for (int i = 0; i < 4; i++)
        CloseHandle(t[i]);
    char msg[80];
    snprintf(msg, sizeof(msg), "4 _beginthreadex threads, counter = %ld, exit code %lu",
             counter, code);
    check(counter == 100000 && code == 7, msg);

    InitializeCriticalSection(&qlock);
    InitializeConditionVariable(&not_empty);
    InitializeConditionVariable(&not_full);
    HANDLE q[3];
    DWORD tid;
    q[0] = CreateThread(NULL, 0, producer, NULL, 0, &tid);
    q[1] = CreateThread(NULL, 0, consumer, NULL, 0, NULL);
    q[2] = CreateThread(NULL, 0, consumer, NULL, 0, NULL);
    check(GetThreadId(q[0]) == tid, "GetThreadId");
    WaitForMultipleObjects(3, q, TRUE, INFINITE);
    for (int i = 0; i < 3; i++)
        CloseHandle(q[i]);
    snprintf(msg, sizeof(msg), "condition variables: consumed sum = %ld", consumed_sum);
    check(consumed_sum == 200 * 201 / 2, msg);

    EnterCriticalSection(&qlock);
    DWORD t0 = GetTickCount();
    BOOL r = SleepConditionVariableCS(&not_empty, &qlock, 50);
    DWORD dt = GetTickCount() - t0;
    LeaveCriticalSection(&qlock);
    check(!r && GetLastError() == ERROR_TIMEOUT && dt >= 40, "SleepConditionVariableCS timeout");

    HANDLE s[4];
    s[0] = CreateThread(NULL, 0, srw_writer, NULL, 0, NULL);
    s[1] = CreateThread(NULL, 0, srw_writer, NULL, 0, NULL);
    s[2] = CreateThread(NULL, 0, srw_reader, NULL, 0, NULL);
    s[3] = CreateThread(NULL, 0, srw_reader, NULL, 0, NULL);
    WaitForMultipleObjects(4, s, TRUE, INFINITE);
    for (int i = 0; i < 4; i++)
        CloseHandle(s[i]);
    snprintf(msg, sizeof(msg), "SRW lock: table[7] = %ld, torn reads %ld", table[7], (long)bad_reads);
    check(table[7] == 4000 && bad_reads == 0, msg);
}

/* Events, mutexes, semaphores. */
static HANDLE ev_go, ev_done, sem, mtx;
static volatile LONG in_mutex, mutex_overlap;

static DWORD WINAPI waiter(void *arg)
{
    (void)arg;
    WaitForSingleObject(ev_go, INFINITE);            /* manual-reset: all pass */
    WaitForSingleObject(sem, INFINITE);
    for (int i = 0; i < 200; i++) {
        WaitForSingleObject(mtx, INFINITE);
        if (InterlockedIncrement(&in_mutex) != 1)
            InterlockedIncrement(&mutex_overlap);
        WaitForSingleObject(mtx, INFINITE);          /* recursive */
        InterlockedDecrement(&in_mutex);
        ReleaseMutex(mtx);
        ReleaseMutex(mtx);
    }
    SetEvent(ev_done);
    return 0;
}

static void test_sync(void)
{
    ev_go = CreateEventA(NULL, TRUE, FALSE, NULL);
    ev_done = CreateEventA(NULL, FALSE, FALSE, NULL);
    sem = CreateSemaphoreA(NULL, 0, 3, NULL);
    mtx = CreateMutexA(NULL, FALSE, NULL);
    check(ev_go && ev_done && sem && mtx, "CreateEvent / CreateSemaphore / CreateMutex");
    check(WaitForSingleObject(ev_go, 30) == WAIT_TIMEOUT, "WaitForSingleObject(event, 30 ms) timeout");
    HANDLE t[3];
    for (int i = 0; i < 3; i++)
        t[i] = CreateThread(NULL, 0, waiter, NULL, 0, NULL);
    Sleep(20);
    SetEvent(ev_go);
    LONG prev = -1;
    check(ReleaseSemaphore(sem, 3, &prev) && prev == 0, "ReleaseSemaphore(3)");
    check(!ReleaseSemaphore(sem, 5, NULL) && GetLastError() == ERROR_TOO_MANY_POSTS,
          "ReleaseSemaphore over the maximum fails");
    check(!ReleaseMutex(mtx) && GetLastError() == ERROR_NOT_OWNER, "ReleaseMutex without owning it");
    DWORD r = WaitForMultipleObjects(3, t, TRUE, 10000);
    check(r == WAIT_OBJECT_0 && mutex_overlap == 0, "3 threads: event + semaphore + recursive mutex");
    HANDLE two[2] = { ev_go, ev_done };
    ResetEvent(ev_go);
    r = WaitForMultipleObjects(2, two, FALSE, 0);    /* ev_done set 3x, auto-reset: once */
    check(r == WAIT_OBJECT_0 + 1 && WaitForSingleObject(ev_done, 0) == WAIT_TIMEOUT,
          "WaitForMultipleObjects(any) + auto-reset event");
    for (int i = 0; i < 3; i++)
        CloseHandle(t[i]);
    CloseHandle(ev_go);
    CloseHandle(ev_done);
    CloseHandle(sem);
    CloseHandle(mtx);
}

/* ---------------------------------------------------------------- memory */

static int global_rw = 1;

static void test_memory(void)
{
    MEMORY_BASIC_INFORMATION m;
    HMODULE self = GetModuleHandleA(NULL);
    check(VirtualQuery((void *)test_memory, &m, sizeof(m)) == sizeof(m) &&
          m.State == MEM_COMMIT && m.Protect == PAGE_EXECUTE_READ && m.Type == MEM_IMAGE &&
          m.AllocationBase == self, "VirtualQuery(.text): image, execute-read");
    check(VirtualQuery(&global_rw, &m, sizeof(m)) && m.Protect == PAGE_READWRITE,
          "VirtualQuery(.data): read-write");

    char *p = VirtualAlloc(NULL, 3 * 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    check(p && VirtualQuery(p + 5000, &m, sizeof(m)) && m.BaseAddress == p + 4096 &&
          m.AllocationBase == p && m.RegionSize == 2 * 4096 && m.Type == MEM_PRIVATE,
          "VirtualQuery(VirtualAlloc block)");
    p[0] = 1;
    DWORD old = 0;
    check(VirtualProtect(p, 4096, PAGE_READONLY, &old) && old == PAGE_READWRITE &&
          VirtualQuery(p, &m, sizeof(m)) && m.Protect == PAGE_READONLY && m.RegionSize == 4096,
          "VirtualProtect -> read-only");
    VirtualFree(p, 0, MEM_RELEASE);
    check(VirtualQuery(p, &m, sizeof(m)) && m.State == MEM_FREE, "VirtualQuery after MEM_RELEASE");

    HLOCAL h = LocalAlloc(LPTR, 100);
    check(h && ((char *)h)[99] == 0 && LocalFree(h) == NULL, "LocalAlloc(LPTR) / LocalFree");

    int *v = malloc(1000 * sizeof(int));
    for (int i = 0; i < 1000; i++)
        v[i] = (i * 7919) % 1000;
    qsort(v, 1000, sizeof(int), cmp_int);
    int sorted = 1;
    for (int i = 0; i < 1000; i++)
        sorted &= v[i] == i;
    v = realloc(v, 1 << 20);
    check(sorted && v && v[999] == 999, "malloc + qsort + realloc(1 MiB)");
    free(v);
}

/* ---------------------------------------------------------------- misc */

static void test_misc(int argc, char **argv)
{
    char msg[120];
    snprintf(msg, sizeof(msg), "argc = %d, argv[1] = %s, argv[2] = %s", argc,
             argc > 1 ? argv[1] : "-", argc > 2 ? argv[2] : "-");
    check(argc == 3 && !strcmp(argv[1], "alpha") && atoi(argv[2]) == 42, msg);

    check(sys_nerr_ptr == &sys_nerr_var && sys_nerr_var > 30 && sys_nerr_var == _sys_nerr, "pseudo relocations (_sys_nerr)");

    snprintf(msg, sizeof(msg), "%.3f %e %g", sqrt(2.0), 12345.678, pow(2, 0.5) * 100);
    check(!strcmp(msg, "1.414 1.234568e+004 141.421") || !strcmp(msg, "1.414 1.234568e+04 141.421"),
          msg);
    check(fabs(strtod("6.02e23", NULL) - 6.02e23) < 1e10 && fabs(sin(M_PI / 6) - 0.5) < 1e-12,
          "strtod, sin");

    char *buf = NULL;
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER |
                             FORMAT_MESSAGE_IGNORE_INSERTS, NULL, ERROR_FILE_NOT_FOUND, 0,
                             (char *)&buf, 0, NULL);
    check(n && buf && !strncmp(buf, "The system cannot find the file specified.", 42),
          "FormatMessageA(ERROR_FILE_NOT_FOUND)");
    LocalFree(buf);
    char out[64];
    DWORD_PTR args[] = { (DWORD_PTR)"NovaOS", 9 };
    n = FormatMessageA(FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ARGUMENT_ARRAY,
                       "%1 phase %2!d!.%n", 0, 0, out, sizeof(out), (va_list *)args);
    check(n == 17 && !strcmp(out, "NovaOS phase 9.\r\n"), "FormatMessageA(%1 %2!d!)");

    FILE *f = fopen("C:\\apps\\mgcrt.exe", "rb");
    char mz[2] = { 0 };
    long size = 0;
    if (f) {
        fread(mz, 1, 2, f);
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fclose(f);
    }
    snprintf(msg, sizeof(msg), "fopen(own .exe): %c%c, %ld bytes", mz[0] ? mz[0] : '?',
             mz[1] ? mz[1] : '?', size);
    check(f && mz[0] == 'M' && mz[1] == 'Z' && size > 4096, msg);
    check(getenv("PATH") != NULL, "getenv(PATH)");
}

int main(int argc, char **argv)
{
    /* mingw's printf emits characters one by one; buffer them so that each
     * line reaches the console in one write (fflush after every line). */
    setvbuf(stdout, NULL, _IOFBF, 4096);
    printf("mgcrt: built by mingw-w64 GCC %d.%d\n", __GNUC__, __GNUC_MINOR__);
    test_misc(argc, argv);
    test_memory();
    test_threads();
    test_sync();
    if (failed)
        printf("mgcrt: %d of %d checks FAILED\n", failed, checks);
    else
        printf("mgcrt: all %d checks passed\n", checks);
    fflush(stdout);
    return failed ? 1 : 0;
}
