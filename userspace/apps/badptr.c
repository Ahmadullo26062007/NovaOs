/* badptr — passes invalid pointers / numbers to the kernel. The kernel must
 * reject them with error codes instead of crashing or leaking data. */
#include <nova.h>

int main(void)
{
    long a = write(1, (const void *)0xffffffff80001000ull, 16);  /* kernel address */
    long b = write(1, (const void *)0x10, 4);                     /* unmapped */
    long c = write(7, "x", 1);                                    /* bad fd */
    long d = nova_syscall(99, 0, 0, 0);                           /* bad number */
    printf("badptr: kernel ptr -> %ld, unmapped -> %ld, bad fd -> %ld, bad syscall -> %ld\n",
           a, b, c, d);
    int ok = a == -E_FAULT && b == -E_FAULT && c == -E_BADF && d == -E_NOSYS;
    printf("badptr: %s\n", ok ? "all rejected correctly" : "UNEXPECTED RESULT");
    return ok ? 0 : 1;
}
