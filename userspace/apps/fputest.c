/* fputest — keeps floating point values in SSE registers for ~1.5 s while
 * other processes run. Every partial sum is exact in double precision, so
 * any corruption by a missing FPU save/restore shows up as a wrong result.
 * Run two copies at once: "run fputest" twice. */
#include <nova.h>

int main(void)
{
    double scale = (double)(getpid() % 7 + 1);
    double a = 0, b = 0, c = 0, d = 0;
    uint64_t rounds = 0, start = uptime_ms();
    const uint64_t n = 4000000;   /* sums stay below 2^53: exact */

    while (uptime_ms() - start < 1500) {
        a = b = c = d = 0;
        for (uint64_t i = 1; i <= n; i += 4) {
            a += (double)i * scale;
            b += (double)(i + 1) * scale;
            c += (double)(i + 2) * scale;
            d += (double)(i + 3) * scale;
        }
        rounds++;
        double got = a + b + c + d;
        double want = (double)(n * (n + 1) / 2) * scale;
        if (got != want) {
            printf("fputest[%d]: WRONG after %lu rounds: %ld != %ld\n", getpid(),
                   rounds, (long)got, (long)want);
            return 1;
        }
    }
    printf("fputest[%d]: OK, %lu exact rounds (scale %ld)\n", getpid(), rounds, (long)scale);
    return 0;
}
