/* NovaOS — kernel command line ("key=value key2 ...", from limine.conf).
 *
 * Known options:
 *   irq=pic     use the legacy 8259 PIC even if an I/O APIC exists
 *   timer=pit   use the PIT as tick source instead of the LAPIC timer
 */
#ifndef NOVA_CMDLINE_H
#define NOVA_CMDLINE_H

#include <stdbool.h>

void cmdline_init(const char *s);
/* Appends options (used by test builds to force code paths). */
void cmdline_append(const char *s);
const char *cmdline_get(void);
/* True if the command line contains the exact token "key=value"
 * (or just "key" when value is NULL). */
bool cmdline_has(const char *key, const char *value);

#endif
