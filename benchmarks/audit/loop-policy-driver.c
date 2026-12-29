#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static double now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) abort();
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

#ifdef LOOP_POLICY_DSL
void norn_entry(void *environment);

int main(void) {
    FILE *report = fdopen(dup(STDOUT_FILENO), "w");
    if (!report || !freopen("/dev/null", "w", stdout)) return 1;

    size_t rounds = 0;
    const double start = now();
    double elapsed;
    do {
        norn_entry(NULL);
        ++rounds;
        elapsed = now() - start;
    } while (elapsed < 1);
    fprintf(report, "%.9f %zu %.9f\n", elapsed, rounds, 1e6 * elapsed / rounds);
    return fclose(report) != 0;
}
#else
struct WordPair;
void prepare(void);
struct WordPair *build(int64_t count);
int64_t sum(struct WordPair *list);
void nr_word_list_release(struct WordPair *list);

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    const int64_t count = strtoimax(argv[1], NULL, 10);
    const int64_t expected = strtoimax(argv[2], NULL, 10);
    double construction = 0, traversal = 0, destruction = 0;
    size_t rounds = 0;
    prepare();
    do {
        double start = now();
        struct WordPair *list = build(count);
        double built = now();
        int64_t result = sum(list);
        double summed = now();
        if (result != expected) return 1;

        /* Sum consumes its list. Give the independent free phase a fresh one. */
        list = build(count);
        double release_start = now();
        nr_word_list_release(list);
        double released = now();
        construction += built - start;
        traversal += summed - built;
        destruction += released - release_start;
        ++rounds;
    } while (construction < 1 || traversal < 1 || destruction < 1);
    const double elapsed = fmin(construction, fmin(traversal, destruction));
    printf("%.9f %zu %.9f %.9f %.9f\n", elapsed, rounds, 1e6 * construction / rounds,
           1e6 * traversal / rounds, 1e6 * destruction / rounds);
    return 0;
}
#endif
