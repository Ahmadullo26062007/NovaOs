/* winwx.exe — tries to patch its own code. winrun maps .text read+execute
 * only, so this must end in a page fault that kills just this process. */
#include "win32.h"

int main(void)
{
    out("winwx: writing into my own .text section...\r\n");
    volatile unsigned char *code = (volatile unsigned char *)(void *)&main;
    code[0] = 0xC3;
    out("winwx: code was modified - W^X is BROKEN\r\n");
    return 1;
}
