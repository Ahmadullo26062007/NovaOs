/* NovaOS — keyboard input.
 *
 * Drivers (PS/2, USB HID) push decoded characters into one shared buffer;
 * consumers poll keyboard_getchar() outside interrupt context.
 */
#ifndef NOVA_KEYBOARD_H
#define NOVA_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

/* PS/2 driver. Returns false if no keyboard controller responded. */
bool keyboard_init(void);

/* Non-blocking: returns true and stores a character if one is buffered.
 * Produces printable ASCII plus '\n' (Enter), '\b' (Backspace), '\t',
 * 27 (Escape) and the KEY_* codes below for keys without a character.
 * Keys pressed with Ctrl or Alt are skipped (see keyboard_getkey). */
bool keyboard_getchar(char *out);

/* Like keyboard_getchar, with the modifier bits below: a key with Ctrl
 * and/or Alt is the unshifted character of the key ('a', '1', '\t', KEY_*)
 * | KEYMOD_CTRL / KEYMOD_ALT (| KEYMOD_SHIFT if Shift was down too).
 * Without Ctrl/Alt it is the typed character ('A', '!'), with KEYMOD_SHIFT
 * if Shift is down (Shift+Tab = '\t' | KEYMOD_SHIFT). */
bool keyboard_getkey(uint16_t *out);

#define KEYMOD_SHIFT 0x100
#define KEYMOD_CTRL  0x200
#define KEYMOD_ALT   0x400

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

/* Counters for diagnosis (shell "kbdstat"). */
struct keyboard_stats { uint64_t scancodes, keys, dropped; };
void keyboard_get_stats(struct keyboard_stats *out);
/* For drivers: one raw byte arrived (PS/2 scancode / USB report). */
void keyboard_count_scancode(void);

/* For drivers: queue one character (safe from IRQ context). */
void keyboard_push_char(char c);
/* For drivers: a key press. plain = the key's unshifted character,
 * typed = what it produces with the current Shift/Caps state (both may be
 * a KEY_* code), mods = KEYMOD_* currently held. */
void keyboard_push_key(char plain, char typed, unsigned mods);

#endif
