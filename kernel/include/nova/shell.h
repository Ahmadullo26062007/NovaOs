/* NovaOS — kernel command shell. */
#ifndef NOVA_SHELL_H
#define NOVA_SHELL_H

/* Prints the "NOVA OS / Version" header (centered). */
void shell_banner(void);
/* Prints the prompt; call once before feeding input. */
void shell_start(void);
/* Feeds one character from the keyboard. */
void shell_input(char c);

#endif
