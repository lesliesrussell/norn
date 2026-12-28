#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void prepare(void);
#if defined(AUDIT_list)
void *build(int64_t n);
int64_t sum(void *head);
void cleanup(void);
#else
int64_t compute(int64_t n);
#endif

static double now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) abort();
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    const int64_t n = strtoimax(argv[1], NULL, 10);
    const int64_t expected = strtoimax(argv[2], NULL, 10);
    int64_t result = 0;
    size_t rounds = 0;
    double elapsed = 0;
#if defined(AUDIT_list)
    double build_seconds = 0, sum_seconds = 0, free_seconds = 0;
    do {
        prepare();
        const double start = now();
        void *head = build(n);
        const double built = now();
        result = sum(head);
        const double summed = now();
        cleanup();
        const double freed = now();
        build_seconds += built - start;
        sum_seconds += summed - built;
        free_seconds += freed - summed;
        ++rounds;
        if (result != expected) break;
    } while (build_seconds < 1.0 || sum_seconds < 1.0);
    elapsed = build_seconds < sum_seconds ? build_seconds : sum_seconds;
    printf("%.9f %zu %.9f %.9f %.9f\n", elapsed, rounds,
           1e6 * build_seconds / rounds, 1e6 * sum_seconds / rounds,
           1e6 * free_seconds / rounds);
#else
    prepare();
    const double start = now();
    do {
        result = compute(n);
        ++rounds;
        if (result != expected) break;
        elapsed = now() - start;
    } while (elapsed < 1.0);
    printf("%.9f %zu %.9f\n", elapsed, rounds, 1e6 * elapsed / rounds);
#endif
    if (result != expected)
        fprintf(stderr, "expected %" PRId64 ", got %" PRId64 "\n", expected, result);
    return result != expected;
}
