/* wincrtio.exe — Phase 8.5e: stdio files of Wine's msvcrt.dll on the
 * NovaOS FAT32 disk (fopen in text mode writes \r\n, like on Windows). */
typedef unsigned long long size_t;
typedef struct FILE FILE;
#define CRT __declspec(dllimport)
CRT int __getmainargs(int *, char ***, char ***, int, int *);
CRT void exit(int);
CRT int printf(const char *, ...);
CRT FILE *fopen(const char *, const char *);
CRT int fclose(FILE *);
CRT int fprintf(FILE *, const char *, ...);
CRT char *fgets(char *, int, FILE *);
CRT int fputs(const char *, FILE *);
CRT size_t fread(void *, size_t, size_t, FILE *);
CRT size_t fwrite(const void *, size_t, size_t, FILE *);
CRT int fseek(FILE *, long, int);
CRT long ftell(FILE *);
CRT int feof(FILE *);
CRT int remove(const char *);
CRT int strcmp(const char *, const char *);

int _fltused;
static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        printf("wincrtio: FAILED: %s\n", what);
    }
}

int main(void)
{
    FILE *f = fopen("C:\\disk0\\CRTIO.TXT", "w");
    check(f != 0, "fopen(w)");
    if (f) {
        fprintf(f, "pi=%.3f n=%d\n", 3.14159, 42);
        fputs("second line\n", f);
        check(fclose(f) == 0, "fclose");
    }
    char line[64];
    f = fopen("C:\\disk0\\CRTIO.TXT", "r");
    check(f && fgets(line, sizeof(line), f) && !strcmp(line, "pi=3.142 n=42\n"), "fgets (text mode)");
    check(f && fgets(line, sizeof(line), f) && !strcmp(line, "second line\n"), "second line");
    check(f && !fgets(line, sizeof(line), f) && feof(f), "end of file");
    if (f)
        fclose(f);

    f = fopen("C:\\disk0\\CRTIO.TXT", "rb");
    char raw[64];
    size_t n = f ? fread(raw, 1, sizeof(raw), f) : 0;
    check(n == 28 && raw[13] == '\r' && raw[14] == '\n', "binary read sees \\r\\n");
    check(f && fseek(f, 3, 0) == 0 && ftell(f) == 3 && fread(raw, 1, 5, f) == 5 && raw[0] == '3',
          "fseek/ftell");
    if (f)
        fclose(f);

    f = fopen("C:\\disk0\\GONE.TXT", "w");
    if (f)
        fclose(f);
    check(remove("C:\\disk0\\GONE.TXT") == 0 && !fopen("C:\\disk0\\GONE.TXT", "r"), "remove");
    check(!fopen("C:\\disk0\\missing.txt", "r"), "fopen of a missing file fails");

    printf("wincrtio: %d checks passed, %d failed\n", passed, failed);
    if (!failed)
        printf("wincrtio: all checks passed\n");
    printf("wincrtio: done\n");
    exit(failed ? 1 : 0);
    return 0;
}

void mainCRTStartup(void)
{
    int argc, nm = 0;
    char **argv, **envp;
    __getmainargs(&argc, &argv, &envp, 0, &nm);
    exit(main());
}
