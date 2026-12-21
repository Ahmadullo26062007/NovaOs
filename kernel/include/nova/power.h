/* NovaOS — machine power control (shutdown / reboot). */
#ifndef NOVA_POWER_H
#define NOVA_POWER_H

#include <nova/compiler.h>

/* Tries ACPI S5, then known emulator ports; halts if everything fails. */
NOVA_NORETURN void power_shutdown(void);
/* Tries the ACPI reset register, the i8042 reset line, then a triple fault. */
NOVA_NORETURN void power_reboot(void);

#endif
