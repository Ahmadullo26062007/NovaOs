/* ctest — a plain C program using the standard C library (mlibc). Nothing
 * NovaOS-specific: it is the kind of code that should "just compile". */
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int passed, failed;

#define CHECK(cond, what) do { \
    if (cond) passed++; \
    else { failed++; printf("ctest: FAILED: %s (%s:%d)\n", what, __FILE__, __LINE__); } \
} while (0)

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

static __thread int tls_value = 7;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static long shared_counter;

static void *worker(void *arg)
{
    long id = (long)arg;
    tls_value = (int)(100 + id);                 /* each thread its own copy */
    for (int i = 0; i < 100000; i++) {
        pthread_mutex_lock(&lock);
        shared_counter++;
        pthread_mutex_unlock(&lock);
    }
    return (void *)(intptr_t)(tls_value == 100 + id ? id : -1);
}

static int atexit_ran;
static void on_exit_handler(void) { atexit_ran = 1; printf("ctest: atexit handler ran\n"); }

int main(int argc, char **argv)
{
    printf("ctest: argc=%d argv[0]=%s%s%s\n", argc, argv[0], argc > 1 ? " argv[1]=" : "",
           argc > 1 ? argv[1] : "");
    atexit(on_exit_handler);

    /* stdio formatting, including floating point */
    char buf[128];
    snprintf(buf, sizeof(buf), "%d|%5s|%-3x|%08.3f|%e|%g", -42, "ab", 255, 3.14159, 12345.678, 0.0001);
    if (strcmp(buf, "-42|   ab|ff |0003.142|1.234568e+04|0.0001"))
        printf("ctest: snprintf gave '%s'\n", buf);
    CHECK(!strcmp(buf, "-42|   ab|ff |0003.142|1.234568e+04|0.0001"), "snprintf formats");
    int a = 0; double d = 0; char word[16];
    int got = sscanf("17 2.5 nova", "%d %lf %15s", &a, &d, word);
    if (!(got == 3 && a == 17 && d == 2.5 && !strcmp(word, "nova")))
        printf("ctest: sscanf gave %d: %d %f '%s'\n", got, a, d, got == 3 ? word : "");
    CHECK(got == 3 && a == 17 && d == 2.5 && !strcmp(word, "nova"), "sscanf");

    /* malloc / realloc / free */
    enum { N = 10000 };
    char **ptrs = calloc(N, sizeof(char *));
    int heap_ok = ptrs != NULL;
    srand(1);
    for (int i = 0; heap_ok && i < N; i++) {
        size_t sz = (size_t)(rand() % 2000) + 1;
        ptrs[i] = malloc(sz);
        if (!ptrs[i]) heap_ok = 0; else memset(ptrs[i], i & 0xFF, sz);
    }
    for (int i = 0; heap_ok && i < N; i += 2) {
        ptrs[i] = realloc(ptrs[i], 5000);
        heap_ok &= ptrs[i] != NULL && (unsigned char)ptrs[i][0] == (i & 0xFF);
    }
    for (int i = 0; heap_ok && i < N; i++)
        free(ptrs[i]);
    free(ptrs);
    void *big = malloc(16 << 20);                 /* 16 MiB through mmap */
    CHECK(heap_ok && big, "10000 malloc/realloc/free + 16 MiB block");
    free(big);

    /* string.h / stdlib */
    char text[] = "alpha,beta,,gamma";
    int tokens = 0;
    for (char *t = strtok(text, ","); t; t = strtok(NULL, ","))
        tokens++;
    char *dup = strdup("NovaOS");
    CHECK(tokens == 3 && strstr("hello world", "o w") && dup && !strcmp(dup, "NovaOS"),
          "strtok/strstr/strdup");
    free(dup);
    int arr[] = { 9, 3, 7, 1, 8, 2, 6, 5, 4, 0 };
    qsort(arr, 10, sizeof(int), cmp_int);
    int key = 6;
    int *found = bsearch(&key, arr, 10, sizeof(int), cmp_int);
    CHECK(arr[0] == 0 && arr[9] == 9 && found && *found == 6, "qsort + bsearch");
    CHECK(strtol("-0x1f", NULL, 16) == -31 && atoi("1234") == 1234 &&
          fabs(strtod("2.5e3", NULL) - 2500.0) < 1e-9, "strtol/atoi/strtod");

    /* libm */
    CHECK(fabs(sqrt(2.0) - 1.41421356) < 1e-6 && fabs(sin(M_PI / 2) - 1.0) < 1e-9 &&
          fabs(pow(2.0, 10.0) - 1024.0) < 1e-9 && fabs(log(M_E) - 1.0) < 1e-9, "libm");

    /* environment */
    const char *path = getenv("PATH");
    CHECK(path && !strcmp(path, "/apps"), "getenv(PATH)");

    /* time */
    struct timespec t0, t1, nap = { 0, 50 * 1000000 };
    clock_gettime(CLOCK_MONOTONIC, &t0);
    nanosleep(&nap, NULL);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    CHECK(ms >= 50 && ms < 500, "nanosleep(50 ms)");
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    CHECK(tmv.tm_year + 1900 >= 2026, "time() + gmtime_r");

    /* files and directories */
    FILE *f = fopen("/apps/hello", "rb");
    size_t total = 0;
    if (f) {
        char chunk[512];
        size_t n;
        while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
            total += n;
        fclose(f);
    }
    CHECK(f && total > 1000, "fopen/fread/fclose");
    errno = 0;
    CHECK(fopen("/apps/does-not-exist", "r") == NULL && errno == ENOENT, "fopen -> ENOENT");
    DIR *dir = opendir("/apps");
    int entries = 0, saw_hello = 0;
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir))) {
            entries++;
            if (!strcmp(e->d_name, "hello"))
                saw_hello = 1;
        }
        closedir(dir);
    }
    CHECK(dir && entries > 5 && saw_hello, "opendir/readdir");

    /* threads */
    pthread_t th[4];
    int created = 1;
    for (long i = 0; i < 4; i++)
        created &= pthread_create(&th[i], NULL, worker, (void *)i) == 0;
    int joined = 1;
    for (long i = 0; i < 4; i++) {
        void *res;
        joined &= pthread_join(th[i], &res) == 0 && (intptr_t)res == i;
    }
    CHECK(created && joined, "pthread_create/join + __thread per thread");
    CHECK(shared_counter == 400000, "4 x 100000 increments under pthread_mutex");
    CHECK(tls_value == 7, "main thread __thread value intact");

    printf("ctest: pid %d, %d checks passed, %d failed\n", getpid(), passed, failed);
    printf("ctest: %s\n", failed ? "SOME CHECKS FAILED" : "all checks passed");
    return failed;
}
