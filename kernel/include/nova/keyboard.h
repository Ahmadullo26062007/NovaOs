/* NovaOS — keyboard input.
 *
 * Drivers (PS/2, USB HID) push decoded characters into one shared buffer;
 * consumers poll keyboard_getchar() outside interrupt context.
 */
#ifndef NOVA_KEYBOARD_H
#define NOVA_KEYBOARD_H

#include <stdbool.h>

/* PS/2 driver. Returns false if no keyboard controller responded. */
bool keyboard_init(void);

/* Non-blocking: returns true and stores a character if one is buffered.
 * Produces printable ASCII plus '\n' (Enter), '\b' (Backspace), '\t'. */
bool keyboard_getchar(char *out);

/* For drivers: queue one character (safe from IRQ context). */
void keyboard_push_char(char c);

#endif
