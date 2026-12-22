/* mgcon.exe — Phase 9.9: console input. An ordinary console program built
 * with mingw-w64 (Wine's msvcrt.dll): fgets on stdin, ReadFile on the
 * console handle, echo off, _getch, ReadConsoleInput and end of file with
 * Ctrl+Z. Started with the shell's "exec" it owns the keyboard; started
 * with "run" (in the background) its stdin is at end of file at once.
 * The test (tools/test-console.sh) types the input after each "mgcon: >"
 * prompt. */
#include <windows.h>
#include <conio.h>
#include <stdio.h>
#include <string.h>

static int checks, failed;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok)
        failed++;
    printf("mgcon: %s: %s\n", ok ? "ok" : "FAILED", what);
    fflush(stdout);
}

static void prompt(const char *what)
{
    printf("mgcon: > %s\n", what);
    fflush(stdout);
}

static void chomp(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = 0;
}

int main(int argc, char **argv)
{
    char buf[128];
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0, n = 0;

    setvbuf(stdout, NULL, _IOFBF, 4096);         /* one write per line */

    if (argc > 1 && !strcmp(argv[1], "bg")) {
        /* Not the console's foreground program: nothing to read. */
        char *r = fgets(buf, sizeof(buf), stdin);
        DWORD events = 99;
        GetNumberOfConsoleInputEvents(in, &events);
        printf("mgcon: background: fgets %s, %lu input events\n", r ? "read a line" : "= end of file",
               (unsigned long)events);
        fflush(stdout);
        return 0;
    }

    check(GetConsoleMode(in, &mode) && (mode & 7) == 7,
          "stdin is a console: processed + line + echo input");

    /* 1. A cooked line through msvcrt (echoed, "\r\n" turned into "\n"). */
    prompt("type a line");
    check(fgets(buf, sizeof(buf), stdin) && !strcmp(buf, "hello nova\n"),
          "fgets: \"hello nova\" (Backspace edited)");

    /* 2. The same line discipline seen by ReadFile: a line ends in "\r\n". */
    prompt("type a line for ReadFile");
    memset(buf, 0, sizeof(buf));
    check(ReadFile(in, buf, sizeof(buf), &n, NULL) && n == 5 && !memcmp(buf, "abc\r\n", 5),
          "ReadFile: \"abc\\r\\n\" (5 bytes)");

    /* 3. Echo off (a password). */
    SetConsoleMode(in, ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT);
    GetConsoleMode(in, &mode);
    prompt("type the secret");
    char *r = fgets(buf, sizeof(buf), stdin);
    if (r)
        chomp(buf);
    char rev[32] = { 0 };
    for (size_t i = 0, l = strlen(buf); r && i < l && i < sizeof(rev) - 1; i++)
        rev[i] = buf[l - 1 - i];
    printf("mgcon: secret reversed = %s\n", rev);
    check(r && (mode & 7) == 3 && !strcmp(buf, "s3cr3t"), "echo off: secret read (6 chars)");

    /* 4. _getch: raw keys, one at a time, an arrow as 0xE0 + scan code. */
    SetConsoleMode(in, ENABLE_PROCESSED_INPUT);
    prompt("press x, Up");
    int c1 = _getch();
    int c2 = _getch();
    int c3 = (c2 == 0 || c2 == 0xE0) ? _getch() : -1;
    printf("mgcon: _getch -> %d %d %d\n", c1, c2, c3);
    check(c1 == 'x' && (c2 == 0xE0 || c2 == 0) && c3 == 0x48, "_getch: 'x', then Up = 0xE0 0x48");

    /* 5. ReadConsoleInput: key events with virtual keys and modifiers. */
    SetConsoleMode(in, 0);
    prompt("press Shift+Q, Ctrl+A");
    DWORD events = 0;
    for (int i = 0; i < 1000 && events < 2; i++) {
        GetNumberOfConsoleInputEvents(in, &events);
        Sleep(10);
    }
    INPUT_RECORD ir[4];
    DWORD peeked = 0, got = 0;
    PeekConsoleInputA(in, ir, 4, &peeked);
    ReadConsoleInputA(in, ir, 4, &got);
    KEY_EVENT_RECORD *a = &ir[0].Event.KeyEvent, *b = &ir[1].Event.KeyEvent;
    printf("mgcon: events %lu, peeked %lu, read %lu: vk %#x char %d state %#lx; vk %#x char %d state %#lx\n",
           (unsigned long)events, (unsigned long)peeked, (unsigned long)got, a->wVirtualKeyCode,
           a->uChar.AsciiChar, (unsigned long)a->dwControlKeyState, b->wVirtualKeyCode,
           b->uChar.AsciiChar, (unsigned long)b->dwControlKeyState);
    check(events == 2 && peeked == 2 && got == 2, "GetNumberOfConsoleInputEvents / Peek / Read: 2 events");
    check(ir[0].EventType == KEY_EVENT && a->bKeyDown && a->wVirtualKeyCode == 'Q' &&
              a->uChar.AsciiChar == 'Q' && (a->dwControlKeyState & SHIFT_PRESSED),
          "ReadConsoleInput: Shift+Q = VK 'Q', 'Q', SHIFT_PRESSED");
    check(b->wVirtualKeyCode == 'A' && b->uChar.AsciiChar == 1 &&
              (b->dwControlKeyState & LEFT_CTRL_PRESSED),
          "ReadConsoleInput: Ctrl+A = VK 'A', char 1, LEFT_CTRL_PRESSED");
    GetNumberOfConsoleInputEvents(in, &events);
    check(events == 0, "the events were consumed");

    /* 6. Lines until end of file (Ctrl+Z, Enter). */
    SetConsoleMode(in, ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
    prompt("type lines, then Ctrl+Z");
    int lines = 0, words_ok = 1;
    static const char *const want[] = { "one", "two", "three" };
    while (fgets(buf, sizeof(buf), stdin)) {
        chomp(buf);
        if (lines >= 3 || strcmp(buf, want[lines]))
            words_ok = 0;
        lines++;
    }
    printf("mgcon: read %d line(s) before end of file\n", lines);
    check(lines == 3 && words_ok && feof(stdin), "end of file after \"one\", \"two\", \"three\"");

    if (failed)
        printf("mgcon: %d of %d checks FAILED\n", failed, checks);
    else
        printf("mgcon: all %d checks passed\n", checks);
    fflush(stdout);
    return failed != 0;
}
