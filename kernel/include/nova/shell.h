/* NovaOS — kernel command shell. */
#ifndef NOVA_SHELL_H
#define NOVA_SHELL_H

#include <stdint.h>

/* Prints the "NOVA OS / Version" header (centered). */
void shell_banner(void);
/* Prints the prompt; call once before feeding input. */
void shell_start(void);
/* Feeds one character from the keyboard. */
void shell_input(char c);
/* Feeds one key (keyboard_getkey format): to the foreground program while
 * there is one (nova/conin.h), else to the shell. */
void shell_key(uint16_t key);

#endif
