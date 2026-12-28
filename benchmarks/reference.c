#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(BENCH_fib)
static int64_t run(int64_t n) {
    if (n < 2) return n;
    return run(n - 1) + run(n - 2);
}
#elif defined(BENCH_arithmetic)
static int64_t run(int64_t n) {
    int64_t value = 17;
    for (int64_t i = 0; i < n; ++i) {
        int64_t next = value * 2 + 7;
        value = next < 1000000 ? next : next - 1000000;
    }
    return value;
}
#elif defined(BENCH_list)
struct Node {
    int64_t value;
    struct Node *next;
};

static int64_t run(int64_t n) {
    if ((uint64_t)n > SIZE_MAX / sizeof(struct Node)) exit(1);
    struct Node *arena = n ? malloc((size_t)n * sizeof(*arena)) : NULL;
    if (n && !arena) exit(1);
    struct Node *head = NULL;
    for (int64_t i = n; i > 0; --i) {
        struct Node *node = &arena[n - i];
        *node = (struct Node){i, head};
        head = node;
    }
    int64_t sum = 0;
    for (struct Node *node = head; node; node = node->next) sum += node->value;
    free(arena);
    return sum;
}
#elif defined(BENCH_array)
static int64_t run(int64_t n) {
    if ((uint64_t)n > SIZE_MAX / sizeof(int64_t)) exit(1);
    int64_t *array = n ? malloc((size_t)n * sizeof(*array)) : NULL;
    if (n && !array) exit(1);
    for (int64_t i = 0; i < n; ++i) array[i] = i + 1;
    int64_t sum = 0;
    for (int64_t i = 0; i < n; ++i) sum += array[i];
    free(array);
    return sum;
}
#else
#error Select a benchmark
#endif

int main(void) {
    int64_t input;
    if (scanf("%" SCNd64, &input) != 1 || input < 0) return 1;
    printf("%" PRId64 "\n", run(input));
    return 0;
}
