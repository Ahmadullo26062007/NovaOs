/* NovaOS — keyboard input (PS/2 for now). */
#ifndef NOVA_KEYBOARD_H
#define NOVA_KEYBOARD_H

#include <stdbool.h>

/* Returns false if no keyboard controller responded. */
bool keyboard_init(void);
/* Non-blocking: returns true and stores a character if one is buffered.
 * Produces printable ASCII plus '\n' (Enter), '\b' (Backspace), '\t'. */
bool keyboard_getchar(char *out);

#endif
