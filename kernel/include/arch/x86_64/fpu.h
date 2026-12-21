/* NovaOS — x87/SSE state for user threads.
 *
 * The kernel itself is built without SSE/x87 (-mno-sse -mno-80387), so the
 * user's FPU registers stay untouched while the kernel runs; they only need
 * to be saved/restored when the scheduler switches threads (eager FXSAVE).
 */
#ifndef ARCH_X86_64_FPU_H
#define ARCH_X86_64_FPU_H

#include <stdbool.h>

#define FPU_STATE_SIZE 512      /* FXSAVE area, 16-byte aligned */

/* Enables x87 + SSE on the calling CPU (CR0/CR4). The BSP also captures a
 * clean initial state used for new threads. Returns false without SSE2. */
bool fpu_init_cpu(bool bsp);
/* Heap-allocated area holding the clean initial state, or NULL. */
void *fpu_alloc_state(void);
void fpu_save(void *area);
void fpu_restore(const void *area);

#endif
