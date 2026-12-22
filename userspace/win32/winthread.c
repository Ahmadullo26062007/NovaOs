/* winthread.exe — Phase 8.5b test: TEB/PEB through gs:, Windows threads,
 * per-thread last error, TlsAlloc slots, implicit __declspec(thread) TLS
 * with a TLS callback, and DLL_THREAD_ATTACH/DETACH. Runs on 4 CPUs. */
#include "win32.h"

IMPORT volatile int TestThreadAttach, TestThreadDetach;   /* wintest.dll */
IMPORT int WINAPI TestAdd(int, int);

/* ---- the TLS directory a C runtime would normally provide (tlssup.c) ----
 * The linker points the image's TLS data directory at _tls_used. */
typedef void (WINAPI *TLS_CALLBACK)(void *, DWORD, void *);
unsigned long _tls_index;
#pragma section(".tls", read, write)
#pragma section(".tls$ZZZ", read, write)
#pragma section(".CRT$XLA", read)
#pragma section(".CRT$XLB", read)
#pragma section(".CRT$XLZ", read)
__declspec(allocate(".tls")) char _tls_start = 0;
__declspec(allocate(".tls$ZZZ")) char _tls_end = 0;
__declspec(allocate(".CRT$XLA")) TLS_CALLBACK __xl_a = 0;
__declspec(allocate(".CRT$XLZ")) TLS_CALLBACK __xl_z = 0;

static volatile int cb_process, cb_thread_attach, cb_thread_detach;
static void WINAPI tls_callback(void *base, DWORD reason, void *reserved)
{
    (void)base; (void)reserved;
    if (reason == 1)
        cb_process++;
    else if (reason == 2)
        __atomic_fetch_add(&cb_thread_attach, 1, __ATOMIC_RELAXED);
    else if (reason == 3)
        __atomic_fetch_add(&cb_thread_detach, 1, __ATOMIC_RELAXED);
}
__declspec(allocate(".CRT$XLB")) TLS_CALLBACK __xl_b = tls_callback;

struct tls_directory {
    unsigned long long start, end, index, callbacks;
    DWORD zero_fill, characteristics;
};
const struct tls_directory _tls_used = {
    (unsigned long long)&_tls_start, (unsigned long long)&_tls_end,
    (unsigned long long)&_tls_index, (unsigned long long)(&__xl_a + 1), 0, 0,
};

/* ---- implicit TLS: every thread has its own copy, starting at 5 ---- */
__declspec(thread) int tls_counter = 5;
__declspec(thread) char tls_buf[64];

static void *teb(void)
{
    void *t;
    __asm__ volatile("mov %%gs:0x30, %0" : "=r"(t));
    return t;
}

static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        out("winthread: FAILED: ");
        out(what);
        out("\r\n");
    }
}

#define NTHREADS 4
static DWORD slot;
static volatile long shared;
static void *tebs[NTHREADS];
static volatile int thread_ok[NTHREADS];

static DWORD WINAPI worker(void *arg)
{
    int i = (int)(unsigned long long)arg;
    int ok = 1;
    void *my_teb = teb();
    tebs[i] = my_teb;
    ok &= *(void **)((char *)my_teb + 0x30) == my_teb;            /* TEB.Self */
    ok &= *(DWORD *)((char *)my_teb + 0x48) == GetCurrentThreadId();
    ok &= tls_counter == 5 && tls_buf[0] == 0;                    /* fresh copy */
    ok &= TlsGetValue(slot) == 0;                                  /* new thread: 0 */
    SetLastError(1000 + i);
    TlsSetValue(slot, (void *)(unsigned long long)(0x100 + i));
    tls_counter = 100 + i;
    tls_buf[0] = (char)('A' + i);
    for (int k = 0; k < 100000; k++)
        __atomic_fetch_add(&shared, 1, __ATOMIC_RELAXED);
    Sleep(30);                                                     /* other threads run */
    ok &= GetLastError() == (DWORD)(1000 + i);
    ok &= TlsGetValue(slot) == (void *)(unsigned long long)(0x100 + i);
    ok &= tls_counter == 100 + i && tls_buf[0] == 'A' + i;
    ok &= teb() == my_teb;                                         /* gs survived switches */
    ok &= TestAdd(i, 1) == i + 1;
    thread_ok[i] = ok;
    return 200 + i;
}

static DWORD WINAPI quick(void *arg)
{
    return (DWORD)(unsigned long long)arg * 3 + (DWORD)(tls_counter - 5);  /* fresh TLS: +0 */
}

static DWORD WINAPI sleeper(void *arg)
{
    (void)arg;
    Sleep(400);
    ExitThread(77);                                                /* explicit exit */
    return 0;
}

