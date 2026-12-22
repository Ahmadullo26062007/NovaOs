/* wintest.dll — a test DLL for the NovaOS PE loader: DllMain (process and
 * thread notifications), an export by name, exported variables and an
 * export by ordinal only (NONAME). */
#include "nt.h"

int TestAttachCount;                    /* exported as DATA */
volatile int TestThreadAttach, TestThreadDetach;   /* DLL_THREAD_* calls */

BOOL WINAPI DllMain(HMODULE self, DWORD reason, PVOID reserved)
{
    (void)self; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        TestAttachCount++;
    else if (reason == DLL_THREAD_ATTACH)
        __atomic_fetch_add(&TestThreadAttach, 1, __ATOMIC_RELAXED);
    else if (reason == DLL_THREAD_DETACH)
        __atomic_fetch_add(&TestThreadDetach, 1, __ATOMIC_RELAXED);
    return 1;
}

int WINAPI TestAdd(int a, int b) { return a + b; }

unsigned WINAPI TestSecret(void) { return 0x5EC12E7u; }   /* ordinal 7 only */

/* volatile: the pointer must really be stored in .data as an absolute
 * address, so the DLL carries an IMAGE_REL_BASED_DIR64 relocation. */
static const char *volatile greeting = "relocated";
const char *WINAPI TestGreeting(void) { return greeting; }

/* Faults inside the DLL: the exception must unwind out of this DLL into
 * the caller's __except (cross-module SEH). */
__declspec(noinline) int WINAPI TestFault(int *volatile p) { return *p + 1; }
