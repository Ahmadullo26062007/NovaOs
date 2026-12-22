/* Build shim for the SQLite shell (Phase 9.9), linked into sqlite3.exe.
 *
 * On a console the shell switches stdin to _O_WTEXT and reads it with
 * fgetws(): Microsoft's CRT then reads the console with ReadConsoleW.
 * Wine's msvcrt.dll (which NovaOS uses) never calls ReadConsoleW: in
 * _O_WTEXT mode it reads raw bytes with ReadFile and takes them as
 * UTF-16, so every typed line arrives garbled. _O_U8TEXT gives the same
 * wide characters through ReadFile (UTF-8 decoding) and works with it.
 * shell.c is compiled with -D_setmode=nova_setmode; its source is not
 * changed. */
#include <fcntl.h>
#include <io.h>

int nova_setmode(int fd, int mode);

int nova_setmode(int fd, int mode)
{
    if (mode == _O_WTEXT)
        mode = _O_U8TEXT;
    return _setmode(fd, mode);
}

/* <io.h> declares _setmode dllimport, so shell.c calls through the import
 * pointer __imp_nova_setmode: provide it. */
int (*nova_setmode_ptr)(int, int) __asm__("__imp_nova_setmode");
int (*nova_setmode_ptr)(int, int) = nova_setmode;
