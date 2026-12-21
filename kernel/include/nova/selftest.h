/* NovaOS — boot-time self tests and fault-injection tests. */
#ifndef NOVA_SELFTEST_H
#define NOVA_SELFTEST_H

#include <stdbool.h>

bool selftest_pmm(void);
bool selftest_vmm(void);
bool selftest_heap(void);

/* Runs the fault test selected at build time with `make KTEST=<name>`.
 * Does nothing when no test was selected. */
void ktest_run(void);

#endif
