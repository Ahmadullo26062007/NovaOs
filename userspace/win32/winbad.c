/* winbad.exe — imports an API NovaOS does not implement (CreateNamedPipeA).
 * The import is bound to a stub; calling it must stop the program with a
 * clear message. */
#include "win32.h"

IMPORT HANDLE WINAPI CreateNamedPipeA(const char *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, void *);

int main(void)
{
    out("winbad: calling CreateNamedPipeA\r\n");
    HANDLE h = CreateNamedPipeA("\\\\.\\pipe\\x", 3, 0, 1, 0, 0, 0, 0);
    return h ? 0 : 1;
}
