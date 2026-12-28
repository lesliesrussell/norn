#define main reference_unused_main
#include "benchmarks/reference.c"
#undef main

void prepare(void) {}
#if defined(AUDIT_list)
#if defined(AUDIT_NODE_MALLOC)
static struct Node *head_to_free;
#else
static struct Node *arena;
#endif

void *build(int64_t n) {
    if ((uint64_t)n > SIZE_MAX / sizeof(struct Node)) exit(1);
#if !defined(AUDIT_NODE_MALLOC)
    arena = n ? malloc((size_t)n * sizeof(*arena)) : NULL;
    if (n && !arena) exit(1);
#endif
    struct Node *head = NULL;
    for (int64_t i = n; i > 0; --i) {
#if defined(AUDIT_NODE_MALLOC)
        struct Node *node = malloc(sizeof(*node));
        if (!node) exit(1);
#else
        struct Node *node = &arena[n - i];
#endif
        *node = (struct Node){i, head};
        head = node;
    }
#if defined(AUDIT_NODE_MALLOC)
    head_to_free = head;
#endif
    return head;
}
int64_t sum(void *head) {
    int64_t total = 0;
    for (struct Node *node = head; node; node = node->next) total += node->value;
    return total;
}
void cleanup(void) {
#if defined(AUDIT_NODE_MALLOC)
    while (head_to_free) {
        struct Node *node = head_to_free;
        head_to_free = node->next;
        free(node);
    }
#else
    free(arena);
#endif
}
#else
int64_t compute(int64_t n) { return run(n); }
#endif
