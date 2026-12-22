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
 * Produces printable ASCII plus '\n' (Enter), '\b' (Backspace), '\t',
 * 27 (Escape) and the KEY_* codes below for keys without a character. */
bool keyboard_getchar(char *out);

/* Keys without a character (values >= 0x80; consumers that only want
 * text ignore them). Delivered to user windows in EV_KEY as well. */
#define KEY_UP     0x80
#define KEY_DOWN   0x81
#define KEY_LEFT   0x82
#define KEY_RIGHT  0x83
#define KEY_HOME   0x84
#define KEY_END    0x85
#define KEY_DELETE 0x86
#define KEY_PGUP   0x87
#define KEY_PGDN   0x88
#define KEY_INSERT 0x89
#define KEY_F1     0x90                  /* KEY_F1 + n - 1 = Fn, up to F12 */

/* For drivers: queue one character (safe from IRQ context). */
void keyboard_push_char(char c);

#endif
