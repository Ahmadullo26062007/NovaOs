/* winhello.exe — a Windows console program (PE32+) for the NovaOS loader. */
#include "win32.h"

static int counter = 40;              /* writable .data */
/* volatile: the pointer must really be stored in .data, which forces an
 * absolute address and therefore an IMAGE_REL_BASED_DIR64 relocation. */
static const char *volatile greeting = "Hello from a Windows PE executable!\r\n";

int main(void)
{
    out(greeting);
    out("pid ");
    out_num(GetCurrentProcessId());
    DWORD t0 = GetTickCount();
    Sleep(100);
    DWORD dt = GetTickCount() - t0;
    out(", Sleep(100) took ");
    out_num(dt);
    out(" ms\r\n");

    char *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 64);
    int zero = 1;
    for (int i = 0; i < 64; i++)
        if (p[i])
            zero = 0;
    HeapFree(GetProcessHeap(), 0, p);
    out(zero ? "HeapAlloc zeroed: yes\r\n" : "HeapAlloc zeroed: NO\r\n");

    counter += 2;
    out("counter = ");
    out_num((unsigned)counter);
    out("\r\n");
    ExitProcess(counter == 42 && dt >= 100 && zero ? 7 : 1);
    return 0;
}
