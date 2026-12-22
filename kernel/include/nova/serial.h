/* NovaOS — 16550 UART serial port driver (COM1). */
#ifndef NOVA_SERIAL_H
#define NOVA_SERIAL_H

#include <stdbool.h>

/* Initialises COM1 at 115200 8N1. Returns false if no working UART found. */
bool serial_init(void);
bool serial_ready(void);
void serial_putc(char c);
void serial_write(const char *s);
/* One byte on COM2 (if present) for the test tools: 'k' = a key was queued. */
void serial_event(char c);

#endif
