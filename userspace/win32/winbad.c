/* winbad.exe — imports an API NovaOS does not implement (CreateFileA). The
 * loader must refuse to start it with a clear message. */
#include "win32.h"

int main(void)
{
    HANDLE h = CreateFileA("C:\\test.txt", 0, 0, 0, 3, 0, 0);
    return h ? 0 : 1;
}