int main(void)
{
    /* TEB / PEB */
    void *t = teb();
    char *peb = *(char **)((char *)t + 0x60);
    check(t && *(void **)((char *)t + 0x30) == t, "gs:0x30 is the TEB (Self)");
    check(*(DWORD *)((char *)t + 0x40) == GetCurrentProcessId() &&
          *(DWORD *)((char *)t + 0x48) == GetCurrentThreadId(), "TEB ClientId");
    check(peb && *(HANDLE *)(peb + 0x30) == GetProcessHeap(), "PEB.ProcessHeap");
    check(*(HANDLE *)(peb + 0x10) == GetModuleHandleA(0), "PEB.ImageBaseAddress");
    SetLastError(4321);
    check(*(DWORD *)((char *)t + 0x68) == 4321, "last error lives in TEB+0x68");
    check(cb_process == 1, "TLS callback ran (PROCESS_ATTACH)");

    slot = TlsAlloc();
    check(slot != 0xFFFFFFFF && TlsGetValue(slot) == 0, "TlsAlloc");
    TlsSetValue(slot, (void *)0x5A5A);
    tls_counter = 77;
    SetLastError(4321);              /* TlsGetValue above set it to 0, as on Windows */

    HANDLE h[NTHREADS];
    DWORD ids[NTHREADS];
    for (int i = 0; i < NTHREADS; i++)
        h[i] = CreateThread(0, 0, worker, (void *)(unsigned long long)i, 0, &ids[i]);
    int created = 1;
    for (int i = 0; i < NTHREADS; i++)
        created &= h[i] != 0 && ids[i] != 0 && ids[i] != GetCurrentThreadId();
    check(created, "CreateThread x4");

    DWORD code = 0;
    int waited = 1, codes = 1;
    for (int i = 0; i < NTHREADS && created; i++) {
        waited &= WaitForSingleObject(h[i], INFINITE) == WAIT_OBJECT_0;
        codes &= GetExitCodeThread(h[i], &code) && code == (DWORD)(200 + i);
        codes &= thread_ok[i];
        codes &= CloseHandle(h[i]);
    }
    check(waited, "WaitForSingleObject(INFINITE)");
    check(codes, "per-thread TEB, last error, TLS slot, __declspec(thread), exit codes");
    int distinct = 1;
    for (int i = 0; i < NTHREADS; i++)
        for (int j = i + 1; j < NTHREADS; j++)
            distinct &= tebs[i] != tebs[j] && tebs[i] != t;
    check(distinct, "every thread has its own TEB");
    check(shared == NTHREADS * 100000, "4 x 100000 atomic increments");
    check(GetLastError() == 4321, "main thread's last error untouched");
    check(TlsGetValue(slot) == (void *)0x5A5A && tls_counter == 77,
          "main thread's TLS slot and TLS variable untouched");
    check(TestThreadAttach == NTHREADS && TestThreadDetach == NTHREADS,
          "DllMain DLL_THREAD_ATTACH/DETACH once per thread");
    check(cb_thread_attach == NTHREADS && cb_thread_detach == NTHREADS,
          "TLS callback THREAD_ATTACH/DETACH once per thread");

    HANDLE s = CreateThread(0, 0, sleeper, 0, 0, 0);
    DWORD c1 = 0;
    check(s && GetExitCodeThread(s, &c1) && c1 == STILL_ACTIVE, "GetExitCodeThread: STILL_ACTIVE");
    check(WaitForSingleObject(s, 50) == WAIT_TIMEOUT, "WaitForSingleObject timeout");
    check(WaitForSingleObject(s, INFINITE) == WAIT_OBJECT_0 && GetExitCodeThread(s, &c1) &&
          c1 == 77 && CloseHandle(s), "ExitThread(77)");
    check(!CloseHandle(s), "CloseHandle twice is refused");
    check(TlsFree(slot) && !TlsFree(slot), "TlsFree");

    /* Many short threads: their stacks and TEBs are reclaimed. */
    int churn = 1;
    for (int i = 0; i < 64 && churn; i++) {
        DWORD rc = 0;
        HANDLE x = CreateThread(0, 0, quick, (void *)(unsigned long long)i, 0, 0);
        churn &= x && WaitForSingleObject(x, INFINITE) == WAIT_OBJECT_0 &&
                 GetExitCodeThread(x, &rc) && rc == (DWORD)i * 3 && CloseHandle(x);
    }
    check(churn, "64 create/wait/close cycles");

    out("winthread: ");
    out_num((unsigned)passed);
    out(" checks passed, ");
    out_num((unsigned)failed);
    out(" failed\r\n");
    if (!failed)
        out("winthread: all checks passed\r\n");
    out("winthread: finished\r\n");
    ExitProcess(failed ? 1 : 0);
    return 0;
}
