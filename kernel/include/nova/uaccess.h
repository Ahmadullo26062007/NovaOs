/* NovaOS — safe access to user memory from system calls.
 *
 * Never dereference a user pointer directly: another thread may unmap the
 * page at any time, and with SMAP the CPU forbids it anyway. These helpers
 * check the range and return -14 (EFAULT) instead of crashing the kernel.
 */
#ifndef NOVA_UACCESS_H
#define NOVA_UACCESS_H

#include <stddef.h>
#include <stdint.h>
#include <nova/vmm.h>

int64_t user_copy(void *dst, const void *src, size_t n);

static inline int user_range_ok(uint64_t addr, size_t n)
{
    return addr < VMM_USER_TOP && n <= VMM_USER_TOP - addr;
}

static inline int64_t copy_from_user(void *dst, uint64_t usrc, size_t n)
{
    if (!user_range_ok(usrc, n))
        return -14;
    return n ? user_copy(dst, (const void *)usrc, n) : 0;
}

static inline int64_t copy_to_user(uint64_t udst, const void *src, size_t n)
{
    if (!user_range_ok(udst, n))
        return -14;
    return n ? user_copy((void *)udst, src, n) : 0;
}

/* NUL-terminated string of at most size-1 characters. 0 or -14 / -36. */
static inline int64_t copy_string_from_user(char *dst, uint64_t usrc, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (copy_from_user(&dst[i], usrc + i, 1))
            return -14;
        if (!dst[i])
            return 0;
    }
    return -36;                    /* ENAMETOOLONG */
}

/* CPU protections: SMEP (no kernel execution of user pages) and SMAP. */
void cpu_security_init(void);
int cpu_smap_enabled(void);
int cpu_smep_enabled(void);

#endif
