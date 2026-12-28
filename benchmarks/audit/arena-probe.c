#define AUDIT_list
#include "norn-adapter.c"

static void report(const char *phase) {
    size_t blocks = 0, used = 0;
    for (ArenaBlock *block = arena; block; block = block->next) {
        ++blocks;
        used += block->used;
    }
    printf("%s %zu blocks %zu bytes\n", phase, blocks, used);
}

int main(void) {
    prepare();
    report("setup");
    void *head = build(10000);
    report("build");
    if (sum(head) != 50005000) return 1;
    report("sum");
    cleanup();
    report("cleanup");
    return 0;
}
