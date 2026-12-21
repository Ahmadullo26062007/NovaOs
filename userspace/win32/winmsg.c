/* winmsg.exe — shows a Win32 MessageBox on the NovaOS desktop. */
#include "win32.h"

int main(void)
{
    int r = MessageBoxA(0, "This Windows .exe is running on NovaOS.\n"
                           "Loaded by winrun: PE32+, relocations, imports.",
                        "NovaOS Win32", MB_OK);
    out("MessageBoxA returned ");
    out_num((unsigned)r);
    out("\r\n");
    return r == 1 ? 0 : 1;
}
