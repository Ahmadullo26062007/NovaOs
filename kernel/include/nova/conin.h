/* NovaOS — console input for the foreground program.
 *
 * The shell's "exec" command makes a process the console's foreground
 * process: until it exits, keys typed in the terminal go to it instead of
 * to the shell. It reads them through fd 0 (cooked lines with echo and
 * Backspace, or raw keys) or as key codes (SYS_CONSOLE, used for Win32
 * ReadConsoleInput). Every other process reads end of file from fd 0.
 *
 * Keys handled by the console itself: Ctrl+C kills the foreground process
 * (in every mode); in line mode Ctrl+D ends the input (end of file when the
 * line is empty) and Ctrl+Z inserts the character 0x1A (Windows EOF mark).
 */
#ifndef NOVA_CONIN_H
#define NOVA_CONIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Modes (SYS_CONSOLE / CONSOLE_SETMODE) */
#define CONIN_LINE    1          /* line editing: reads return whole lines */
#define CONIN_ECHO    2          /* echo typed characters (line mode only) */
#define CONIN_DEFAULT (CONIN_LINE | CONIN_ECHO)

/* Makes pid the foreground process (the mode is reset to the default). */
void conin_attach(uint32_t pid);
/* True while a foreground process owns the keyboard. */
bool conin_active(void);
/* A key from the terminal (keyboard_getkey format). */
void conin_key(uint16_t key);
/* The process is gone: the console goes back to the shell. */
void conin_process_gone(uint32_t pid);
/* For the shell: blocks until more than `seen` foreground processes have
 * gone away; returns the new count (start with 0). */
uint32_t conin_wait_detached(uint32_t seen);

/* read(0): blocks until input is there. Returns bytes, 0 at end of file
 * (or when pid is not the foreground process), -4 if killed meanwhile. */
int64_t conin_read(uint32_t pid, char *buf, size_t len);
/* Key codes for ReadConsoleInput. wait: block until at least one key;
 * peek: leave them queued. Returns the count or -4. */
int64_t conin_read_keys(uint32_t pid, uint16_t *keys, size_t n, bool wait, bool peek);
/* Keys queued for reading (0 for other processes). */
int64_t conin_pending(uint32_t pid);
int64_t conin_get_mode(uint32_t pid);
int64_t conin_set_mode(uint32_t pid, uint32_t mode);
void conin_flush(uint32_t pid);

#endif
