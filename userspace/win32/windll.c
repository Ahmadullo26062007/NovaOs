/* windll.exe — tests the PE DLL loader (Phase 8.5a): a DLL loaded as a
 * dependency with DllMain, imports by name, by ordinal and of data,
 * forwarded exports (kernel32 -> ntdll), LoadLibraryA / GetModuleHandleA /
 * GetProcAddress, error codes, and the ntdll heap. */
#include "win32.h"

IMPORT int WINAPI TestAdd(int, int);
IMPORT unsigned WINAPI TestSecret(void);        /* imported by ordinal 7 */
IMPORT int TestAttachCount;                     /* imported data */
IMPORT const char *WINAPI TestGreeting(void);   /* pointer fixed by a DLL relocation */

static int passed, failed;

static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        out("windll: FAILED: ");
        out(what);
        out("\r\n");
    }
}

int main(void)
{
    check(TestAttachCount == 1, "DllMain ran once before main");
    check(TestAdd(2, 3) == 5, "import by name");
    check(TestSecret() == 0x5EC12E7u, "import by ordinal");
    const char *g = TestGreeting();
    check(g && g[0] == 'r' && g[8] == 'd' && g[9] == 0, "DLL base relocation (DIR64)");

    HANDLE h = LoadLibraryA("wintest.dll");
    check(h && h == GetModuleHandleA("WINTEST.DLL") && TestAttachCount == 1,
          "LoadLibraryA of a loaded DLL: same module, no second DllMain");
    check(GetProcAddress(h, "TestAdd") == (void *)TestAdd, "GetProcAddress by name");
    check(GetProcAddress(h, (const char *)7) == (void *)TestSecret, "GetProcAddress by ordinal");
    check(GetProcAddress(h, "TestAttachCount") == (void *)&TestAttachCount, "GetProcAddress of data");

    SetLastError(0);
    check(!GetProcAddress(h, "NoSuchFunction") && GetLastError() == 127,
          "missing export -> ERROR_PROC_NOT_FOUND");
    SetLastError(0);
    check(!LoadLibraryA("missing.dll") && GetLastError() == 126,
          "missing DLL -> ERROR_MOD_NOT_FOUND");

    /* Forwarders: kernel32!HeapAlloc is NTDLL.RtlAllocateHeap. */
    HANDLE k32 = GetModuleHandleA("kernel32"), nt = GetModuleHandleA("ntdll.dll");
    check(k32 && nt && GetProcAddress(k32, "HeapAlloc") == GetProcAddress(nt, "RtlAllocateHeap"),
          "forwarded export resolves into ntdll");
    check(GetModuleHandleA(0) != 0 && GetModuleHandleA(0) != k32, "GetModuleHandleA(NULL) = exe");
    SetLastError(1234);
    check(GetLastError() == 1234, "SetLastError/GetLastError (forwarded)");

    /* Heap: 2000 blocks of mixed sizes, contents verified, then freed. */
    HANDLE heap = GetProcessHeap();
    static unsigned char *blocks[2000];
    int heap_ok = heap != 0;
    for (int i = 0; i < 2000 && heap_ok; i++) {
        SIZE_T n = (SIZE_T)(1 + (i * 37) % 3000) + (i % 100 == 0 ? 100000 : 0);
        blocks[i] = HeapAlloc(heap, 0, n);
        if (!blocks[i] || HeapSize(heap, 0, blocks[i]) != n) {
            heap_ok = 0;
            break;
        }
        for (SIZE_T j = 0; j < n; j++)
            blocks[i][j] = (unsigned char)(i + j);
    }
    for (int i = 0; i < 2000 && heap_ok; i++) {
        SIZE_T n = HeapSize(heap, 0, blocks[i]);
        for (SIZE_T j = 0; j < n; j++)
            if (blocks[i][j] != (unsigned char)(i + j))
                heap_ok = 0;
        if (!HeapFree(heap, 0, blocks[i]))
            heap_ok = 0;
    }
    check(heap_ok, "2000 HeapAlloc/HeapSize/HeapFree, contents intact");

    char *p = HeapAlloc(heap, HEAP_ZERO_MEMORY, 10);
    for (int i = 0; p && i < 10; i++)
        p[i] = (char)('a' + i);
    char *q = p ? HeapReAlloc(heap, HEAP_ZERO_MEMORY, p, 5000) : 0;
    int re_ok = q && q[0] == 'a' && q[9] == 'j' && q[10] == 0 && q[4999] == 0;
    check(re_ok && HeapFree(heap, 0, q), "HeapReAlloc keeps contents, zeroes growth");
    check(!HeapFree(heap, 0, q), "double HeapFree is refused");

    unsigned char *v = VirtualAlloc(0, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    int v_ok = v != 0;
    for (int i = 0; v_ok && i < 65536; i += 4096)
        v[i] = 0x5A;
    check(v_ok && v[61440] == 0x5A && VirtualFree(v, 0, MEM_RELEASE), "VirtualAlloc/VirtualFree");
    check(!VirtualAlloc(0, 4096, MEM_COMMIT, 0x40) && GetLastError() == 87,
          "PAGE_EXECUTE_READWRITE refused (W^X)");

    out("windll: ");
    out_num((unsigned)passed);
    out(" checks passed, ");
    out_num((unsigned)failed);
    out(" failed\r\n");
    if (!failed)
        out("windll: all checks passed\r\n");
    ExitProcess(failed ? 1 : 0);
    return 0;
}
