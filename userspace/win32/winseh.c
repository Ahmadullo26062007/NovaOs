/* winseh.exe — Phase 8.5c test: structured exception handling.
 * CPU faults (#PF, #DE, #UD, int3) and RaiseException caught by
 * __try/__except in the same and in outer frames, across a DLL, in a
 * second thread; __finally during unwinding; filters that continue the
 * search; vectored handlers that resume execution (EXCEPTION_CONTINUE_
 * EXECUTION) after fixing the cause; GetExceptionInformation(). */
#include "win32.h"

IMPORT int WINAPI TestFault(int *volatile);           /* wintest.dll */

static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        out("winseh: FAILED: ");
        out(what);
        out("\r\n");
    }
}

static int *volatile null_ptr;
static volatile int zero;

__declspec(noinline) static int read_null(void) { return *null_ptr; }
__declspec(noinline) static int divide(int a) { return a / zero; }
__declspec(noinline) static void bad_opcode(void) { __asm__ volatile("ud2"); }
__declspec(noinline) static int deep(int n)
{
    volatile int pad[16];                  /* frames with their own stack */
    pad[n & 15] = n;
    if (n == 0)
        return read_null();
    int (*volatile self)(int) = deep;
    return self(n - 1) + pad[n & 15];
}

/* clang (like MSVC without /EHa) only expects exceptions from calls it
 * cannot see through; it would prove these small functions "nounwind" and
 * delete the __try around them. Opaque calls through volatile pointers
 * behave like calls into other modules. */
static int (*volatile p_read_null)(void) = read_null;
static int (*volatile p_divide)(int) = divide;
static void (*volatile p_bad_opcode)(void) = bad_opcode;
static int (*volatile p_deep)(int) = deep;

static int finally_order[4], order_n;
__declspec(noinline) static void raise_inside_finally(void)
{
    __try {
        unsigned long long args[2] = { 11, 22 };
        RaiseException(0xE0000001, 0, 2, args);
    } __finally {
        finally_order[order_n++] = 1;      /* runs during the unwind */
    }
}

static int filter_seen_args;
static int filter(EXCEPTION_POINTERS *ep)
{
    finally_order[order_n++] = 0;          /* filters run before __finally */
    filter_seen_args = ep->ExceptionRecord->NumberParameters == 2 &&
                       ep->ExceptionRecord->ExceptionInformation[0] == 11 &&
                       ep->ExceptionRecord->ExceptionInformation[1] == 22;
    return EXCEPTION_EXECUTE_HANDLER;
}

