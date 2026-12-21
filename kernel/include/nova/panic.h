/* NovaOS — fatal error handling. */
#ifndef NOVA_PANIC_H
#define NOVA_PANIC_H

#include <stdbool.h>
#include <nova/compiler.h>

/* Stops the kernel: reports the message on serial and on screen, disables
 * interrupts and halts the CPU forever. Never returns. */
NOVA_NORETURN void panic_at(const char *file, int line, const char *fmt, ...)
    NOVA_PRINTF(3, 4);

/* True once any CPU has started panicking. */
bool panic_active(void);
/* Called (silently) by a CPU that halts because another CPU panicked. */
void panic_cpu_stopped(void);

#define panic(...) panic_at(__FILE__, __LINE__, __VA_ARGS__)

#define kassert(cond)                                              \
    do {                                                           \
        if (unlikely(!(cond)))                                     \
            panic("assertion failed: %s", #cond);                  \
    } while (0)

#endif
