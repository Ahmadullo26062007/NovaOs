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

    /* Window / memory system calls. */
    long e = nova_syscall(SYS_WIN_PRESENT, 999, (long)&a, 1);           /* no such window */
    long f = nova_syscall(SYS_WIN_CREATE, 100000, 100, (long)"x");      /* too large */
    long g = nova_syscall(SYS_WIN_CREATE, 100, 100, 0xffffffff80001000);/* kernel title */
    long h = nova_syscall(SYS_MAP, 1l << 40, 0, 0);                      /* 1 TiB */
    long i = nova_syscall(SYS_WIN_EVENT, 1, 0xffffffff80001000, 0);      /* kernel buffer */
    printf("badptr: present -> %ld, huge window -> %ld, kernel title -> %ld, "
           "huge map -> %ld, kernel event buffer -> %ld\n", e, f, g, h, i);

    int ok = a == -E_FAULT && b == -E_FAULT && c == -E_BADF && d == -E_NOSYS &&
             e == -E_BADF && (f == -E_INVAL || f == -E_NODEV) && g == -E_FAULT &&
             h == -E_NOMEM && i == -E_FAULT;
    printf("badptr: %s\n", ok ? "all rejected correctly" : "UNEXPECTED RESULT");
    return ok ? 0 : 1;
}
