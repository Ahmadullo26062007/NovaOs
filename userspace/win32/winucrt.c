/* winucrt.exe — Phase 9.1: a program built the way MSVC builds them
 * today: it imports the Universal C Runtime through API-set names
 * (api-ms-win-crt-*-l1-1-0.dll), which the loader resolves to Wine's
 * ucrtbase.dll. printf/sprintf are the UCRT's __stdio_common_* calls. */
typedef unsigned long long size_t;
typedef struct FILE FILE;
typedef char *va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_end(ap) __builtin_va_end(ap)
#define CRT __declspec(dllimport)

CRT int _configure_narrow_argv(int);
CRT int _initialize_narrow_environment(void);
CRT int *__p___argc(void);
CRT char ***__p___argv(void);
CRT void _set_app_type(int);
CRT __attribute__((noreturn)) void exit(int);
CRT int _crt_atexit(void (*)(void));
CRT int *_errno(void);
CRT int __stdio_common_vfprintf(unsigned long long, FILE *, const char *, void *, va_list);
CRT int __stdio_common_vsprintf(unsigned long long, char *, size_t, const char *, void *, va_list);
CRT FILE *__acrt_iob_func(unsigned);
CRT int puts(const char *);
CRT int fflush(FILE *);
CRT void *malloc(size_t);
CRT void *calloc(size_t, size_t);
CRT void *realloc(void *, size_t);
CRT void free(void *);
CRT size_t strlen(const char *);
CRT int strcmp(const char *, const char *);
CRT char *strcpy(char *, const char *);
CRT char *strstr(const char *, const char *);
CRT int toupper(int);
CRT double sqrt(double);
CRT double pow(double, double);
CRT double floor(double);
CRT void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
CRT int rand(void);
CRT void srand(unsigned);
CRT double strtod(const char *, char **);
CRT int atoi(const char *);
CRT long strtol(const char *, char **, int);
CRT long long _time64(long long *);

int _fltused;

/* What <stdio.h> of the UCRT makes of printf and sprintf. */
static int printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = __stdio_common_vfprintf(0, __acrt_iob_func(1), fmt, 0, ap);
    va_end(ap);
    return r;
}

static int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = __stdio_common_vsprintf(0, buf, (size_t)-1, fmt, 0, ap);
    va_end(ap);
    return r;
}

static int passed, failed;
static void check(int ok, const char *what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        printf("winucrt: FAILED: %s\n", what);
    }
}

static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static void at_exit(void) { puts("winucrt: atexit handler ran"); }

static int main(int argc, char **argv)
{
    printf("winucrt: hello from ucrtbase.dll, argc=%d argv[0]=%s\n", argc, argv[0]);
    char buf[128];
    sprintf(buf, "%d|%5s|%x|%.3f|%e|%g|%lld", -7, "ab", 255, 2.71828, 12345.678, 1e-5, 1234567890123LL);
    check(!strcmp(buf, "-7|   ab|ff|2.718|1.234568e+04|1e-05|1234567890123"), "UCRT sprintf formats");
    if (failed)
        printf("winucrt: sprintf gave '%s'\n", buf);

    int ok = 1;
    char *p[300];
    for (int i = 0; i < 300; i++) {
        p[i] = malloc((size_t)(i * 13 + 1));
        if (!p[i])
            ok = 0;
        else
            p[i][0] = (char)i;
    }
    for (int i = 0; i < 300 && ok; i++) {
        ok &= p[i][0] == (char)i;
        free(p[i]);
    }
    int *z = calloc(64, 4);
    ok &= z && !z[63];
    z = realloc(z, 1 << 20);
    ok &= z != 0;
    free(z);
    check(ok, "malloc/calloc/realloc/free");

    int a[8] = { 4, 7, 1, 8, 2, 6, 3, 5 };
    qsort(a, 8, sizeof(int), cmp);
    check(a[0] == 1 && a[7] == 8, "qsort");
    check(strtod("6.25e2", 0) == 625.0 && atoi("-99") == -99 && strtol("0x10", 0, 16) == 16, "strtod/atoi/strtol");
    check(sqrt(81.0) == 9.0 && pow(3.0, 4.0) == 81.0 && floor(2.9) == 2.0, "sqrt/pow/floor");
    strcpy(buf, "nova");
    check(strlen(buf) == 4 && strstr("abcnovaxyz", buf) && toupper('n') == 'N', "strings");
    srand(3);
    int r = rand();
    srand(3);
    check(rand() == r, "rand repeatable");
    check(_time64(0) > 1700000000LL, "_time64");
    check(_errno() != 0, "_errno()");
    check(_crt_atexit(at_exit) == 0, "_crt_atexit");

    printf("winucrt: %d checks passed, %d failed\n", passed, failed);
    if (!failed)
        puts("winucrt: all checks passed");
    fflush(__acrt_iob_func(1));
    return failed ? 1 : 0;
}

/* The startup code a UCRT program gets from the compiler's CRT. */
void mainCRTStartup(void)
{
    _set_app_type(1);                      /* _crt_console_app */
    _configure_narrow_argv(2);             /* _crt_argv_unexpanded_arguments */
    _initialize_narrow_environment();
    exit(main(*__p___argc(), *__p___argv()));
}
