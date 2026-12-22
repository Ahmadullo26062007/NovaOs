/* wintest.dll — a test DLL for the NovaOS PE loader: DllMain, an export by
 * name, an exported variable and an export by ordinal only (NONAME). */
#include "nt.h"

int TestAttachCount;                    /* exported as DATA */

BOOL WINAPI DllMain(HMODULE self, DWORD reason, PVOID reserved)
{
    (void)self; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        TestAttachCount++;
    return 1;
}

int WINAPI TestAdd(int a, int b) { return a + b; }

unsigned WINAPI TestSecret(void) { return 0x5EC12E7u; }   /* ordinal 7 only */

/* volatile: the pointer must really be stored in .data as an absolute
 * address, so the DLL carries an IMAGE_REL_BASED_DIR64 relocation. */
static const char *volatile greeting = "relocated";
const char *WINAPI TestGreeting(void) { return greeting; }
