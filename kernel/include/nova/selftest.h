/* NovaOS — boot-time self tests and fault-injection tests. */
#ifndef NOVA_SELFTEST_H
#define NOVA_SELFTEST_H

#include <stdbool.h>

bool selftest_pmm(void);
bool selftest_vmm(void);
bool selftest_heap(void);
bool selftest_gfx(void);
bool selftest_sched(void);
bool selftest_address_space(void);
/* Read/write test on the image made by tools/test-disk.py, if attached.
 * Returns 1 = passed, 0 = no test disk, false/0 on failure is logged. */
int selftest_disk(void);
/* Runs user programs (if present) and checks that nothing leaks. */
int selftest_processes(void);

/* Runs the fault test selected at build time with `make KTEST=<name>`.
 * Does nothing when no test was selected. */
void ktest_run(void);

#endif
