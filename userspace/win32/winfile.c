/* winfile.exe — Phase 8.5e: Win32 file API on the NovaOS VFS (run from
 * the FAT32 disk test: C:\disk0 is the disk). */
#include "win32.h"

static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        out("winfile: FAILED: ");
        out(what);
        out("\r\n");
    }
}

static int same(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

int main(void)
{
    const char *path = "C:\\disk0\\WINFILE.TXT";
    const char text[] = "Written by a Windows program on NovaOS\r\nline two\r\n";
    DWORD n = 0;

    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0x80, 0);
    check(h != INVALID_HANDLE_VALUE, "CreateFileA(CREATE_ALWAYS)");
    check(WriteFile(h, text, sizeof(text) - 1, &n, 0) && n == sizeof(text) - 1, "WriteFile");
    check(CloseHandle(h), "CloseHandle(file)");

    h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_NEW, 0x80, 0);
    check(h == INVALID_HANDLE_VALUE && GetLastError() == 80, "CREATE_NEW on an existing file -> ERROR_FILE_EXISTS");

    h = CreateFileA(path, GENERIC_READ, 1, 0, OPEN_EXISTING, 0x80, 0);
    long long size = 0;
    check(h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) && size == (long long)sizeof(text) - 1,
          "OPEN_EXISTING + GetFileSizeEx");
    char buf[128];
    check(ReadFile(h, buf, sizeof(buf), &n, 0) && n == sizeof(text) - 1 && same(buf, text, (int)n),
          "ReadFile returns what was written");
    check(ReadFile(h, buf, sizeof(buf), &n, 0) && n == 0, "ReadFile at end of file: TRUE, 0 bytes");
    check(SetFilePointer(h, 13, 0, 0) == 13 && ReadFile(h, buf, 7, &n, 0) && n == 7 &&
          same(buf, "Windows", 7), "SetFilePointer(FILE_BEGIN) + ReadFile");
    CloseHandle(h);

    h = CreateFileA("C:\\disk0\\NOPE.TXT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    check(h == INVALID_HANDLE_VALUE && GetLastError() == 2, "missing file -> ERROR_FILE_NOT_FOUND");

    check(GetFileAttributesA(path) != 0xFFFFFFFF && !(GetFileAttributesA(path) & FILE_ATTRIBUTE_DIRECTORY),
          "GetFileAttributesA(file)");
    check(GetFileAttributesA("C:\\disk0") & FILE_ATTRIBUTE_DIRECTORY, "GetFileAttributesA(dir)");
    check(CreateDirectoryA("C:\\disk0\\WINDIR", 0), "CreateDirectoryA");
    check(!CreateDirectoryA("C:\\disk0\\WINDIR", 0) && GetLastError() == 183,
          "CreateDirectoryA twice -> ERROR_ALREADY_EXISTS");
    h = CreateFileA("C:\\disk0\\WINDIR\\inner.txt", GENERIC_WRITE, 0, 0, CREATE_NEW, 0, 0);
    check(h != INVALID_HANDLE_VALUE && WriteFile(h, "x", 1, &n, 0) && CloseHandle(h),
          "file inside the new directory");

    WIN32_FIND_DATAA fd;
    int saw_file = 0, saw_dir = 0, count = 0;
    HANDLE f = FindFirstFileA("C:\\disk0\\*", &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            count++;
            if (same(fd.cFileName, "WINFILE.TXT", 12) && fd.nFileSizeLow == sizeof(text) - 1)
                saw_file = 1;
            if (same(fd.cFileName, "WINDIR", 7) && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                saw_dir = 1;
        } while (FindNextFileA(f, &fd));
        check(GetLastError() == 18 && FindClose(f), "FindNextFileA ends with ERROR_NO_MORE_FILES");
    }
    check(count >= 3 && saw_file && saw_dir, "FindFirstFileA/FindNextFileA list the directory");
    f = FindFirstFileA("C:\\disk0\\*.TXT", &fd);
    check(f != INVALID_HANDLE_VALUE && fd.cFileName[0], "wildcard *.TXT");
    if (f != INVALID_HANDLE_VALUE)
        FindClose(f);
    check(FindFirstFileA("C:\\disk0\\*.none", &fd) == INVALID_HANDLE_VALUE && GetLastError() == 2,
          "no match -> ERROR_FILE_NOT_FOUND");

    char full[260], *part = 0;
    check(GetFullPathNameA("notes.txt", 260, full, &part) == 12 && same(full, "C:\\notes.txt", 13) &&
          part && same(part, "notes.txt", 10), "GetFullPathNameA");

    /* A scratch file is created and deleted again. */
    h = CreateFileA("C:\\disk0\\SCRATCH.TMP", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    CloseHandle(h);
    check(DeleteFileA("C:\\disk0\\SCRATCH.TMP") && GetFileAttributesA("C:\\disk0\\SCRATCH.TMP") == 0xFFFFFFFF &&
          GetLastError() == 2, "DeleteFileA");

    /* Phase 9.8: rename (also a directory into another one), current
     * directory, truncation. */
    h = CreateFileA("C:\\disk0\\OLDNAME.TXT", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    check(h != INVALID_HANDLE_VALUE && WriteFile(h, "rename me", 9, &n, 0) && CloseHandle(h),
          "file to rename");
    check(MoveFileExA("C:\\disk0\\OLDNAME.TXT", "C:\\disk0\\New Long Name.txt", 0) &&
          GetFileAttributesA("C:\\disk0\\OLDNAME.TXT") == 0xFFFFFFFF &&
          GetFileAttributesA("C:\\disk0\\New Long Name.txt") != 0xFFFFFFFF, "MoveFileExA (rename)");
    h = CreateFileA("C:\\disk0\\OTHER.TXT", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    CloseHandle(h);
    check(!MoveFileExA("C:\\disk0\\OTHER.TXT", "C:\\disk0\\New Long Name.txt", 0) && GetLastError() == 183,
          "MoveFileExA onto an existing file -> ERROR_ALREADY_EXISTS");
    check(MoveFileExA("C:\\disk0\\OTHER.TXT", "C:\\disk0\\New Long Name.txt", 1 /* REPLACE_EXISTING */) &&
          GetFileAttributesA("C:\\disk0\\OTHER.TXT") == 0xFFFFFFFF, "MOVEFILE_REPLACE_EXISTING");
    check(CreateDirectoryA("C:\\disk0\\MVDIR", 0) &&
          MoveFileExA("C:\\disk0\\MVDIR", "C:\\disk0\\WINDIR\\moved dir", 0) &&
          (GetFileAttributesA("C:\\disk0\\WINDIR\\moved dir") & FILE_ATTRIBUTE_DIRECTORY),
          "MoveFileExA of a directory into another directory");
    check(!MoveFileExA("C:\\disk0\\WINDIR", "C:\\disk0\\WINDIR\\moved dir\\x", 0),
          "a directory cannot move into itself");
    check(SetCurrentDirectoryA("C:\\disk0\\WINDIR") && GetCurrentDirectoryA(260, full) == 15 &&
          same(full, "C:\\disk0\\WINDIR", 16), "SetCurrentDirectoryA / GetCurrentDirectoryA");
    check(GetFileAttributesA("inner.txt") != 0xFFFFFFFF &&
          GetFullPathNameA("..\\WINFILE.TXT", 260, full, &part) == 20 &&
          same(full, "C:\\disk0\\WINFILE.TXT", 21), "relative paths and \"..\"");
    check(!SetCurrentDirectoryA("C:\\disk0\\WINFILE.TXT") && SetCurrentDirectoryA("\\"),
          "SetCurrentDirectoryA to a file fails");
    h = CreateFileA("C:\\disk0\\TRUNC.BIN", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    static char block[20000];
    for (int k = 0; k < 20000; k++)
        block[k] = (char)('a' + k % 26);
    long long sz = 0;
    check(h != INVALID_HANDLE_VALUE && WriteFile(h, block, 20000, &n, 0) &&
          SetFilePointer(h, 5000, 0, 0) == 5000 && SetEndOfFile(h) && GetFileSizeEx(h, &sz) && sz == 5000,
          "SetEndOfFile shrinks to 5000 bytes");
    check(SetFilePointer(h, 9000, 0, 0) == 9000 && SetEndOfFile(h) && GetFileSizeEx(h, &sz) && sz == 9000,
          "SetEndOfFile grows to 9000 bytes");
    CloseHandle(h);

    h = CreateFileA("C:\\apps\\x.txt", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    DWORD e = GetLastError();
    check(h == INVALID_HANDLE_VALUE && (e == 19 || e == 5), "C:\\apps is read-only");

    out("winfile: ");
    out_num((unsigned)passed);
    out(" checks passed, ");
    out_num((unsigned)failed);
    out(" failed\r\n");
    if (!failed)
        out("winfile: all checks passed\r\n");
    out("winfile: done\r\n");
    return failed ? 1 : 0;
}