static volatile int veh_calls;
static long WINAPI skip_int3(EXCEPTION_POINTERS *ep)
{
    if (ep->ExceptionRecord->ExceptionCode != STATUS_BREAKPOINT)
        return EXCEPTION_CONTINUE_SEARCH;
    veh_calls++;
    ep->ContextRecord->Rip++;              /* resume after the int3 */
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* Lazy commit: touching reserved memory faults; the handler commits the
 * page and the faulting instruction is executed again. */
static unsigned char *reserved;
static volatile int commits;
static long WINAPI commit_on_fault(EXCEPTION_POINTERS *ep)
{
    EXCEPTION_RECORD *r = ep->ExceptionRecord;
    unsigned char *a = (unsigned char *)r->ExceptionInformation[1];
    if (r->ExceptionCode != STATUS_ACCESS_VIOLATION || a < reserved || a >= reserved + 65536)
        return EXCEPTION_CONTINUE_SEARCH;
    void *page = (void *)((unsigned long long)a & ~4095ull);
    if (!VirtualAlloc(page, 4096, MEM_COMMIT, PAGE_READWRITE))
        return EXCEPTION_CONTINUE_SEARCH;
    commits++;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static DWORD WINAPI thread_fault(void *arg)
{
    (void)arg;
    DWORD code = 0;
    __try {
        p_read_null();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    return code == STATUS_ACCESS_VIOLATION ? 1 : 2;
}

int main(void)
{
    DWORD code;

    /* 1. #PF caught right where it is called; code + fault address. */
    code = 0;
    unsigned long long info0 = 9, info1 = 9;
    __try {
        p_read_null();
    } __except (info0 = GetExceptionInformation()->ExceptionRecord->ExceptionInformation[0],
                info1 = GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1],
                EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    check(code == STATUS_ACCESS_VIOLATION && info0 == 0 && info1 == 0,
          "#PF -> STATUS_ACCESS_VIOLATION, reading address 0");

    /* 2. #DE */
    code = 0;
    __try {
        p_divide(7);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    check(code == STATUS_INTEGER_DIVIDE_BY_ZERO, "#DE -> STATUS_INTEGER_DIVIDE_BY_ZERO");

    /* 3. #UD */
    code = 0;
    __try {
        p_bad_opcode();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    check(code == STATUS_ILLEGAL_INSTRUCTION, "#UD -> STATUS_ILLEGAL_INSTRUCTION");

    /* 4. Through 20 frames; locals of this frame survive the unwind. */
    volatile int canary = 0x1234;
    code = 0;
    __try {
        p_deep(20);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    check(code == STATUS_ACCESS_VIOLATION && canary == 0x1234, "unwind through 20 frames");

    /* 5. A filter that declines: the outer handler gets it. */
    int inner_filter = 0, outer = 0;
    __try {
        __try {
            p_read_null();
        } __except (inner_filter = 1, EXCEPTION_CONTINUE_SEARCH) {
            outer = -1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outer = 1;
    }
    check(inner_filter && outer == 1, "EXCEPTION_CONTINUE_SEARCH -> outer __except");

    /* 6. RaiseException with arguments; filter first, then __finally. */
    code = 0;
    __try {
        raise_inside_finally();
    } __except (filter(GetExceptionInformation())) {
        code = GetExceptionCode();
    }
    check(code == 0xE0000001 && filter_seen_args, "RaiseException(code, args)");
    check(order_n == 2 && finally_order[0] == 0 && finally_order[1] == 1,
          "filter runs before the __finally of the unwound frame");

    /* 7. Fault inside a DLL caught here. */
    code = 0;
    __try {
        TestFault(0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    check(code == STATUS_ACCESS_VIOLATION, "fault in wintest.dll caught in the exe");

    /* 8. int3 handled by a vectored handler that resumes. */
    void *v = AddVectoredExceptionHandler(1, skip_int3);
    __debugbreak();
    __debugbreak();
    check(v && veh_calls == 2, "VEH: int3 x2 resumed (EXCEPTION_CONTINUE_EXECUTION)");
    check(RemoveVectoredExceptionHandler(v) == 1, "RemoveVectoredExceptionHandler");

    /* 9. Lazy commit through a VEH: the faulting store is retried. */
    reserved = VirtualAlloc(0, 65536, MEM_RESERVE, 0x01 /* PAGE_NOACCESS */);
    void *v2 = AddVectoredExceptionHandler(0, commit_on_fault);
    int sum = 0;
    for (int i = 0; reserved && i < 65536; i += 4096) {
        reserved[i] = (unsigned char)(i >> 12);
        sum += reserved[i];
    }
    check(reserved && commits == 16 && sum == 120, "page faults fixed by VEH, 16 pages committed");
    RemoveVectoredExceptionHandler(v2);

    /* 10. Another thread catches its own fault. */
    HANDLE t = CreateThread(0, 0, thread_fault, 0, 0, 0);
    DWORD rc = 0;
    check(t && WaitForSingleObject(t, INFINITE) == WAIT_OBJECT_0 && GetExitCodeThread(t, &rc) &&
          rc == 1, "exception caught in a second thread");
    CloseHandle(t);

    /* 11. Normal flow is not disturbed after all this. */
    int x = 0;
    __try {
        x = 5;
    } __finally {
        x += 1;
    }
    check(x == 6, "__finally on normal exit");

    out("winseh: ");
    out_num((unsigned)passed);
    out(" checks passed, ");
    out_num((unsigned)failed);
    out(" failed\r\n");
    if (!failed)
        out("winseh: all checks passed\r\n");
    out("winseh: finished\r\n");

    /* 12. Finally an unhandled fault: ntdll reports it and ends the
     *     process with the exception code. */
    p_read_null();
    return 0;
}
