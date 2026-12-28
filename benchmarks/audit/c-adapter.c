#define main reference_unused_main
#include "benchmarks/reference.c"
#undef main

void prepare(void) {}
#if defined(AUDIT_list)
static struct Node *arena;

void *build(int64_t n) {
    if ((uint64_t)n > SIZE_MAX / sizeof(struct Node)) exit(1);
    arena = n ? malloc((size_t)n * sizeof(*arena)) : NULL;
    if (n && !arena) exit(1);
    struct Node *head = NULL;
    for (int64_t i = n; i > 0; --i) {
        struct Node *node = &arena[n - i];
        *node = (struct Node){i, head};
        head = node;
    }
    return head;
}
int64_t sum(void *head) {
    int64_t total = 0;
    for (struct Node *node = head; node; node = node->next) total += node->value;
    return total;
}
void cleanup(void) { free(arena); }
#else
int64_t compute(int64_t n) { return run(n); }
#endif
