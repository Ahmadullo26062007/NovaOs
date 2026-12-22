/* wincrt.exe — Phase 8.5d: a C program on the real C runtime of Wine
 * (msvcrt.dll, a PE DLL) running on the NovaOS ntdll/kernel32. Nothing
 * here is NovaOS-specific: it only calls msvcrt. */
typedef unsigned long long size_t;
#define CRT __declspec(dllimport)

CRT int __getmainargs(int *, char ***, char ***, int, int *);
CRT void exit(int);
CRT int printf(const char *, ...);
CRT int sprintf(char *, const char *, ...);
CRT int _snprintf(char *, size_t, const char *, ...);
CRT int puts(const char *);
CRT void *malloc(size_t);
CRT void *calloc(size_t, size_t);
CRT void *realloc(void *, size_t);
CRT void free(void *);
CRT size_t strlen(const char *);
CRT int strcmp(const char *, const char *);
CRT char *strcpy(char *, const char *);
CRT char *strcat(char *, const char *);
CRT char *strchr(const char *, int);
CRT char *strstr(const char *, const char *);
CRT void *memcpy(void *, const void *, size_t);
CRT void *memset(void *, int, size_t);
CRT int memcmp(const void *, const void *, size_t);
CRT void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
CRT void *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
CRT long strtol(const char *, char **, int);
CRT double strtod(const char *, char **);
CRT int atoi(const char *);
CRT double sqrt(double);
CRT double pow(double, double);
CRT double sin(double);
CRT double floor(double);
CRT long long time(long long *);
CRT int rand(void);
CRT void srand(unsigned);
CRT int toupper(int);
CRT int isalpha(int);
CRT char *getenv(const char *);

/* setjmp on x64 Windows: _setjmp(buf, frame); longjmp unwinds with
 * RtlUnwind up to that frame. */
typedef struct { unsigned long long part[2]; } __attribute__((aligned(16))) jmp_buf_t[16];
CRT __attribute__((returns_twice)) int _setjmp(jmp_buf_t, void *);
CRT __attribute__((noreturn)) void longjmp(jmp_buf_t, int);

int _fltused;                      /* the compiler expects it when using doubles */

static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        printf("wincrt: FAILED: %s\n", what);
    }
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static jmp_buf_t jb;
static volatile int jumps;
__declspec(noinline) static void jump_back(int depth)
{
    volatile char pad[64];
    pad[depth & 63] = (char)depth;
    if (depth == 0)
        longjmp(jb, 42);
    jump_back(depth - 1);
    (void)pad[0];
}

int main(int argc, char **argv)
{
    printf("wincrt: hello from msvcrt.dll printf, argc=%d argv[0]=%s\n", argc, argv[0]);

    char buf[128];
    sprintf(buf, "%d|%5s|%-4x|%08.3f|%e|%g|%c%%", -42, "ab", 255, 3.14159, 12345.678, 0.0001, 'Z');
    check(!strcmp(buf, "-42|   ab|ff  |0003.142|1.234568e+004|0.0001|Z%") ||
          !strcmp(buf, "-42|   ab|ff  |0003.142|1.234568e+04|0.0001|Z%"), "sprintf formats");
    if (failed)
        printf("wincrt: sprintf gave '%s'\n", buf);
    check(_snprintf(buf, 4, "%s", "abcdef") < 0 || strlen(buf) <= 4, "_snprintf truncates");

    /* heap */
    int heap_ok = 1;
    char *blocks[500];
    for (int i = 0; i < 500; i++) {
        blocks[i] = malloc((size_t)(i * 7 + 1));
        if (!blocks[i])
            heap_ok = 0;
        else
            memset(blocks[i], i & 0xFF, (size_t)(i * 7 + 1));
    }
    for (int i = 0; i < 500 && heap_ok; i++) {
        for (int j = 0; j < i * 7 + 1; j++)
            if ((unsigned char)blocks[i][j] != (i & 0xFF))
                heap_ok = 0;
        free(blocks[i]);
    }
    int *z = calloc(100, sizeof(int));
    heap_ok &= z && z[0] == 0 && z[99] == 0;
    z = realloc(z, 100000 * sizeof(int));
    heap_ok &= z != 0;
    free(z);
    check(heap_ok, "malloc/calloc/realloc/free (500 blocks)");

    /* strings */
    char s[64];
    strcpy(s, "Nova");
    strcat(s, "OS");
    check(!strcmp(s, "NovaOS") && strlen(s) == 6 && strchr(s, 'O') == s + 4 &&
          strstr("hello world", "o w") && toupper('q') == 'Q' && isalpha('x') && !isalpha('1') &&
          !memcmp(s, "Nova", 4), "string functions");

    /* numbers */
    int arr[10] = { 5, 3, 9, 1, 7, 0, 8, 2, 6, 4 };
    qsort(arr, 10, sizeof(int), cmp_int);
    int key = 6;
    int *found = bsearch(&key, arr, 10, sizeof(int), cmp_int);
    check(arr[0] == 0 && arr[9] == 9 && found && *found == 6, "qsort + bsearch");
    char *end;
    check(strtol("-0x1f", &end, 16) == -31 && atoi("1234") == 1234 &&
          strtod("2.5e3", &end) == 2500.0 && *end == 0, "strtol/strtod/atoi");
    double r = sqrt(2.0);
    check(r > 1.4142135 && r < 1.4142136 && pow(2.0, 10.0) == 1024.0 &&
          sin(0.0) == 0.0 && floor(-1.5) == -2.0, "sqrt/pow/sin/floor");
    srand(7);
    int r1 = rand();
    srand(7);
    check(rand() == r1, "srand/rand repeatable");
    check(time(0) > 1700000000LL, "time()");

    /* setjmp/longjmp through 10 frames (msvcrt calls RtlUnwind) */
    volatile int local = 77;
    int v = _setjmp(jb, __builtin_frame_address(0));
    if (v == 0) {
        jumps++;
        jump_back(10);
    }
    check(v == 42 && jumps == 1 && local == 77, "setjmp/longjmp (unwinds 11 frames)");

    printf("wincrt: %d checks passed, %d failed\n", passed, failed);
    if (!failed)
        puts("wincrt: all checks passed");
    puts("wincrt: done");
    exit(failed ? 1 : 0);
    return 0;
}

/* The C runtime normally provides this entry point. */
void mainCRTStartup(void)
{
    int argc, new_mode = 0;
    char **argv, **envp;
    __getmainargs(&argc, &argv, &envp, 0, &new_mode);
    exit(main(argc, argv));
}
